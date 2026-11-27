// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_CHAINSERVICESMANAGER_H
#define TAPYRUS_CHAINSERVICESMANAGER_H

#include <cachesettings.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <thread>

class ChainstateManager;
class IndexNotifications;
class TxIndex;

/**
 * The services that follow the chain: the transaction index and the block
 * import thread. NodeContext owns it after the ChainstateManager they read,
 * and releases it before.
 */
class ChainServicesManager
{
public:
    struct Options {
        //! -txindex.
        bool txindex{DEFAULT_TXINDEX};
        //! The transaction index's share of -dbcache, in bytes.
        uint64_t txindex_cache_size{0};
    };

    //! Opens the transaction index, wiped when the chain is reindexing.
    ChainServicesManager(const Options& options, ChainstateManager& chainman, IndexNotifications& notifications);
    ~ChainServicesManager();
    ChainServicesManager(const ChainServicesManager&) = delete;
    ChainServicesManager& operator=(const ChainServicesManager&) = delete;

    //! Null without -txindex.
    TxIndex* GetTxIndex() const { return m_txindex.get(); }

    //! Starts the transaction index syncing, and import (reindexing and -loadblock) on its own thread.
    void Start(std::function<void()> import);
    //! Asks the transaction index to stop syncing; the import stops on the shutdown request.
    void Interrupt();
    //! Stops the transaction index and waits for the import thread.
    void Stop();

private:
    std::unique_ptr<TxIndex> m_txindex;
    std::thread m_import_thread;
};

#endif // TAPYRUS_CHAINSERVICESMANAGER_H
