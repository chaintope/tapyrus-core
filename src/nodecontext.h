// Copyright (c) 2019 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NODECONTEXT_H
#define TAPYRUS_NODECONTEXT_H

#include <tapyrus-config.h>

#include <notificationhub.h>
#include <nodeshutdownrequestmanager.h>
#include <shutdownstatus.h>

#include <memory>

class CBlockPolicyEstimator;
class CacheSettings;
class CConnman;
class ChainstateManager;
class CTxMemPool;
class MempoolFeeListener;
class PeerManager;
struct PolicySettings;
class ChainServicesManager;
class HTTPServerManager;
class TxIndex;
class SignalsManager;
class WalletManagerInterface;
#if ENABLE_ZMQ
class CZMQNotificationInterface;
#endif

/** The objects a running node owns, held in one place instead of globals.
 *  tapyrusd and tapyrus-qt create one and pass it to init, which fills it;
 *  RPC reaches it through the request context and the interfaces hold a
 *  reference. The pointer members are null until init creates them. */
struct NodeContext {
    //! Where the node is in its life; the work loops read it, and only node_shutdown changes it.
    ShutdownStatus shutdown_status;
    //! The scheduler and the validation signals; first, as the components below subscribe to the signals.
    std::unique_ptr<SignalsManager> signals;
    //! Changes shutdown_status: the hub posts the shutdown requests to it, and the main thread tells the components; set on the hub by the constructor.
    //! Declared before notifications, so it outlives the hub that refers to it.
    //! Init makes it the signal handlers' target, which is safe because the handler touches only the request
    //! status and the wake-up pipe, which this and shutdown_status own, and because no handler can run once it
    //! goes: on POSIX the first signal and Shutdown() both ignore SIGTERM and SIGINT, and the destructor clears the target.
    NodeShutdownRequestManager node_shutdown{shutdown_status};
    //! Before the objects below that read it, so they are destroyed before it.
    std::unique_ptr<const PolicySettings> policy;
    //! What the components publish to; keeps the warnings the GUI and RPC read.
    //! Declared before peerman, which holds a reference to it. The block files,
    //! the coins views and the indexes refer to it too, so Shutdown() releases
    //! them before this is destroyed.
    NotificationHub notifications;
    std::unique_ptr<const CacheSettings> cache;
    std::unique_ptr<CBlockPolicyEstimator> fee_estimator;
    //! Before peerman, which holds a reference to it. The chainstate refers to it
    //! too, so Shutdown() releases the chainstate before this is destroyed.
    std::unique_ptr<CTxMemPool> mempool;
    //! Feeds fee_estimator from mempool. After both, so it is destroyed first.
    std::unique_ptr<MempoolFeeListener> mempool_fee_listener;
    //! The chain state; its chainstate refers to the mempool and it reports to
    //! notifications, so it comes after both and is destroyed before them.
    std::unique_ptr<ChainstateManager> chainman;
    //! The transaction index and the block import, which read chainman; after it, so destroyed first.
    std::unique_ptr<ChainServicesManager> chain_services;
#if ENABLE_ZMQ
    //! Publishes the chain's events; reads blocks through chainman, so comes after it. Null when nothing is published.
    std::unique_ptr<CZMQNotificationInterface> zmq;
#endif
    //! Set once init has written the pid file, so Shutdown() removes only this process's own.
    bool pid_file_created{false};
    std::unique_ptr<CConnman> connman;
    std::unique_ptr<PeerManager> peerman;
    //! The loaded wallets; null without wallet support or with -disablewallet. Its chain
    //! interface reads the members above, so it comes after them.
    std::unique_ptr<WalletManagerInterface> wallet;
    //! The HTTP, RPC and REST servers; null without -server. Their requests read
    //! every member above, so it comes last and is destroyed first.
    std::unique_ptr<HTTPServerManager> http_server;

    //! Declared here and defined in the .cpp, so this header needs only
    //! forward declarations of the pointer members' types.
    //! Throws if node_shutdown cannot set up its wake-up pipe.
    NodeContext();
    ~NodeContext();

    //! Null without -txindex, or before init opens it.
    TxIndex* GetTxIndex() const;
};

#endif // TAPYRUS_NODECONTEXT_H
