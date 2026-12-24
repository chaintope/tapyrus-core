// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <interfaces/chain.h>

#include <interfaces/handler.h>

#include <blockindex.h>
#include <chain.h>
#include <chainstate.h>
#include <chainstatemanager.h>
#include <connman.h>
#include <consensus/validation.h>
#include <mempoolaccept.h>
#include <net_processing.h>
#include <nodecontext.h>
#include <signalsmanager.h>
#include <policy/fees.h>
#include <policy/policysettings.h>
#include <policy/rbf.h>
#include <primitives/block.h>
#include <primitives/xfieldvalues.h>
#include <pubkey.h>
#include <rpc/mining.h>
#include <txmempool.h>
#include <utilmemory.h>
#include <validation.h>
#include <validationinterface.h>
#include <xfieldindex.h>

namespace interfaces {
namespace {

//! Keeps notifications subscribed to the node's validation events until it is disconnected or destroyed.
class NotificationsHandlerImpl : public Handler
{
public:
    NotificationsHandlerImpl(CMainSignals& signals, CValidationInterface& notifications)
        : m_signals(signals), m_notifications(&notifications)
    {
        m_signals.RegisterValidationInterface(m_notifications);
    }
    ~NotificationsHandlerImpl() override { disconnect(); }
    void disconnect() override
    {
        if (m_notifications) {
            m_signals.UnregisterValidationInterface(m_notifications);
            m_notifications = nullptr;
        }
    }

private:
    CMainSignals& m_signals;
    CValidationInterface* m_notifications;
};

class ChainImpl : public Chain
{
public:
    explicit ChainImpl(NodeContext& node) : m_node(node) {}

    CFeeRate estimateSmartFee(int num_blocks, bool conservative, FeeCalculation* calc) const override
    {
        return m_node.fee_estimator->estimateSmartFee(num_blocks, calc, conservative);
    }

    unsigned int estimateMaxBlocks() const override
    {
        return m_node.fee_estimator->HighestTargetTracked(FeeEstimateHorizon::LONG_HALFLIFE);
    }

    void RequestShutdown() override { m_node.notifications.ReportShutdownRequested(); }
    bool IsShutdownRequested() override { return m_node.shutdown_status.IsShutdownRequested(); }

    CFeeRate mempoolMinFee() const override
    {
        return m_node.mempool->GetMinFee();
    }

    bool hasDescendantsInMempool(const uint256& txid) const override
    {
        LOCK(m_node.mempool->cs);
        auto it = m_node.mempool->mapTx.find(txid);
        return it != m_node.mempool->mapTx.end() && it->GetCountWithDescendants() > 1;
    }

    std::vector<CTransactionRef> mempoolTransactions() const override
    {
        std::vector<CTransactionRef> txs;
        for (const TxMempoolInfo& info : m_node.mempool->infoAll()) txs.push_back(info.tx);
        return txs;
    }

    void getTransactionAncestry(const uint256& txid, size_t& ancestors, size_t& descendants) const override
    {
        m_node.mempool->GetTransactionAncestry(txid, ancestors, descendants);
    }

    bool checkChainLimits(const CTransactionRef& tx) const override
    {
        LockPoints lp;
        CTxMemPoolEntry entry(tx, 0, 0, 0, false, 0, lp);
        CTxMemPool::setEntries ancestors;
        std::string error;
        LOCK(m_node.mempool->cs);
        return m_node.mempool->CalculateMemPoolAncestors(entry, ancestors, g_policy_settings->ancestorLimit, g_policy_settings->ancestorSizeLimit,
                                                         g_policy_settings->descendantLimit, g_policy_settings->descendantSizeLimit, error);
    }

    RBFTransactionState isRBFOptIn(const CTransaction& tx) const override
    {
        LOCK(m_node.mempool->cs);
        return IsRBFOptIn(tx, *m_node.mempool);
    }

    bool broadcastTransaction(const CTransactionRef& tx, CAmount max_tx_fee, bool relay, CValidationState& state) override
    {
        LOCK(::cs_main);
        if (!m_node.mempool->exists(tx->GetHashMalFix())) {
            MempoolAcceptOptions options;
            options.max_tx_fee = max_tx_fee;
            MempoolAcceptResult result;
            if (!Chainman().ActiveChainstate().AcceptToMemoryPool(tx, options, result)) {
                state = result.state;
                return false;
            }
        }
        if (relay && m_node.peerman) {
            m_node.peerman->RelayTransaction(*tx);
        }
        return true;
    }

    WalletNotifications& notifications() const override
    {
        return m_node.notifications;
    }

    bool isReadyToBroadcast() override
    {
        return !Chainman().LoadingBlocks() && !Chainman().ActiveChainstate().IsInitialBlockDownload();
    }

    std::optional<int> getHeight() override
    {
        LOCK(cs_main);
        const int height = ActiveChain().Height();
        if (height >= 0) return height;
        return std::nullopt;
    }

    uint256 getBlockHash(int height) override
    {
        LOCK(cs_main);
        const CBlockIndex* block = ActiveChain()[height];
        assert(block);
        return block->GetBlockHash();
    }

    bool haveBlockOnDisk(int height) override
    {
        LOCK(cs_main);
        const CBlockIndex* block = ActiveChain()[height];
        return block && (block->nStatus & BLOCK_HAVE_DATA) != 0 && block->nTx > 0;
    }

    CBlockLocator getTipLocator() override
    {
        LOCK(cs_main);
        return ActiveChain().GetLocator();
    }

    std::optional<int> findLocatorFork(const CBlockLocator& locator) override
    {
        LOCK(cs_main);
        if (const CBlockIndex* fork = Chainman().ActiveChainstate().FindForkInGlobalIndex(locator)) {
            return fork->nHeight;
        }
        return std::nullopt;
    }

    bool checkFinalTx(const CTransaction& tx) override
    {
        LOCK(cs_main);
        return Chainman().ActiveChainstate().CheckFinalTx(tx);
    }

    bool findBlock(const uint256& hash, const FoundBlock& block) override
    {
        const CBlockIndex* index = Chainman().BlockIndex().LookupBlockIndexShared(hash);
        if (!FillIndexData(index, block, Chainman().ActiveChain().Tip())) return false;
        FillBlockData(index, block);
        return true;
    }

    bool findNextBlock(const uint256& block_hash, int block_height, const FoundBlock& next, bool* reorg) override
    {
        const CBlockIndex* index;
        {
            LOCK(cs_main);
            const CBlockIndex* block = ActiveChain()[block_height];
            if (block && block->GetBlockHash() != block_hash) block = nullptr;
            if (reorg) *reorg = !block;
            index = block ? ActiveChain()[block_height + 1] : nullptr;
            if (!FillIndexData(index, next, ActiveChain().Tip())) return false;
        }
        FillBlockData(index, next);
        return true;
    }

    bool findFirstBlockWithTimeAndHeight(int64_t min_time, int min_height, const FoundBlock& block) override
    {
        const CBlockIndex* index;
        {
            LOCK(cs_main);
            index = ActiveChain().FindEarliestAtLeast(min_time, min_height);
            if (!FillIndexData(index, block, ActiveChain().Tip())) return false;
        }
        FillBlockData(index, block);
        return true;
    }

    bool findAncestorByHeight(const uint256& block_hash, int ancestor_height, const FoundBlock& ancestor_out) override
    {
        const CBlockIndex* ancestor = nullptr;
        if (const CBlockIndex* block = Chainman().BlockIndex().LookupBlockIndexShared(block_hash)) {
            ancestor = block->GetAncestor(ancestor_height);
        }
        if (!FillIndexData(ancestor, ancestor_out, Chainman().ActiveChain().Tip())) return false;
        FillBlockData(ancestor, ancestor_out);
        return true;
    }

    bool findAncestorByHash(const uint256& block_hash, const uint256& ancestor_hash, const FoundBlock& ancestor_out) override
    {
        const CBlockIndex* block = Chainman().BlockIndex().LookupBlockIndexShared(block_hash);
        const CBlockIndex* ancestor = Chainman().BlockIndex().LookupBlockIndexShared(ancestor_hash);
        if (block && ancestor && block->GetAncestor(ancestor->nHeight) != ancestor) ancestor = nullptr;
        if (!FillIndexData(ancestor, ancestor_out, Chainman().ActiveChain().Tip())) return false;
        FillBlockData(ancestor, ancestor_out);
        return true;
    }

    bool findCommonAncestor(const uint256& block_hash1, const uint256& block_hash2, const FoundBlock& ancestor_out, const FoundBlock& block1_out, const FoundBlock& block2_out) override
    {
        const CBlockIndex* block1 = Chainman().BlockIndex().LookupBlockIndexShared(block_hash1);
        const CBlockIndex* block2 = Chainman().BlockIndex().LookupBlockIndexShared(block_hash2);
        const CBlockIndex* ancestor = block1 && block2 ? LastCommonAncestor(block1, block2) : nullptr;
        // Fill all three, even if the ancestor is missing.
        const CBlockIndex* tip = Chainman().ActiveChain().Tip();
        const bool ancestor_found = FillIndexData(ancestor, ancestor_out, tip);
        const bool block1_found = FillIndexData(block1, block1_out, tip);
        const bool block2_found = FillIndexData(block2, block2_out, tip);
        const bool found = ancestor_found && block1_found && block2_found;
        FillBlockData(ancestor, ancestor_out);
        FillBlockData(block1, block1_out);
        FillBlockData(block2, block2_out);
        return found;
    }

    bool hasBlocks(const uint256& block_hash, int min_height, std::optional<int> max_height) override
    {
        // hasBlocks returns true if all ancestors of block_hash in specified
        // range have block data (are not pruned), false if any ancestors in
        // specified range are missing data.
        //
        // For simplicity and robustness, min_height and max_height are only
        // used to limit the range, and passing min_height that's too low or
        // max_height that's too high will not crash or change the result.
        LOCK(cs_main);
        if (const CBlockIndex* block = Chainman().BlockIndex().LookupBlockIndex(block_hash)) {
            if (max_height && block->nHeight >= *max_height) block = block->GetAncestor(*max_height);
            for (; block->nStatus & BLOCK_HAVE_DATA; block = block->pprev) {
                // Check pprev to not segfault if min_height is too low
                if (block->nHeight <= min_height || !block->pprev) return true;
            }
        }
        return false;
    }

    double guessVerificationProgress(const uint256& block_hash) override
    {
        LOCK(cs_main);
        return Chainman().Progress().Guess(Chainman().BlockIndex().LookupBlockIndex(block_hash));
    }

    bool havePruned() override
    {
        LOCK(cs_main);
        return Chainman().HavePruned();
    }

    bool isPruneMode() override
    {
        return Chainman().GetBlockFileManager().IsPruneMode();
    }

    bool isInitialBlockDownload() override
    {
        return Chainman().ActiveChainstate().IsInitialBlockDownload();
    }

    void waitForNotificationsIfTipChanged(const uint256& old_tip) override
    {
        if (!old_tip.IsNull()) {
            LOCK(cs_main);
            if (const CBlockIndex* tip = ActiveChain().Tip(); tip && old_tip == tip->GetBlockHash()) return;
        }
        m_node.signals->ValidationSignals().SyncWithValidationInterfaceQueue();
    }

    std::unique_ptr<Handler> handleNotifications(CValidationInterface& notifications) override
    {
        return std::make_unique<NotificationsHandlerImpl>(m_node.signals->ValidationSignals(), notifications);
    }

    uint32_t getMaxBlockSize() override
    {
        return Chainman().XFieldIndex().GetCurrentMaxBlockSize();
    }

    CPubKey getAggregatePubkey() override
    {
        XFieldAggPubKey aggpubkey;
        Chainman().XFieldIndex().GetLatest(TAPYRUS_XFIELDTYPES::AGGPUBKEY, aggpubkey);
        return aggpubkey.getPubKey();
    }

    void findCoins(std::map<COutPoint, Coin>& coins) override
    {
        Chainman().ActiveChainstate().FindCoins(coins);
    }

    CTransactionRef findTransaction(const uint256& txid) override
    {
        CTransactionRef tx;
        uint256 block_hash;
        if (!GetTransaction(Chainman(), m_node.GetTxIndex(), txid, tx, block_hash, /*fAllowSlow=*/true)) return nullptr;
        return tx;
    }

    std::vector<uint256> generateBlocks(const std::shared_ptr<CReserveScript>& coinbase_script, int num_blocks, const CKey& privkey) override
    {
        assert(m_node.policy);
        const UniValue hashes{::generateBlocks(Chainman(), *m_node.policy, coinbase_script, num_blocks, /*keepScript=*/true, privkey)};
        std::vector<uint256> result;
        for (size_t i = 0; i < hashes.size(); ++i) result.push_back(uint256S(hashes[i].get_str()));
        return result;
    }

private:
    ChainstateManager& Chainman() const { assert(m_node.chainman); return *m_node.chainman; }
    CChain& ActiveChain() EXCLUSIVE_LOCKS_REQUIRED(cs_main) { return Chainman().ActiveChain(); }

    //! Fills what the index entry holds; false if there is no entry. Needs no lock:
    //! the fixed fields never change. The caller reads the tip once per call and
    //! passes it, so all the blocks it fills are judged against the same tip.
    bool FillIndexData(const CBlockIndex* index, const FoundBlock& block, const CBlockIndex* tip)
    {
        if (!index) return false;
        if (block.m_hash) *block.m_hash = index->GetBlockHash();
        if (block.m_height) *block.m_height = index->nHeight;
        if (block.m_time) *block.m_time = index->GetBlockTime();
        if (block.m_max_time) *block.m_max_time = index->GetBlockTimeMax();
        if (block.m_mtp_time) *block.m_mtp_time = index->GetMedianTimePast();
        if (block.m_in_active_chain) {
            *block.m_in_active_chain = tip && tip->GetAncestor(index->nHeight) == index;
        }
        return true;
    }

    //! Reads the block from disk if asked for, without cs_main, so the node
    //! never waits on the read; a block without data reads as null.
    void FillBlockData(const CBlockIndex* index, const FoundBlock& block) LOCKS_EXCLUDED(cs_main)
    {
        if (index && block.m_data && !Chainman().ReadBlock(*block.m_data, *index)) block.m_data->SetNull();
    }

    NodeContext& m_node;
};

} // namespace

std::unique_ptr<Chain> MakeChain(NodeContext& node) { return MakeUnique<ChainImpl>(node); }

} // namespace interfaces
