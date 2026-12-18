// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_SIGNALSMANAGER_H
#define TAPYRUS_SIGNALSMANAGER_H

#include <scheduler.h>
#include <validationinterface.h>

#include <thread>

/**
 * The scheduler and its thread, and the validation signals delivered on it;
 * the scheduler carries only those signals, as the components run their own
 * timers. NodeContext owns it first, before every component that reads the
 * signals, and releases it last.
 */
class SignalsManager
{
public:
    SignalsManager() = default;
    ~SignalsManager();
    SignalsManager(const SignalsManager&) = delete;
    SignalsManager& operator=(const SignalsManager&) = delete;

    CMainSignals& ValidationSignals() { return m_signals; }

    //! Starts the scheduler thread and delivers the validation signals on it.
    void Start();
    //! Stops the scheduler and joins its thread; the signals are left for the final flush.
    void Stop();

private:
    CScheduler m_scheduler;
    CMainSignals m_signals;
    std::thread m_scheduler_thread;
};

#endif // TAPYRUS_SIGNALSMANAGER_H
