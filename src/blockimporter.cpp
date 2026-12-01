// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <blockimporter.h>

#include <blockfilemanager.h>
#include <chainstatemanager.h>
#include <consensus/validation.h>
#include <diskblockpos.h>
#include <shutdown.h>
#include <tempxfieldhistory.h>
#include <txdb.h>
#include <util.h>
#include <validation.h>
#include <xfieldhistory.h>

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

BlockImporter::BlockImporter(const OptionsBuilder& builder, ChainstateManager& chainman)
    : m_options(builder.BuildBlockImportOptions()), m_chainman(chainman) {}

void BlockImporter::Import()
{
    RenameThread("tapyrus-loadblk");
    ScheduleBatchPriority();

    BlockFileManager& block_files = m_chainman.GetBlockFileManager();
    {
    ImportingNow imp{block_files};
    CTempXFieldHistory tempXFieldHistory(m_chainman.XFieldHistory());

    // -reindex and -reloadxfield
    if (m_chainman.ShouldWipeBlockTree()) {
        // To avoid ending up in a situation without genesis block, initialize it:
        m_chainman.ActiveChainstate().LoadGenesisBlock();

        int32_t nFile = 0;
        while (true) {
            CDiskBlockPos pos(nFile, 0);
            if (!fs::exists(block_files.GetBlockPosFilename(pos, "blk")))
                break; // No block files left to reindex
            FILE *file = block_files.OpenBlockFile(pos, true);
            if (!file)
                break; // This error is logged in OpenBlockFile
            LogPrintf("Reindexing block file blk%05u.dat...\n", nFile);
            m_chainman.LoadExternalBlockFile(file, &pos, &tempXFieldHistory);
            nFile++;
        }
        {
            LOCK(cs_main);
            m_chainman.BlockIndex().DB().WriteReindexing(false);
        }
        m_chainman.SetReindexing(false);
        LogPrintf("Reindexing finished\n");
    }

    // hardcoded $DATADIR/bootstrap.dat
    if (fs::exists(m_options.bootstrap_file)) {
        FILE *file = fsbridge::fopen(m_options.bootstrap_file, "rb");
        if (file) {
            LogPrintf("Importing bootstrap.dat...\n");
            m_chainman.LoadExternalBlockFile(file, nullptr, &tempXFieldHistory);
            RenameOver(m_options.bootstrap_file, m_options.bootstrap_old_file);
        } else {
            LogPrintf("Warning: Could not open bootstrap file %s\n", m_options.bootstrap_file.string());
        }
    }

    // -loadblock=
    for (const fs::path& path : m_options.load_blocks) {
        FILE *file = fsbridge::fopen(path, "rb");
        if (file) {
            LogPrintf("Importing blocks file %s...\n", path.string());
            m_chainman.LoadExternalBlockFile(file, nullptr, &tempXFieldHistory);
        } else {
            LogPrintf("Warning: Could not open blocks file %s\n", path.string());
        }
    }

    // scan for better chains in the block chain database, that are not yet connected in the active best chain
    CValidationState state;
    if (!m_chainman.ActiveChainstate().ActivateBestChain(state, nullptr)) {
        LogPrintf("Failed to connect best block (%s)\n", FormatStateMessage(state));
        StartShutdown();
        return;
    }

    if (m_chainman.GetOptions().fReloadXField) {
        // Rebuild the persisted xfield list from the active chain only.
        // tempXFieldHistory was populated from all processed blocks including orphans;
        // after ActivateBestChain the chain's CXFieldHistory only contains active-chain entries.
        CXFieldHistory& xfieldHistory = m_chainman.XFieldHistory();
        for (const auto& type : XFIELDTYPES_INIT_LIST) {
            XFieldChangeList changes = xfieldHistory.GetListCopy(type);
            if (!changes.empty()) {
                LOCK(cs_main);
                m_chainman.BlockIndex().DB().RewriteXField(changes);
            }
        }
    }

    if (m_options.stop_after_import) {
        LogPrintf("Stopping after block import\n");
        StartShutdown();
        return;
    }
    } // End scope of ImportingNow
    if (m_options.persist_mempool) {
        m_chainman.ActiveChainstate().LoadMempool();
    }
    m_mempool_loaded = !ShutdownRequested();
}
