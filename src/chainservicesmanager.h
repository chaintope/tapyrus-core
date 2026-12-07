// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_CHAINSERVICESMANAGER_H
#define TAPYRUS_CHAINSERVICESMANAGER_H

#include <blockimporter.h>
#include <cachesettings.h>
#include <shutdownlistener.h>

#include <cstdint>
#include <memory>
#include <thread>

class ChainNotifications;
class ChainstateManager;
class TxIndex;

/**
 * The services that follow the chain: the transaction index and the block
 * import, which runs on its own thread. NodeContext owns it after the
 * ChainstateManager they read, and releases it before.
 */
class ChainServicesManager : public ShutdownListener
{
public:
    struct Options {
        //! -txindex.
        bool txindex{DEFAULT_TXINDEX};
        //! The transaction index's share of -dbcache, in bytes.
        uint64_t txindex_cache_size{0};
    };

    /** Builds the options, and the importer's, from the arguments; implemented by NodeArgsManager, which keeps the argument names. */
    class OptionsBuilder : public BlockImporter::OptionsBuilder
    {
    public:
        virtual Options BuildChainServicesOptions() const = 0;

    protected:
        ~OptionsBuilder() = default;
    };

    //! Opens the transaction index the options ask for.
    ChainServicesManager(const OptionsBuilder& builder, ChainstateManager& chainman, ChainNotifications& notifications);
    ~ChainServicesManager();
    ChainServicesManager(const ChainServicesManager&) = delete;
    ChainServicesManager& operator=(const ChainServicesManager&) = delete;

    //! Null without -txindex.
    TxIndex* GetTxIndex() const { return m_txindex.get(); }

    //! Starts the block import on its own thread; the transaction index starts syncing once the import has finished.
    void Start();
    //! Asks the transaction index to stop syncing; the import stops once the node's status says a shutdown is requested.
    void Interrupt();
    //! The shutdown broadcast interrupts them.
    void OnShutdownRequested(const ShutdownCause& cause) override { Interrupt(); }
    //! Waits for the import thread, then for the transaction index, which saves its position.
    void Wait();
    //! Whether the import has loaded the saved mempool, or skipped it, so it may be saved.
    bool IsMempoolLoaded() const { return m_importer.IsMempoolLoaded(); }

private:
    //! The import thread: imports the blocks, then starts the index when the node goes on.
    void ImportAndStartIndex();

    //! Null without -txindex; the index is wiped when the chain is reindexing.
    static std::unique_ptr<TxIndex> MakeTxIndex(const Options& options, ChainstateManager& chainman, ChainNotifications& notifications);

    const std::unique_ptr<TxIndex> m_txindex;
    BlockImporter m_importer;
    std::thread m_import_thread;
};

#endif // TAPYRUS_CHAINSERVICESMANAGER_H
