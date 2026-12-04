// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainstatemanager.h>

#include <blockindex.h>
#include <chain.h>
#include <chainnotifications.h>
#include <chainstate.h>
#include <federationparams.h>
#include <primitives/block.h>
#include <primitives/xfieldvalues.h>
#include <shutdownstatus.h>
#include <txdb.h>
#include <ui_interface.h>
#include <util.h>

#include <algorithm>
#include <assert.h>
#include <ctime>

ChainstateManager::ChainstateManager(const OptionsBuilder& builder, const CFederationParams& federation, const std::vector<unsigned char>& genesis_block,
                                     CTxMemPool& mempool, ChainNotifications& notifications, const ShutdownStatus& shutdown_status, CMainSignals& signals)
    : m_options(builder.BuildChainstateOptions()),
      m_validation_cache(static_cast<size_t>(m_options.validation_cache_bytes)),
      m_consensus_settings(std::make_unique<const ConsensusSettings>(genesis_block, federation.Mode(), federation.NetworkId())),
      m_notifications(notifications),
      m_shutdown_status(shutdown_status),
      m_signals(signals),
      m_block_file_manager(std::make_unique<BlockFileManager>(builder, m_block_index, notifications)),
      m_reindexing(m_options.reindex),
      m_active_chainstate(std::make_unique<Chainstate>(*this, mempool))
{
    m_block_index.InitXFieldIndex(Settings().GenesisBlock());

    // The progress estimate starts from the genesis block's time, expecting a
    // transaction per block interval since, so it means something during IBD.
    if (!Settings().GenesisBlock().vtx.empty()) {
        const int64_t genesis_time{Settings().GenesisBlock().nTime};
        const double tx_rate{1.0 / CFederationParams::EXPECTED_BLOCK_TIME};
        const int64_t now{static_cast<int64_t>(std::time(nullptr))};
        const int64_t tx_count{std::max(int64_t{1}, static_cast<int64_t>((now - genesis_time) * tx_rate))};
        m_progress.Set({now, tx_count, tx_rate});
    }
}

ChainstateManager::~ChainstateManager()
{
    Stop();
}

void ChainstateManager::Start()
{
    if (ScriptCheckThreads()) StartScriptCheckWorkerThreads();
    m_load_thread = std::thread(&ChainstateManager::LoadChain, this);
}

void ChainstateManager::Stop()
{
    if (m_load_thread.joinable()) m_load_thread.join();
}

void ChainstateManager::AllowPruning()
{
    GetBlockFileManager().AllowPruning();
    // The prune that waited for the wallets' rescans.
    if (GetBlockFileManager().IsPruneMode() && !IsReindexing()) {
        uiInterface.InitMessage(_("Pruning blockstore..."));
        ActiveChainstate().PruneAndFlush();
    }
}


const ConsensusSettings& ChainstateManager::Settings() const
{
    assert(m_consensus_settings);
    return *m_consensus_settings;
}

std::optional<BlockVerificationRules> ChainstateManager::RulesToVerifyBlock(const uint256& prevBlockHash) const
{
    const CBlockIndex* prev{nullptr};
    if (!prevBlockHash.IsNull()) {
        LOCK(cs_main);
        prev = m_block_index.LookupBlockIndex(prevBlockHash);
        if (!prev)
            return std::nullopt;
    }
    return RulesToVerifyBlockOn(prev);
}

BlockVerificationRules ChainstateManager::RulesToVerifyBlockOn(const CBlockIndex* prev) const
{
    const CXFieldIndex& xfieldIndex = m_block_index.XFieldIndex();
    const XFieldAggPubKey aggregatePubKey = std::get<XFieldAggPubKey>(xfieldIndex.ValueAfter(TAPYRUS_XFIELDTYPES::AGGPUBKEY, prev));
    const XFieldMaxBlockSize maxBlockSize = std::get<XFieldMaxBlockSize>(xfieldIndex.ValueAfter(TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE, prev));
    const int32_t height = prev ? prev->nHeight + 1 : 0;
    return BlockVerificationRules(height, maxBlockSize.data, aggregatePubKey.getPubKey(), Settings().ScriptFlagsAt(height));
}

void ChainstateManager::ConsiderBestHeader(CBlockIndex* pindex)
{
    AssertLockHeld(cs_main);
    if (m_best_header == nullptr || m_best_header->nHeight < pindex->nHeight) m_best_header = pindex;
}

void ChainstateManager::ConsiderBestInvalid(CBlockIndex* pindex)
{
    AssertLockHeld(cs_main);
    if (m_best_invalid == nullptr || pindex->nHeight > m_best_invalid->nHeight) m_best_invalid = pindex;
}

void ChainstateManager::ClearBestInvalid(const CBlockIndex* pindex)
{
    AssertLockHeld(cs_main);
    if (m_best_invalid == pindex) m_best_invalid = nullptr;
}

void ChainstateManager::NotifyBestBlock(const uint256& hash)
{
    {
        UniqueLock lock(m_best_block_mutex);
        m_best_block = hash;
    }
    m_best_block_cv.notify_all();
}

uint256 ChainstateManager::WaitForBestBlock(const uint256& old_tip, std::chrono::steady_clock::time_point deadline)
{
    UniqueLock lock(m_best_block_mutex);
    if (m_best_block == old_tip) m_best_block_cv.wait_until(lock, deadline);
    return m_best_block;
}

void ChainstateManager::InterruptBestBlockWaits()
{
    m_best_block_cv.notify_all();
}

double ChainstateManager::GuessTipProgress()
{
    LOCK(cs_main);
    return m_progress.Guess(ActiveChain().Tip());
}

CBlockLocator ChainstateManager::BestHeaderLocator() const
{
    AssertLockHeld(cs_main);
    return ActiveChain().GetLocator(m_best_header);
}

bool ChainstateManager::LoadingBlocks()
{
    return m_block_file_manager->IsImporting() || m_reindexing;
}

bool ChainstateManager::ReadBlock(CBlock& block, const CBlockIndex* pindex)
{
    return m_block_file_manager->ReadBlockFromDisk(block, pindex, RulesToVerifyBlockOn(pindex->pprev));
}

bool ChainstateManager::IsBlockPruned(const CBlockIndex* pblockindex) const
{
    return (m_have_pruned && !(pblockindex->nStatus & BLOCK_HAVE_DATA) && pblockindex->nTx > 0);
}

void ChainstateManager::RecordPruned()
{
    if (!m_have_pruned) {
        m_block_index.DB().WriteFlag("prunedblockfiles", true);
        m_have_pruned = true;
    }
}

void ChainstateManager::LoadPersistentFlags()
{
    CBlockTreeDB& blocktree = m_block_index.DB();

    // Check whether we have ever pruned block & undo files
    blocktree.ReadFlag("prunedblockfiles", m_have_pruned);
    if (m_have_pruned)
        LogPrintf("LoadBlockIndexDB(): Block files have previously been pruned\n");

    // Check whether we need to continue reindexing
    bool fReindexing = false;
    blocktree.ReadReindexing(fReindexing);
    if (fReindexing) m_reindexing = true;
}

Chainstate& ChainstateManager::ActiveChainstate() const
{
    assert(m_active_chainstate);
    return *m_active_chainstate;
}

CChain& ChainstateManager::ActiveChain() const
{
    return ActiveChainstate().m_chain;
}
