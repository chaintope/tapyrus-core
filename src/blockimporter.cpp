// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <blockimporter.h>

#include <blockfilemanager.h>
#include <chainnotifications.h>
#include <chainstatemanager.h>
#include <consensus/validation.h>
#include <diskblockpos.h>
#include <shutdownstatus.h>
#include <txdb.h>
#include <util.h>
#include <validation.h>

#include <cassert>

BlockImporter::ImportingNow::ImportingNow(BlockFileManager& block_files) : m_block_files(block_files)
{
    assert(m_block_files.IsImporting() == false);
    m_block_files.SetImporting(true);
}

BlockImporter::ImportingNow::~ImportingNow()
{
    assert(m_block_files.IsImporting() == true);
    m_block_files.SetImporting(false);
}

BlockImporter::BlockImporter(const OptionsBuilder& builder, ChainstateManager& chainman, ChainNotifications& notifications)
    : m_options(builder.BuildBlockImportOptions()), m_chainman(chainman), m_notifications(notifications) {}

bool BlockImporter::Interrupted() const
{
    if (!m_chainman.GetShutdownStatus().IsShutdownRequested()) return false;
    LogInfo("Shutdown requested. Exit\n");
    return true;
}

bool BlockImporter::Import()
{
    RenameThread("tapyrus-loadblk");
    ThreadLifetimeLog lifetime_log("loadblk");
    ScheduleBatchPriority();

    BlockFileManager& block_files = m_chainman.GetBlockFileManager();
    {
    const ImportingNow imp{block_files};

    // -reindex
    if (m_chainman.IsReindexing()) {
        // To avoid ending up in a situation without genesis block, initialize it:
        m_chainman.ActiveChainstate().LoadGenesisBlock();

        int32_t nFile = 0;
        while (!m_chainman.GetShutdownStatus().IsShutdownRequested()) {
            CDiskBlockPos pos(nFile, 0);
            if (!fs::exists(block_files.GetBlockPosFilename(pos, "blk")))
                break; // No block files left to reindex
            FILE *file = block_files.OpenBlockFile(pos, true);
            if (!file)
                break; // This error is logged in OpenBlockFile
            LogInfo("Reindexing block file blk%05u.dat...\n", nFile);
            m_chainman.LoadExternalBlockFile(file, &pos);
            nFile++;
        }
        // An interrupted reindex stays flagged, so the next start continues it.
        if (Interrupted()) return false;
        {
            LOCK(cs_main);
            m_chainman.BlockIndex().DB().WriteReindexing(false);
        }
        m_chainman.SetReindexing(false);
        LogInfo("Reindexing finished\n");
    }

    // hardcoded $DATADIR/bootstrap.dat
    if (fs::exists(m_options.bootstrap_file)) {
        FILE *file = fsbridge::fopen(m_options.bootstrap_file, "rb");
        if (file) {
            LogInfo("Importing bootstrap.dat...\n");
            m_chainman.LoadExternalBlockFile(file);
            // An interrupted import keeps the file, so the next start imports it again.
            if (Interrupted()) return false;
            RenameOver(m_options.bootstrap_file, m_options.bootstrap_old_file);
        } else {
            LogWarning("Warning: Could not open bootstrap file %s\n", m_options.bootstrap_file.string());
        }
    }

    // -loadblock=
    for (const fs::path& path : m_options.load_blocks) {
        FILE *file = fsbridge::fopen(path, "rb");
        if (file) {
            LogInfo("Importing blocks file %s...\n", path.string());
            m_chainman.LoadExternalBlockFile(file);
            if (Interrupted()) return false;
        } else {
            LogWarning("Warning: Could not open blocks file %s\n", path.string());
        }
    }

    // scan for better chains in the block chain database, that are not yet connected in the active best chain
    if (Interrupted()) return false;
    CValidationState state;
    if (!m_chainman.ActiveChainstate().ActivateBestChain(state, nullptr)) {
        // As in Core: the node cannot go on without its best chain, so it stops with a failure.
        m_notifications.ReportFatalError(FatalErrorReason::BEST_CHAIN_CONNECT_FAILED, FormatStateMessage(state));
        return false;
    }

    if (m_options.stop_after_import) {
        LogInfo("Stopping after block import\n");
        m_notifications.ReportShutdownRequested();
        return false;
    }
    } // End scope of ImportingNow
    if (Interrupted()) return false;
    if (m_options.persist_mempool) {
        m_chainman.ActiveChainstate().LoadMempool();
    }
    m_mempool_loaded = !m_chainman.GetShutdownStatus().IsShutdownRequested();
    return m_mempool_loaded;
}
