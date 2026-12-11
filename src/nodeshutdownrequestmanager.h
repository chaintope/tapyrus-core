// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NODESHUTDOWNREQUESTMANAGER_H
#define TAPYRUS_NODESHUTDOWNREQUESTMANAGER_H

#include <notifications.h>
#include <shutdownstatus.h>

#include <atomic>
#include <chrono>
#include <string>
#ifdef WIN32
#include <condition_variable>
#include <mutex>
#endif

/**
 * Manages the node's ShutdownStatus: the only thing that changes it. It
 * subscribes to the NotificationHub and requests a shutdown on a fatal error,
 * at the stop height and when asked to; the main thread sleeps in WaitUntil()
 * once the node has started, so a request wakes it at once.
 *
 * On POSIX a pipe holds one byte while a shutdown is requested, so Request()
 * only changes the status and writes, and a signal handler may call it.
 */
class NodeShutdownRequestManager : public Notifications
{
public:
    //! Throws if the wake-up pipe cannot be set up.
    explicit NodeShutdownRequestManager(ShutdownStatus& status);
    ~NodeShutdownRequestManager();
    NodeShutdownRequestManager(const NodeShutdownRequestManager&) = delete;
    NodeShutdownRequestManager& operator=(const NodeShutdownRequestManager&) = delete;

    void ReportFatalError(FatalErrorReason reason, const std::string& detail) override;
    void ReportShutdownRequested() override;
    void ReportStopHeightReached(int height) override;

    //! Asks the node to shut down; true for the call that made the request. Async-signal-safe on POSIX.
    bool Request();
    //! Init has started the node; false if a shutdown was requested first.
    bool SetRunning() { return m_status.SetRunning(); }
    //! The main thread stops the node, whether or not a shutdown was requested.
    void SetInProgress() { m_status.SetInProgress(); }
    //! Sleeps until a shutdown is requested or deadline passes; true if one is requested. Leaves the request standing.
    bool WaitUntil(std::chrono::steady_clock::time_point deadline);
    //! Makes this the manager the process's signal handlers request a shutdown on, until it is destroyed.
    void ReceiveSignals();
    //! For signal handlers, which cannot be passed the manager: requests a shutdown on the one set by ReceiveSignals(), if any.
    static void RequestFromSignal();

private:
    //! Cleared by the destructor, so a start-up that fails early leaves no dangling target.
    static std::atomic<NodeShutdownRequestManager*> s_signal_target;

    ShutdownStatus& m_status;
#ifdef WIN32
    std::mutex m_mutex;
    std::condition_variable m_cv;
#else
    int m_pipe_read{-1};
    int m_pipe_write{-1};
#endif
};

#endif // TAPYRUS_NODESHUTDOWNREQUESTMANAGER_H
