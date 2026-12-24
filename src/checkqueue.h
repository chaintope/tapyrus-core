// Copyright (c) 2012-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_CHECKQUEUE_H
#define BITCOIN_CHECKQUEUE_H

#include <script/script_error.h>
#include <sync.h>

#include <algorithm>
#include <optional>
#include <vector>

template <typename T, typename R>
class CCheckQueueControl;

/**
 * Queue for verifications that have to be performed.
  * The verifications are represented by a type T, which must provide an
  * operator(), returning an std::optional<R>.
  *
  * The overall result of the queue is std::nullopt if all invocations return
  * std::nullopt, or the first non-nullopt result otherwise. This lets callers
  * distinguish success (nullopt) from failure (a concrete error value) without
  * losing the error detail when running under parallel validation.
  *
  * One thread (the master) is assumed to push batches of verifications
  * onto the queue, where they are processed by N-1 worker threads. When
  * the master is done adding work, it temporarily joins the worker pool
  * as an N'th worker, until all jobs are done.
  */
template <typename T, typename R = std::remove_cvref_t<decltype(std::declval<T>()().value())>>
class CCheckQueue
{
private:
    //! Mutex to protect the inner state
    Mutex mutex;

    //! Worker threads block on this when out of work
    std::condition_variable condWorker;

    //! Master thread blocks on this when out of work
    std::condition_variable condMaster;

    //! The queue of elements to be processed.
    //! As the order of booleans doesn't matter, it is used as a LIFO (stack)
    std::vector<T> queue GUARDED_BY(mutex);

    //! The number of workers (including the master) that are idle.
    int nIdle GUARDED_BY(mutex);

    //! The total number of workers (including the master).
    int nTotal GUARDED_BY(mutex);

    //! The first error result returned by any worker, or nullopt if all succeeded so far.
    std::optional<R> m_result GUARDED_BY(mutex);

    /**
     * Number of verifications that haven't completed yet.
     * This includes elements that are no longer queued, but still in the
     * worker's own batches.
     */
    unsigned int nTodo GUARDED_BY(mutex);

    //! The maximum number of elements to be processed in one batch
    unsigned int nBatchSize;

    std::vector<std::thread> m_worker_threads;
    bool m_request_stop GUARDED_BY(mutex);

    /** Internal function that does bulk of the verification work. */
    std::optional<R> Loop(bool fMaster = false)
    {
        std::condition_variable& cond = fMaster ? condMaster : condWorker;
        std::vector<T> vChecks;
        vChecks.reserve(nBatchSize);
        unsigned int nNow = 0;
        std::optional<R> local_result;
        do {
            bool do_work;
            {
                WAIT_LOCK(mutex, lock);
                // first do the clean-up of the previous loop run (allowing us to do it in the same critsect)
                if (nNow) {
                    // Commit the first error seen by this worker into the shared result.
                    if (local_result.has_value() && !m_result.has_value()) {
                        std::swap(local_result, m_result);
                    }
                    nTodo -= nNow;
                    if (nTodo == 0 && !fMaster)
                        // We processed the last element; inform the master it can exit and return the result
                        condMaster.notify_one();
                } else {
                    // first iteration
                    nTotal++;
                }
                // logically, the do loop starts here
                while (queue.empty() && !m_request_stop) {
                    if (fMaster && nTodo == 0) {
                        nTotal--;
                        std::optional<R> to_return = std::move(m_result);
                        // reset the status for new work later
                        m_result = std::nullopt;
                        // return the current status
                        return to_return;
                    }
                    nIdle++;
                    // Use condition variable with predicate to avoid spurious wakeups and race conditions
                    if (fMaster) {
                        cond.wait(lock, [this]() EXCLUSIVE_LOCKS_REQUIRED(mutex) { return !queue.empty() || m_request_stop || nTodo == 0; });
                    } else {
                        cond.wait(lock, [this]() EXCLUSIVE_LOCKS_REQUIRED(mutex) { return !queue.empty() || m_request_stop; });
                    }
                    nIdle--;
                }
                if (m_request_stop) {
                    return std::nullopt;
                }
                // Decide how many work units to process now.
                // * Do not try to do everything at once, but aim for increasingly smaller batches so
                //   all workers finish approximately simultaneously.
                // * Try to account for idle jobs which will instantly start helping.
                // * Don't do batches smaller than 1 (duh), or larger than nBatchSize.
                nNow = std::min(nBatchSize, (unsigned int)queue.size() / (nTotal + nIdle + 1));
                if (nNow == 0 && !queue.empty()) {
                    nNow = 1;  // Take at least 1 item if queue is not empty
                }
                if (nNow > 0) {
                    auto start_it = queue.end() - nNow;
                    vChecks.assign(std::make_move_iterator(start_it), std::make_move_iterator(queue.end()));
                    queue.erase(start_it, queue.end());
                }
                // Skip execution if a failure has already been recorded.
                do_work = !m_result.has_value();
            }
            // execute work
            if (do_work) {
                for (T& check : vChecks) {
                    local_result = check();
                    if (local_result.has_value()) break;
                }
            }
            vChecks.clear();
        } while (true);
    }

    /** Worker thread function - calls Loop in worker mode. */
    void WorkerLoop()
    {
        Loop(false);
    }

public:
    //! Mutex to ensure only one concurrent CCheckQueueControl
    Mutex ControlMutex;

    //! Create a new check queue
    explicit CCheckQueue(unsigned int batch_size, int worker_threads_num) : nIdle(0), nTotal(0), m_result(std::nullopt), nTodo(0), nBatchSize(batch_size), m_request_stop(false)
    {
        {
            LOCK(mutex);
            nIdle = 0;
            nTotal = 0;
        }
        assert(m_worker_threads.empty());
        for (int n = 0; n < worker_threads_num; ++n) {
            m_worker_threads.emplace_back([this, n]() {
                RenameThread(strprintf("scriptch.%i", n));
                ThreadLifetimeLog lifetime_log(strprintf("scriptch.%i", n));
                WorkerLoop();
        });
        }
    }

    // Since this class manages its own resources, which is a thread
    // pool `m_worker_threads`, copy and move operations are not appropriate.
    CCheckQueue(const CCheckQueue&) = delete;
    CCheckQueue& operator=(const CCheckQueue&) = delete;
    CCheckQueue(CCheckQueue&&) = delete;
    CCheckQueue& operator=(CCheckQueue&&) = delete;

    //! Wait until execution finishes, and return the first error if any check failed.
    std::optional<R> Complete()
    {
        return Loop(true);
    }

    //! Add a batch of checks to the queue
    void Add(std::vector<T>&& vChecks)
    {
        if (vChecks.empty()) {
            return;
        }

        {
            LOCK(mutex);
            queue.insert(queue.end(), std::make_move_iterator(vChecks.begin()), std::make_move_iterator(vChecks.end()));
            nTodo += vChecks.size();
        }

        if (vChecks.size() == 1)
            condWorker.notify_one();
        else if (vChecks.size() > 1)
            condWorker.notify_all();
    }

    //! Stop all of the worker threads.
    ~CCheckQueue()
    {
        {
            LOCK(mutex);
            m_request_stop = true;
        }
        condWorker.notify_all();
        for (std::thread& t : m_worker_threads) {
            t.join();
        }
    }

};

/**
 * RAII-style controller object for a CCheckQueue that guarantees the passed
 * queue is finished before continuing.
 */
template <typename T, typename R = std::remove_cvref_t<decltype(std::declval<T>()().value())>>
class CCheckQueueControl
{
private:
    CCheckQueue<T, R> * const pqueue;
    //! Holds the queue's ControlMutex for this object's lifetime; holds nothing for a null queue
    DebugLock<Mutex> m_lock;
    bool fDone;

public:
    CCheckQueueControl() = delete;
    CCheckQueueControl(const CCheckQueueControl&) = delete;
    CCheckQueueControl& operator=(const CCheckQueueControl&) = delete;
    // passed queue is supposed to be unused, or nullptr
    explicit CCheckQueueControl(CCheckQueue<T, R> * const pqueueIn) : pqueue(pqueueIn), m_lock(pqueueIn != nullptr ? &pqueueIn->ControlMutex : nullptr, "pqueue->ControlMutex", __FILE__, __LINE__), fDone(false) {}

    //! Wait until execution finishes. Returns the first error if any check failed, or nullopt on success.
    std::optional<R> Complete()
    {
        if (pqueue == nullptr)
            return std::nullopt;
        auto ret = pqueue->Complete();
        fDone = true;
        return ret;
    }

    void Add(std::vector<T>&& vChecks)
    {
        if (pqueue != nullptr)
            pqueue->Add(std::move(vChecks));
    }

    ~CCheckQueueControl()
    {
        if (!fDone)
            Complete();
    }
};

#endif // BITCOIN_CHECKQUEUE_H
