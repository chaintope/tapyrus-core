// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_CHAINSTATEMANAGER_H
#define TAPYRUS_CHAINSTATEMANAGER_H

#include <blockfilemanager.h>
#include <blockindexmap.h>
#include <consensussettings.h>
#include <cs_main.h>
#include <blockverificationrules.h>
#include <dboptions.h>
#include <issuedcolorids.h>
#include <primitives/block.h>
#include <sync.h>
#include <uint256.h>
#include <validationcache.h>
#include <verificationprogress.h>
#include <xfieldindex.h>

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class CBlock;
class CBlockHeader;
class CBlockIndex;
class CChain;
class CCoinsViewCache;
class CMainSignals;
class CFederationParams;
class Chainstate;
class ChainNotifications;
class ShutdownStatus;
class CTxMemPool;
class CValidationState;

static const int64_t DEFAULT_MAX_TIP_AGE = 24 * 60 * 60;
static const bool DEFAULT_CHECKPOINTS_ENABLED = true;
/** Maximum number of script-checking threads allowed */
static const int MAX_SCRIPTCHECK_THREADS = 16;
/** -par default (number of script-checking threads, 0 = auto) */
static const int DEFAULT_SCRIPTCHECK_THREADS = 0;
/** Default for -stopatheight */
static const int DEFAULT_STOPATHEIGHT = 0;
/** Default for -checkblocks */
static const signed int DEFAULT_CHECKBLOCKS = 6;
/** Default for -checklevel */
static const unsigned int DEFAULT_CHECKLEVEL = 3;

/**
 * Owns the node's chain-wide state, as Bitcoin Core's ChainstateManager does.
 * So far it holds the issued colorIds of the active chain,
 * the consensus settings, the block index with its xfield changes, the block files, the start-up options,
 * the best block, the best header, the best invalid block, the active chainstate,
 * the verification progress estimate, the validation caches and the
 * notifications it reports to.
 */
/** How a chain load ended, as Core's ChainstateLoadStatus. */
enum class ChainstateLoadStatus : uint8_t {
    SUCCESS,
    //! A failure that reindexing may fix.
    FAILURE,
    //! The data directory holds another network's chain.
    FAILURE_INCOMPATIBLE_DB,
    //! A shutdown was requested during the load; nothing failed.
    INTERRUPTED,
};

/** A chain load's status and, for a failure, what to tell the user. */
struct ChainstateLoadResult {
    ChainstateLoadStatus status{ChainstateLoadStatus::SUCCESS};
    std::string error;
};

class ChainstateManager
{
public:
    /** Read once from tapyrus.conf and the command line at start-up, by NodeArgsManager, and fixed for the node's lifetime. */
    struct Options {
        /** -reindex: the block index and the coins database are rebuilt from the block files. */
        bool reindex{false};
        /** -reindex-chainstate: the coins database is rebuilt from the block files. */
        bool fReindexChainState{false};
        /** -checkblockindex: the block index is checked for consistency after every change. */
        bool fCheckBlockIndex{false};
        /** -checkpoints: headers that fork from the chain below the last checkpoint are rejected. */
        bool fCheckpointsEnabled{DEFAULT_CHECKPOINTS_ENABLED};
        /** Block hash whose ancestors we will assume to have valid scripts without checking them. */
        uint256 hashAssumeValid;
        /** If the tip is older than this (in seconds), the node is considered to be in initial block download. */
        int64_t nMaxTipAge{DEFAULT_MAX_TIP_AGE};
        /** Script-check worker threads; 0 checks scripts on the connecting thread. */
        int32_t nScriptCheckThreads{0};
        /** Bytes the in-memory coins cache may use: what -dbcache leaves after the databases. */
        uint64_t nCoinCacheUsage{0};
        /** -stopatheight: the node shuts down once the chain reaches this height; 0 never. */
        int32_t nStopAtHeight{DEFAULT_STOPATHEIGHT};
        /** -checkblocks: blocks verified at start-up and by default in verifychain; 0 all. */
        int32_t nCheckBlocks{DEFAULT_CHECKBLOCKS};
        /** -checklevel: how thoroughly they are verified (0-4). */
        int32_t nCheckLevel{DEFAULT_CHECKLEVEL};
        /** What the coins, block index and index databases are opened with. */
        DBOptions db_options;
        /** How the coins database writes its changes. */
        CoinsViewOptions coins_view_options;
        /** The block tree and coins databases' caches, in bytes: their share of -dbcache. */
        int64_t block_tree_db_cache{0};
        int64_t coin_db_cache{0};
        /** Bytes for each of the signature and script execution caches: half of -maxsigcachesize. */
        uint64_t validation_cache_bytes{0};
    };

    /** Builds the options, and the block file manager's, from the arguments; implemented by NodeArgsManager,
     *  which keeps the argument names. */
    class OptionsBuilder : public BlockFileManager::OptionsBuilder
    {
    public:
        virtual Options BuildChainstateOptions() const = 0;

    protected:
        ~OptionsBuilder() = default;
    };

    //! Builds everything the chain needs, without starting a thread or reading the databases:
    //! the block file manager, the chainstate, which updates mempool as the tip moves, the
    //! consensus settings and xfields from the genesis block, and the sized validation caches.
    //! The genesis block is only parsed here; it is validated when the chain loads, like any
    //! other block. notifications hears of fatal errors, the fork warnings and the loaded
    //! chain; signals delivers what the chain does to its subscribers. The built options are
    //! fixed for the manager's life. @throws OptionsError for an invalid option.
    ChainstateManager(const OptionsBuilder& builder, const CFederationParams& federation, const std::vector<unsigned char>& genesis_block,
                      CTxMemPool& mempool, ChainNotifications& notifications, const ShutdownStatus& shutdown_status, CMainSignals& signals);
    //! Stops the chain load, if it is still running.
    ~ChainstateManager();

    //! Starts the script-check threads and the chain load on its own thread, which reports
    //! ReportChainLoaded() through the notifications. A load that fails reports its error and
    //! requests a shutdown; with the GUI it first asks whether to reindex.
    void Start();
    //! Waits for the chain load to finish; it stops early once a shutdown is requested.
    void Stop();
    //! Lets the chain prune, and prunes what it can at once. Init calls it once the wallets
    //! have rescanned the blocks they need.
    void AllowPruning();

    //! Long chain loops (block activation, mempool loading, block verification) stop once it says a shutdown is requested.
    const ShutdownStatus& GetShutdownStatus() const { return m_shutdown_status; }
    //! What validation tells its subscribers through: blocks connected, transactions accepted.
    CMainSignals& ValidationSignals() const { return m_signals; }

    /** -reindex-chainstate: the coins database is rebuilt from the block files. */
    bool IsReindexingChainState() const { return m_options.fReindexChainState; }
    /** -checkblockindex: the block index is checked for consistency after every change. */
    bool ChecksBlockIndex() const { return m_options.fCheckBlockIndex; }
    /** The block whose ancestors' scripts are assumed valid; null for none. */
    const uint256& AssumeValidBlock() const { return m_options.hashAssumeValid; }
    /** A tip older than this, in seconds, keeps the node in initial block download. */
    int64_t MaxTipAge() const { return m_options.nMaxTipAge; }
    /** Script-check worker threads; 0 checks scripts on the connecting thread. */
    int32_t ScriptCheckThreads() const { return m_options.nScriptCheckThreads; }
    /** Bytes the in-memory coins cache may use. */
    uint64_t CoinCacheUsage() const { return m_options.nCoinCacheUsage; }
    /** -stopatheight: the node shuts down once the chain reaches it; 0 never. */
    int32_t StopAtHeight() const { return m_options.nStopAtHeight; }
    /** -checkblocks: blocks verified at start-up and by default in verifychain; 0 all. */
    int32_t CheckBlocks() const { return m_options.nCheckBlocks; }
    /** -checklevel: how thoroughly they are verified (0-4). */
    int32_t CheckLevel() const { return m_options.nCheckLevel; }
    /** What the coins, block index and index databases are opened with. */
    const DBOptions& DatabaseOptions() const { return m_options.db_options; }
    /** How the coins database writes its changes. */
    const CoinsViewOptions& CoinsDBWriteOptions() const { return m_options.coins_view_options; }

    /** The headers that change an xfield, and the values after the active tip; readable without cs_main. */
    const CXFieldIndex& XFieldIndex() const { return m_block_index.XFieldIndex(); }

    const ConsensusSettings& Settings() const;

    /**
     * The rules a block on prevBlockHash is verified with: its height, its
     * script flags, and the aggregate key and max block size from the xfield
     * changes among the headers it follows, connected or not. A null hash is
     * genesis's parent. Empty when prevBlockHash is not in the block index.
     */
    std::optional<BlockVerificationRules> RulesToVerifyBlock(const uint256& prevBlockHash) const;
    /** The rules a block on prev is verified with, for a caller that holds the parent's entry; null is genesis's parent. */
    BlockVerificationRules RulesToVerifyBlockOn(const CBlockIndex* prev) const;

    /** The NON_REISSUABLE and NFT colorIds issued on the active chain; they change with the tip. */
    CIssuedColorIds& IssuedColorIds() EXCLUSIVE_LOCKS_REQUIRED(cs_main) { return m_issued_colorids; }

    /** Every block header we know of, by hash, and the block tree database. */
    BlockIndexMap& BlockIndex() { return m_block_index; }

    /** The best header we've seen so far; getheaders requests start from it. */
    CBlockIndex* BestHeader() const EXCLUSIVE_LOCKS_REQUIRED(cs_main) { return m_best_header; }
    /** Makes pindex the best header if it is higher than the current one, or there is none. */
    void ConsiderBestHeader(CBlockIndex* pindex) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** The highest block found invalid. */
    CBlockIndex* BestInvalid() const EXCLUSIVE_LOCKS_REQUIRED(cs_main) { return m_best_invalid; }
    /** Makes pindex the best invalid block if it is higher than the current one, or there is none. */
    void ConsiderBestInvalid(CBlockIndex* pindex) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Forgets the best invalid block if it is pindex, which is valid again. */
    void ClearBestInvalid(const CBlockIndex* pindex) EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    /** The signature and script execution caches, sized by the options when the manager is built. */
    ValidationCache& ValidationCaches() { return m_validation_cache; }

    /** How far chain sync has got; readable without cs_main. */
    VerificationProgress& Progress() { return m_progress; }
    //! The estimated progress of the active tip.
    double GuessTipProgress();
    //! A locator for the best header, built on the active chain.
    CBlockLocator BestHeaderLocator() const EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    /** Where fatal errors, the fork warnings and the loaded chain are reported; NodeContext owns it. */
    ChainNotifications& Notifications() const { return m_notifications; }

    BlockFileManager& GetBlockFileManager() { assert(m_block_file_manager); return *m_block_file_manager; }
    /** Destroys the block file manager before the notifications it reports to. */
    void ReleaseBlockFileManager() { m_block_file_manager.reset(); }

    /** Set while the block files are reindexed; restored from the block tree when an earlier reindex was interrupted. */
    bool IsReindexing() const { return m_reindexing; }
    void SetReindexing(bool reindexing) { m_reindexing = reindexing; }
    /** True if any block files have ever been pruned. */
    bool HavePruned() const EXCLUSIVE_LOCKS_REQUIRED(cs_main) { return m_have_pruned; }
    /** Records in the block tree, once, that block files have been pruned. */
    void RecordPruned() EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Reads the pruned and reindexing flags from the block tree. */
    void LoadPersistentFlags() EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Forgets the pruned flag, as when the block index is unloaded. */
    void UnloadPersistentFlags() EXCLUSIVE_LOCKS_REQUIRED(cs_main) { m_have_pruned = false; }

    /** True while blocks are imported or reindexed; incoming blocks are ignored then. */
    bool LoadingBlocks();
    /** Reads the block of this index entry, checking its header against the rules at its height. */
    bool ReadBlock(CBlock& block, const CBlockIndex* pindex);
    /** Whether the block of this index entry has been pruned. */
    bool IsBlockPruned(const CBlockIndex* pblockindex) const EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    bool HasChainstate() const { return m_active_chainstate != nullptr; }

    Chainstate& ActiveChainstate() const;
    CChain& ActiveChain() const;

    /** Import blocks from an external file */
    bool LoadExternalBlockFile(FILE* fileIn, CDiskBlockPos* dbp = nullptr);

    /**
     * Checks a block, stores it and activates the best chain; the block need not
     * extend the tip. fForceProcessing stores it even if it was not requested;
     * fNewBlock, if given, tells whether it was new. Returns false only if the
     * block could not be stored or activating the best chain failed.
     */
    bool ProcessNewBlock(const std::shared_ptr<const CBlock> pblock, bool fForceProcessing, bool* fNewBlock) LOCKS_EXCLUDED(cs_main);
    /**
     * Adds the headers to the block index, checking each against its parent; the
     * headers need not extend the tip. ppindex gets the last one accepted and
     * first_invalid the first one rejected.
     */
    bool ProcessNewBlockHeaders(const std::vector<CBlockHeader>& headers, CValidationState& state, const CBlockIndex** ppindex = nullptr, CBlockHeader* first_invalid = nullptr) LOCKS_EXCLUDED(cs_main);

    /** Loads the block index and the block file info from the block tree, unless the node reindexes. */
    bool LoadBlockIndex() EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Forgets the block index, the active tip and mempool's transactions, so the index can be loaded again.
     *  Not for use once peers are connected, which assume a consistent index. */
    void UnloadBlockIndex();
    /** Rewinds the active chain to the blocks it has data for, then flushes. */
    bool RewindBlockIndex();

    //! Starts the script-check queue with the -par threads from the options.
    void StartScriptCheckWorkerThreads();
    /** The last checkpoint in the block index, or null when -checkpoints is off. */
    const CBlockIndex* GetLastCheckpointIfEnabled() EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    //! Records hash as the active tip and wakes the waiters; the tip update calls it.
    void NotifyBestBlock(const uint256& hash) LOCKS_EXCLUDED(m_best_block_mutex);
    //! Waits until deadline, a tip other than old_tip, or a wake-up; returns the tip.
    uint256 WaitForBestBlock(const uint256& old_tip, std::chrono::steady_clock::time_point deadline) LOCKS_EXCLUDED(m_best_block_mutex);
    //! Wakes every waiter so it can see that RPC has stopped.
    void InterruptBestBlockWaits();

private:
    //! The hash of the active tip; getblocktemplate long-polls on it.
    Mutex m_best_block_mutex;
    CConditionVariable m_best_block_cv;
    uint256 m_best_block GUARDED_BY(m_best_block_mutex);

    bool LoadBlockIndexDB() EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    //! The chain load thread: loads the block index and the chain, and reports the result.
    void LoadChain();
    //! One attempt at loading them.
    ChainstateLoadResult LoadChainOnce(bool wipe_block_tree) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Tells the GUI when the best header changes. */
    void NotifyHeaderTip() LOCKS_EXCLUDED(cs_main);

    const Options m_options;
    CIssuedColorIds m_issued_colorids GUARDED_BY(cs_main);
    CBlockIndex* m_best_header GUARDED_BY(cs_main){nullptr};
    CBlockIndex* m_best_invalid GUARDED_BY(cs_main){nullptr};
    VerificationProgress m_progress;
    ValidationCache m_validation_cache;
    std::unique_ptr<const ConsensusSettings> m_consensus_settings;
    //! Declared before the block file manager, which keeps a reference to it.
    BlockIndexMap m_block_index;
    ChainNotifications& m_notifications;
    const ShutdownStatus& m_shutdown_status;
    CMainSignals& m_signals;
    //! A pointer, so Shutdown can destroy it before the notifications it reports to.
    std::unique_ptr<BlockFileManager> m_block_file_manager;
    //! Read by the network thread while the import thread clears it.
    std::atomic_bool m_reindexing{false};
    bool m_have_pruned GUARDED_BY(cs_main) = false;
    //! The only chainstate; the manager decides which chainstate is active, as in Core.
    std::unique_ptr<Chainstate> m_active_chainstate;
    //! Disk positions of reindexed blocks whose parent is not loaded yet, by parent hash.
    //! Only the import thread uses it.
    std::multimap<uint256, CDiskBlockPos> m_blocks_unknown_parent;
    //! The best header NotifyHeaderTip last reported.
    CBlockIndex* m_last_notified_header GUARDED_BY(cs_main){nullptr};
    //! Loads the chain at start-up; joined by Stop().
    std::thread m_load_thread;
};

#endif // TAPYRUS_CHAINSTATEMANAGER_H
