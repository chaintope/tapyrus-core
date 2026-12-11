// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <shutdownstatus.h>

// Request() must not take a lock from a signal handler.
static_assert(std::atomic<ShutdownStatus::State>::is_always_lock_free, "ShutdownStatus needs a lock-free state");

bool ShutdownStatus::IsShutdownRequested() const
{
    const State state{m_state.load()};
    return state == State::SHUTDOWN_REQUESTED || state == State::SHUTDOWN_IN_PROGRESS;
}

bool ShutdownStatus::SetRunning()
{
    State expected{State::STARTING};
    return m_state.compare_exchange_strong(expected, State::RUNNING);
}

bool ShutdownStatus::Request()
{
    State state{m_state.load()};
    while (state == State::STARTING || state == State::RUNNING) {
        // On failure state is reloaded, and the loop ends once another request got there first.
        if (m_state.compare_exchange_weak(state, State::SHUTDOWN_REQUESTED)) return true;
    }
    return false;
}
