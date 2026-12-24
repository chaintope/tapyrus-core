// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_WALLET_WALLETEVENTQUEUE_H
#define TAPYRUS_WALLET_WALLETEVENTQUEUE_H

#include <consensusconstants.h>
#include <interfaces/handler.h>
#include <policy/policysettings.h>
#include <validationinterface.h>
#include <wallet/wallet.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

/**
 * The wallets' own queue of validation events, run by the wallet thread.
 *
 * It subscribes to the node's validation interface once, and each callback
 * only queues the event. The queue holds at most MAX_PENDING_BLOCK_EVENTS
 * block events and MAX_PENDING_OTHER_EVENTS others: while either kind is full, its callback
 * waits on the scheduler thread, so the node's queue grows and
 * ActivateBestChain waits for the wallet. Blocks are bounded tightly because
 * each one holds its CBlock; the others only share data the node already holds,
 * so the wallet may lag behind a busy mempool while a block is validated. The wallet
 * thread delivers the events to the registered wallets in the order the node
 * sent them, and runs the wallets' periodic tasks between events.
 */
class WalletEventQueue final : public CValidationInterface, public WalletEvents
{
public:
    //! Block events queued before Add waits; the node's own queue throttles at the same depth.
    static constexpr uint32_t MAX_PENDING_BLOCK_EVENTS{CMainSignals::MAX_PENDING_CALLBACKS};
    //! Events without a block queued before Add waits: every transaction the chain can confirm in half a block interval.
    static constexpr uint32_t MAX_PENDING_OTHER_EVENTS{ConsensusConstants::MAX_BLOCK_SIZE / (2 * DEFAULT_MIN_STANDARD_TX_SIZE)};

    WalletEventQueue() = default;
    ~WalletEventQueue();

    //! Starts the wallet thread and subscribes to chain's validation events.
    void Start(interfaces::Chain& chain);
    //! Unsubscribes, delivers the events already queued and joins the wallet thread.
    void Stop();

    void Register(CWallet& wallet) override;
    //! Waits for the delivery or task in progress to finish, so the wallet is not used once it returns.
    void Unregister(CWallet& wallet) override;

    //! Delivers txs as if each had just entered the mempool.
    void ReplayMempoolTransactions(const std::vector<CTransactionRef>& txs);

    //! Rebroadcasts the registered wallets' unconfirmed transactions; scheduled on the wallet thread.
    void ResendWalletTransactions();

    //! Runs task on the wallet thread every interval, first one interval after the call.
    void ScheduleEvery(std::function<void()> task, std::chrono::milliseconds interval);
    //! Drops the periodic tasks, waiting for one in progress to finish; events are still delivered.
    void CancelTasks();
    //! Drops the periodic tasks without waiting; safe on any thread.
    void InterruptTasks();

    //! Returns at once on the wallet thread, which cannot wait for itself.
    void Sync() override;

protected:
    void UpdatedBlockTip(const CBlockIndex* pindexNew, const CBlockIndex* pindexFork, bool fInitialDownload) override;
    void TransactionAddedToMempool(const CTransactionRef& ptx) override;
    void BlockConnected(const std::shared_ptr<const CBlock>& block, const CBlockIndex* pindex, const std::vector<CTransactionRef>& txnConflicted) override;
    void BlockDisconnected(const std::shared_ptr<const CBlock>& block, const CBlockIndex* pindex) override;
    void TransactionRemovedFromMempool(const CTransactionRef& ptx) override;
    void ChainStateFlushed(const CBlockLocator& locator) override;

private:
    using Event = std::function<void(CWallet&)>;

    struct PeriodicTask {
        std::function<void()> task;
        std::chrono::milliseconds interval;
        std::chrono::steady_clock::time_point next;
    };

    struct QueuedEvent {
        Event event;
        //! Holds a block, so counts against MAX_PENDING_BLOCK_EVENTS.
        bool block;
    };

    //! Queues event for every wallet registered when it is delivered; waits while its kind is full.
    void Add(Event event, bool block);
    void ThreadMain();
    bool OnWalletThread() const EXCLUSIVE_LOCKS_REQUIRED(m_mutex) { return m_thread_id == std::this_thread::get_id(); }

    //! Guards every member below except m_thread.
    Mutex m_mutex;
    std::condition_variable m_cond;
    std::deque<QueuedEvent> m_events GUARDED_BY(m_mutex);
    //! Queued events that hold a block.
    uint32_t m_pending_blocks GUARDED_BY(m_mutex){0};
    std::vector<CWallet*> m_wallets GUARDED_BY(m_mutex);
    std::vector<PeriodicTask> m_tasks GUARDED_BY(m_mutex);
    //! Number of events ever queued, and of those fully delivered.
    uint64_t m_queued GUARDED_BY(m_mutex){0};
    uint64_t m_delivered GUARDED_BY(m_mutex){0};
    //! Number of periodic task runs finished.
    uint64_t m_tasks_done GUARDED_BY(m_mutex){0};
    bool m_delivering GUARDED_BY(m_mutex){false};
    bool m_task_running GUARDED_BY(m_mutex){false};
    //! The subscription Start() made to the node's validation events; null while stopped.
    std::unique_ptr<interfaces::Handler> m_handler GUARDED_BY(m_mutex);
    bool m_stop GUARDED_BY(m_mutex){false};
    bool m_running GUARDED_BY(m_mutex){false};
    //! Set by the wallet thread itself: m_thread is assigned only after the thread starts.
    std::thread::id m_thread_id GUARDED_BY(m_mutex);
    std::thread m_thread;
};

#endif // TAPYRUS_WALLET_WALLETEVENTQUEUE_H
