// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainservicesmanager.h>

#include <chainstatemanager.h>
#include <index/txindex.h>

ChainServicesManager::ChainServicesManager(const Options& options, ChainstateManager& chainman, IndexNotifications& notifications)
{
    if (options.txindex) {
        m_txindex = std::make_unique<TxIndex>(chainman, notifications, options.txindex_cache_size, false, chainman.IsReindexing());
    }
}

ChainServicesManager::~ChainServicesManager()
{
    Stop();
}

void ChainServicesManager::Start(std::function<void()> import)
{
    if (m_txindex) m_txindex->Start();
    m_import_thread = std::thread(std::move(import));
}

void ChainServicesManager::Interrupt()
{
    if (m_txindex) m_txindex->Interrupt();
}

void ChainServicesManager::Stop()
{
    if (m_txindex) m_txindex->Stop();
    if (m_import_thread.joinable()) m_import_thread.join();
}
