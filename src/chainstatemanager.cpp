// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainstatemanager.h>

#include <blockindex.h>
#include <chain.h>
#include <chainstate.h>
#include <primitives/block.h>
#include <primitives/xfieldvalues.h>
#include <txdb.h>

#include <assert.h>
#include <utility>

ChainstateManager::ChainstateManager(CMainSignals& signals) : m_signals(signals) {}

ChainstateManager::~ChainstateManager() = default;

void ChainstateManager::InitOptions(const Options& options)
{
    m_options = std::make_unique<const Options>(options);
}

void ChainstateManager::InitXFieldIndex()
{
    m_block_index.InitXFieldIndex(Settings().GenesisBlock());
}

void ChainstateManager::InitConsensusSettings(std::unique_ptr<const ConsensusSettings> settings)
{
    m_consensus_settings = std::move(settings);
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

void ChainstateManager::InitBlockFileManager(const BlockFileManager::Options& options)
{
    m_block_file_manager = std::make_unique<BlockFileManager>(options, m_block_index, Notifications());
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

bool ChainstateManager::ShouldWipeBlockTree()
{
    return m_reindexing || m_options->fReloadXField;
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

void ChainstateManager::InitializeChainstate(CTxMemPool& mempool)
{
    m_active_chainstate = std::make_unique<Chainstate>(*this, mempool);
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
