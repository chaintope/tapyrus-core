// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NODESHUTDOWNREQUESTMANAGER_H
#define TAPYRUS_NODESHUTDOWNREQUESTMANAGER_H

#include <shutdownlistener.h>
#include <shutdownstatus.h>
#include <sync.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>
#ifdef WIN32
#include <condition_variable>
#include <mutex>
#endif

/**
 * The node's shutdown requests, and the only thing that changes its
 * ShutdownStatus. The NotificationHub posts each request, with its cause, on
 * the reporting component's thread: that sets SHUTDOWN_REQUESTED, so the work
 * loops stop, and wakes the thread that runs init and the shutdown (the main
 * thread). The main thread processes the requests: it sets
 * SHUTDOWN_IN_PROGRESS and tells every listener, so the components are always
 * told on it, holding no locks. A cause that was posted before, such as a
 * second stop request, is not told again.
 *
 * On POSIX a pipe holds one byte while a shutdown is requested, so a request
 * only changes the status and writes, and a signal handler may make one.
 */
class NodeShutdownRequestManager
{
public:
    //! The constructing thread is the main thread until init records its own. Throws if the wake-up pipe cannot be set up.
    explicit NodeShutdownRequestManager(ShutdownStatus& status);
    ~NodeShutdownRequestManager();
    NodeShutdownRequestManager(const NodeShutdownRequestManager&) = delete;
    NodeShutdownRequestManager& operator=(const NodeShutdownRequestManager&) = delete;

    //! Records the calling thread as the one that runs init and the shutdown.
    void SetMainThread();
    //! Any thread; never blocks. Requests a shutdown and queues cause unless it was posted before; on the main thread also processes it at once.
    void Post(const ShutdownCause& cause);
    //! The main thread: once anything was posted, sets SHUTDOWN_IN_PROGRESS and tells every listener of each cause, in the order posted.
    void Process();
    //! Whether anything was ever posted; a signal handler only requests.
    bool WasPosted() const;

    void Subscribe(ShutdownListener& listener);
    void Unsubscribe(ShutdownListener& listener);
    //! Set once a fatal error asked for the shutdown, so the node exits with a failure.
    bool FatalErrorOccurred() const { return m_fatal_error; }

    //! Init has started the node; false if a shutdown was requested first.
    bool SetRunning() { return m_status.SetRunning(); }
    //! Sleeps until a shutdown is requested or deadline passes; true if one is requested. Leaves the request standing.
    bool WaitUntil(std::chrono::steady_clock::time_point deadline);
    //! Makes this the manager the process's signal handlers request a shutdown on, until it is destroyed.
    void ReceiveSignals();
    //! For signal handlers, which cannot be passed the manager: requests a shutdown on the one set by ReceiveSignals(), if any.
    static void RequestFromSignal();

private:
    //! Sets SHUTDOWN_REQUESTED and wakes the main thread; true for the call that made the change. Async-signal-safe on POSIX.
    bool Request();

    //! Cleared by the destructor, so a start-up that fails early leaves no dangling target.
    static std::atomic<NodeShutdownRequestManager*> s_signal_target;

    ShutdownStatus& m_status;
    mutable Mutex m_mutex;
    std::thread::id m_main_thread GUARDED_BY(m_mutex);
    std::vector<ShutdownCause> m_pending GUARDED_BY(m_mutex);
    //! Every cause posted so far, told or not.
    std::vector<ShutdownCause> m_posted_causes GUARDED_BY(m_mutex);
    bool m_posted GUARDED_BY(m_mutex){false};
    std::vector<ShutdownListener*> m_listeners GUARDED_BY(m_mutex);
    std::atomic<bool> m_fatal_error{false};
#ifdef WIN32
    std::mutex m_wake_mutex;
    std::condition_variable m_wake_cv;
#else
    int m_pipe_read{-1};
    int m_pipe_write{-1};
#endif
};

#endif // TAPYRUS_NODESHUTDOWNREQUESTMANAGER_H
