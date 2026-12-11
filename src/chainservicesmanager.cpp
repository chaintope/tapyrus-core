// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainservicesmanager.h>

#include <chainstatemanager.h>
#include <index/txindex.h>

ChainServicesManager::ChainServicesManager(const OptionsBuilder& builder, ChainstateManager& chainman, ChainNotifications& chain_notifications, IndexNotifications& index_notifications)
    : m_importer(builder, chainman, chain_notifications)
{
    // Only the index's construction reads them.
    const Options options = builder.BuildChainServicesOptions();
    if (options.txindex) {
        m_txindex = std::make_unique<TxIndex>(chainman, index_notifications, options.txindex_cache_size, false, chainman.IsReindexing());
    }
}

ChainServicesManager::~ChainServicesManager()
{
    Interrupt();
    Wait();
}

void ChainServicesManager::Start()
{
    if (m_txindex) m_txindex->Start();
    m_import_thread = std::thread(&BlockImporter::Import, &m_importer);
}

void ChainServicesManager::Interrupt()
{
    if (m_txindex) m_txindex->Interrupt();
}

void ChainServicesManager::Wait()
{
    if (m_txindex) m_txindex->Stop();
    if (m_import_thread.joinable()) m_import_thread.join();
}
