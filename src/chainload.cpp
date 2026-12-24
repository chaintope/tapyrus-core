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

ChainstateLoadResult ChainstateManager::LoadChain()
{
    uiInterface.InitMessage(_("Loading block index..."));
    LOCK(cs_main);
    const int64_t start_time{GetTimeMillis()};
    // Whether the block tree is wiped is read before LoadBlockIndex, which can switch reindexing on to resume an interrupted reindex.
    ChainstateLoadResult result{LoadChainOnce(IsReindexing())};
    if (result.status == ChainstateLoadStatus::SUCCESS) {
        LogInfo(" block index %15dms\n", GetTimeMillis() - start_time);
        LogInfo("Block index size = %u\n", m_block_index.Entries().size());
    }
    return result;
}

ChainstateLoadResult ChainstateManager::LoadChainOnce(bool wipe_block_tree)
{
    AssertLockHeld(cs_main);
    const BlockFileManager& block_files = GetBlockFileManager();
    Chainstate& chainstate = ActiveChainstate();
    try {
        UnloadBlockIndex();
        {
            LOCK(chainstate.m_cs_utxo);
            chainstate.ResetCoinsViews();
        }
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
        bool upgraded;
        {
            LOCK(chainstate.m_cs_utxo);
            upgraded = chainstate.CoinsDB().Upgrade(m_shutdown_status);
        }
        if (!upgraded) {
            if (m_shutdown_status.IsShutdownRequested()) return {ChainstateLoadStatus::INTERRUPTED, {}};
            return {ChainstateLoadStatus::FAILURE, _("Error upgrading chainstate database")};
        }

        // ReplayBlocks is a no-op if we cleared the coinsviewdb with -reindex or -reindex-chainstate
        if (!chainstate.ReplayBlocks()) {
            return {ChainstateLoadStatus::FAILURE, _("Unable to replay blocks. You will need to rebuild the database using -reindex-chainstate.")};
        }

        // The on-disk coinsdb is now in a good state, create the cache
        chainstate.InitCoinsCache();

        bool is_coinsview_empty{wipe_block_tree || IsReindexingChainState()};
        if (!is_coinsview_empty) {
            LOCK(chainstate.m_cs_utxo);
            is_coinsview_empty = chainstate.CoinsTip().GetBestBlock().IsNull();
        }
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
        bool color_ids_loaded;
        {
            LOCK(chainstate.m_cs_utxo);
            color_ids_loaded = chainstate.CoinsDB().LoadIssuedColorIds(color_ids);
        }
        if (!color_ids_loaded) {
            return {ChainstateLoadStatus::FAILURE, _("Failed to load issued colorId set from chainstate database")};
        }
        m_issued_colorids.SetConfirmed(std::move(color_ids));

        if (!is_coinsview_empty) {
            uiInterface.InitMessage(_("Verifying blocks..."));
            if (HavePruned() && int64_t{CheckBlocks()} > BlockFileManager::MIN_BLOCKS_TO_KEEP) {
                LogInfo("Prune: pruned datadir may not have more than %d blocks; only checking available blocks\n",
                    BlockFileManager::MIN_BLOCKS_TO_KEEP);
            }

            const CBlockIndex* tip = ActiveChain().Tip();
            if (tip && tip->nTime > GetAdjustedTime() + 2 * 60 * 60) {
                return {ChainstateLoadStatus::FAILURE, _("The block database contains a block which appears to be from the future. "
                        "This may be due to your computer's date and time being set incorrectly. "
                        "Only rebuild the block database if you are sure that your computer's date and time are correct")};
            }

            LOCK(chainstate.m_cs_utxo);
            if (!CVerifyDB().VerifyDB(chainstate, &chainstate.CoinsDB(), CheckLevel(), CheckBlocks())) {
                if (m_shutdown_status.IsShutdownRequested()) return {ChainstateLoadStatus::INTERRUPTED, {}};
                return {ChainstateLoadStatus::FAILURE, _("Corrupted block database detected")};
            }
        }
    } catch (const std::exception& e) {
        LogInfo("%s\n", e.what());
        return {ChainstateLoadStatus::FAILURE, _("Error opening block database")};
    }
    return {};
}
