// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// ChainstateManager's chain load, kept apart from chainstatemanager.cpp, which
// verifydb.h includes, as Core keeps its load in node/chainstate.cpp.

#include <chainstatemanager.h>

#include <chainnotifications.h>
#include <chainstate.h>
#include <coinsview.h>
#include <shutdownstatus.h>
#include <txdb.h>
#include <ui_interface.h>
#include <util.h>
#include <utiltime.h>
#include <verifydb.h>

#include <set>
#include <string>
#include <utility>

void ChainstateManager::LoadChain()
{
    RenameThread("tapyrus-loadchain");
    // Stays so if a shutdown is requested before the first attempt.
    ChainstateLoadResult result{ChainstateLoadStatus::INTERRUPTED, {}};
    while (!m_shutdown_status.IsShutdownRequested()) {
        // Taken before LoadBlockIndex, which can switch reindexing on to resume an interrupted reindex.
        const bool wipe_block_tree{IsReindexing()};
        uiInterface.InitMessage(_("Loading block index..."));
        {
            LOCK(cs_main);
            const int64_t start_time{GetTimeMillis()};
            result = LoadChainOnce(wipe_block_tree);
            if (result.status == ChainstateLoadStatus::SUCCESS) LogPrintf(" block index %15dms\n", GetTimeMillis() - start_time);
        }
        // Only a failure that a reindex may fix is worth a retry, and only if the node was not reindexing already.
        if (result.status != ChainstateLoadStatus::FAILURE || wipe_block_tree) break;
        // A shutdown requested since the attempt failed needs no answer, and its error needs no report.
        if (m_shutdown_status.IsShutdownRequested()) {
            result = {ChainstateLoadStatus::INTERRUPTED, {}};
            break;
        }
        // The GUI asks; tapyrusd answers no.
        if (!uiInterface.ThreadSafeQuestion(
                result.error + ".\n\n" + _("Do you want to rebuild the block database now?"),
                result.error + ".\nPlease restart with -reindex or -reindex-chainstate to recover.",
                "", CClientUIInterface::MSG_ERROR | CClientUIInterface::BTN_ABORT)) {
            LogPrintf("Aborted block database rebuild. Exiting.\n");
            m_notifications.ReportShutdownRequested();
            return;
        }
        SetReindexing(true);
    }

    switch (result.status) {
    case ChainstateLoadStatus::SUCCESS: {
        const CBlockIndex* tip;
        {
            LOCK(cs_main);
            LogPrintf("mapBlockIndex.size() = %u\n", m_block_index.Entries().size());
            tip = ActiveChain().Tip();
        }
        m_notifications.ReportChainLoaded(tip);
        return;
    }
    case ChainstateLoadStatus::INTERRUPTED:
        return;
    case ChainstateLoadStatus::FAILURE:
    case ChainstateLoadStatus::FAILURE_INCOMPATIBLE_DB:
        InitError(result.error);
        m_notifications.ReportShutdownRequested();
        return;
    } // no default case, so the compiler can warn about missing cases
}

ChainstateLoadResult ChainstateManager::LoadChainOnce(bool wipe_block_tree)
{
    AssertLockHeld(cs_main);
    BlockFileManager& block_files = GetBlockFileManager();
    Chainstate& chainstate = ActiveChainstate();
    try {
        UnloadBlockIndex();
        chainstate.ResetCoinsViews();
        // Close the previous attempt's block tree database; opening one that
        // wipes deletes the existing files, which fails while they are open.
        m_block_index.CloseDB();
        m_block_index.OpenDB(m_options.block_tree_db_cache, false, wipe_block_tree, DatabaseOptions());

        if (wipe_block_tree) {
            m_block_index.DB().WriteReindexing(true);
            // If we're reindexing in prune mode, wipe away unusable block files and all undo data files
            if (block_files.IsPruneMode()) block_files.CleanupBlockRevFiles();
        }

        if (m_shutdown_status.IsShutdownRequested()) return {ChainstateLoadStatus::INTERRUPTED, {}};

        // LoadBlockIndex will load the pruned flag if we've ever removed a
        // block file from disk.
        // Note that it also sets the reindexing flag based on the disk flag!
        // From here on out IsReindexing() and wipe_block_tree mean something different!
        if (!LoadBlockIndex()) {
            if (m_shutdown_status.IsShutdownRequested()) return {ChainstateLoadStatus::INTERRUPTED, {}};
            return {ChainstateLoadStatus::FAILURE, _("Error loading block database")};
        }

        // A wrong genesis is most likely another network's data directory: there is nothing to reindex.
        if (!m_block_index.Entries().empty() && !m_block_index.LookupBlockIndex(Settings().GenesisBlock().GetHash())) {
            return {ChainstateLoadStatus::FAILURE_INCOMPATIBLE_DB, _("Incorrect or no genesis block found. Wrong datadir for network?")};
        }

        // Check for changed -prune state.  What we are concerned about is a user who has pruned blocks
        // in the past, but is now trying to run unpruned.
        if (HavePruned() && !block_files.IsPruneMode()) {
            return {ChainstateLoadStatus::FAILURE, _("You need to rebuild the database using -reindex to go back to unpruned mode.  This will redownload the entire blockchain")};
        }

        // At this point blocktree args are consistent with what's on disk.
        // If we're not mid-reindex (based on disk + args), add a genesis block on disk
        // (otherwise we use the one already on disk).
        // This is called again by the block import after the reindex completes.
        if (!IsReindexing() && !chainstate.LoadGenesisBlock()) {
            return {ChainstateLoadStatus::FAILURE, _("Error initializing block database")};
        }

        // At this point we're either in reindex or we've loaded a useful
        // block tree into the block index!
        chainstate.InitCoinsDB(m_options.coin_db_cache, false, wipe_block_tree || IsReindexingChainState());

        // Reset the issued colorIds before ReplayBlocks so that DisconnectBlock
        // inside the replay can stage erases that CommitToBatch writes atomically
        // with the replay's UTXO flush.
        m_issued_colorids = CIssuedColorIds();

        // If necessary, upgrade from older database format.
        // This is a no-op if we cleared the coinsviewdb with -reindex or -reindex-chainstate
        if (!chainstate.CoinsDB().Upgrade(m_shutdown_status)) {
            if (m_shutdown_status.IsShutdownRequested()) return {ChainstateLoadStatus::INTERRUPTED, {}};
            return {ChainstateLoadStatus::FAILURE, _("Error upgrading chainstate database")};
        }

        // ReplayBlocks is a no-op if we cleared the coinsviewdb with -reindex or -reindex-chainstate
        if (!chainstate.ReplayBlocks()) {
            return {ChainstateLoadStatus::FAILURE, _("Unable to replay blocks. You will need to rebuild the database using -reindex-chainstate.")};
        }

        // The on-disk coinsdb is now in a good state, create the cache
        chainstate.InitCoinsCache();

        const bool is_coinsview_empty{wipe_block_tree || IsReindexingChainState() || chainstate.CoinsTip().GetBestBlock().IsNull()};
        if (!is_coinsview_empty) {
            // LoadChainTip sets the active chain based on the coins tip's best block
            if (!chainstate.LoadChainTip()) {
                return {ChainstateLoadStatus::FAILURE, _("Error initializing block database")};
            }
            assert(ActiveChain().Tip() != nullptr);
        }

        if (!wipe_block_tree) {
            // Note that RewindBlockIndex MUST run even if we're about to -reindex-chainstate.
            // It reduces validity/have-data flags in the block index and rebuilds
            // setBlockIndexCandidates for the current active chain.
            uiInterface.InitMessage(_("Rewinding blocks..."));
            if (!RewindBlockIndex()) {
                return {ChainstateLoadStatus::FAILURE, _("Unable to rewind the database to a pre-fork state. You will need to redownload the blockchain")};
            }
        }

        // The issued NON_REISSUABLE and NFT colorIds live in the chainstate database, so
        // -reindex and -reindex-chainstate wipe them with the coins, and ConnectBlock rebuilds both.
        std::set<ColorIdentifier> color_ids;
        if (!chainstate.CoinsDB().LoadIssuedColorIds(color_ids)) {
            return {ChainstateLoadStatus::FAILURE, _("Failed to load issued colorId set from chainstate database")};
        }
        m_issued_colorids.SetConfirmed(std::move(color_ids));

        if (!is_coinsview_empty) {
            uiInterface.InitMessage(_("Verifying blocks..."));
            if (HavePruned() && int64_t{CheckBlocks()} > BlockFileManager::MIN_BLOCKS_TO_KEEP) {
                LogPrintf("Prune: pruned datadir may not have more than %d blocks; only checking available blocks\n",
                    BlockFileManager::MIN_BLOCKS_TO_KEEP);
            }

            const CBlockIndex* tip = ActiveChain().Tip();
            if (tip && tip->nTime > GetAdjustedTime() + 2 * 60 * 60) {
                return {ChainstateLoadStatus::FAILURE, _("The block database contains a block which appears to be from the future. "
                        "This may be due to your computer's date and time being set incorrectly. "
                        "Only rebuild the block database if you are sure that your computer's date and time are correct")};
            }

            if (!CVerifyDB().VerifyDB(chainstate, &chainstate.CoinsDB(), CheckLevel(), CheckBlocks())) {
                if (m_shutdown_status.IsShutdownRequested()) return {ChainstateLoadStatus::INTERRUPTED, {}};
                return {ChainstateLoadStatus::FAILURE, _("Corrupted block database detected")};
            }
        }
    } catch (const std::exception& e) {
        LogPrintf("%s\n", e.what());
        return {ChainstateLoadStatus::FAILURE, _("Error opening block database")};
    }
    return {};
}
