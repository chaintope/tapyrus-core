// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainservicesmanager.h>

#include <chainstatemanager.h>
#include <index/txindex.h>

ChainServicesManager::ChainServicesManager(const OptionsBuilder& builder, ChainstateManager& chainman, ChainNotifications& notifications)
    : m_importer(builder, chainman, notifications)
{
    // Only the index's construction reads them.
    const Options options = builder.BuildChainServicesOptions();
    if (options.txindex) {
        m_txindex = std::make_unique<TxIndex>(chainman, notifications, options.txindex_cache_size, false, chainman.IsReindexing());
    }
}

ChainServicesManager::~ChainServicesManager()
{
    Interrupt();
    Wait();
}

void ChainServicesManager::Start()
{
    m_import_thread = std::thread(&ChainServicesManager::ImportAndStartIndex, this);
}

void ChainServicesManager::ImportAndStartIndex()
{
    const bool node_goes_on = m_importer.Import();
    // The index syncs against the imported chain; an interrupted import leaves that to the next start.
    if (node_goes_on && m_txindex) m_txindex->Start();
}

void ChainServicesManager::Interrupt()
{
    if (m_txindex) m_txindex->Interrupt();
}

void ChainServicesManager::Wait()
{
    // The import thread may still start the index, so it is joined first.
    if (m_import_thread.joinable()) m_import_thread.join();
    if (m_txindex) m_txindex->Stop();
}
