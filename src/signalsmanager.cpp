// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <signalsmanager.h>

#include <util.h>

SignalsManager::~SignalsManager()
{
    Stop();
}

void SignalsManager::Start()
{
    m_scheduler_thread = std::thread(&TraceThread, "scheduler", std::bind(&CScheduler::serviceQueue, &m_scheduler));
    m_signals.RegisterBackgroundSignalScheduler(m_scheduler);
}

void SignalsManager::Stop()
{
    m_scheduler.stop();
    if (m_scheduler_thread.joinable()) m_scheduler_thread.join();
}
