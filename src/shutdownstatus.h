// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_SHUTDOWNSTATUS_H
#define TAPYRUS_SHUTDOWNSTATUS_H

#include <atomic>
#include <cstdint>

/**
 * Where the node is in its life. NodeContext owns it and
 * NodeShutdownRequestManager alone changes it; the node's work loops read it
 * and run until a shutdown is requested.
 */
class ShutdownStatus
{
public:
    enum class State : uint8_t {
        STARTING,
        RUNNING,
        SHUTDOWN_REQUESTED,
        SHUTDOWN_IN_PROGRESS,
    };

    ShutdownStatus() = default;
    ShutdownStatus(const ShutdownStatus&) = delete;
    ShutdownStatus& operator=(const ShutdownStatus&) = delete;

    State Get() const { return m_state.load(); }
    //! Work loops run while this is false.
    bool IsShutdownRequested() const;

private:
    friend class NodeShutdownRequestManager;

    //! STARTING to RUNNING; false if a shutdown was requested first.
    bool SetRunning();
    //! STARTING or RUNNING to SHUTDOWN_REQUESTED; true for the call that made the change. Async-signal-safe.
    bool Request();
    //! Any state to SHUTDOWN_IN_PROGRESS, which is final.
    void SetInProgress() { m_state.store(State::SHUTDOWN_IN_PROGRESS); }

    std::atomic<State> m_state{State::STARTING};
};

#endif // TAPYRUS_SHUTDOWNSTATUS_H
