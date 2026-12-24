// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NODEARGSMANAGER_H
#define TAPYRUS_NODEARGSMANAGER_H

#include <amount.h>
#include <blockfilemanager.h>
#include <cachesettings.h>
#include <chainservicesmanager.h>
#include <chainstatemanager.h>
#include <connman.h>
#include <httpservermanager.h>
#include <logging.h>
#include <net.h>
#include <net_processing.h>
#include <netaddress.h>
#include <netbase.h>
#include <notificationhub.h>
#include <policy/feerate.h>
#include <policy/policysettings.h>
#include <rpc/server.h>
#include <sync.h>
#include <txmempool.h>
#include <utilargs.h>
#include <wallet/walletoptions.h>
#include <zmq/zmqnotificationinterface.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

/**
 * The node's arguments: registers every tapyrusd option with its help text
 * and default, and builds each component's options from them, so the
 * node's components never read arguments themselves. tapyrusd and
 * tapyrus-qt own one for the life of the process; tests make their own to
 * build options the same way.
 */
class NodeArgsManager : public ArgsManager,
                        public PolicySettings::OptionsBuilder,
                        public CacheSettings::OptionsBuilder,
                        public CZMQNotificationInterface::OptionsBuilder,
                        public HTTPServerManager::OptionsBuilder,
                        public ChainServicesManager::OptionsBuilder,
                        public CConnman::OptionsBuilder,
                        public PeerManager::OptionsBuilder,
                        public WalletOptionsBuilder,
                        public ChainstateManager::OptionsBuilder,
                        public BlockFileManager::OptionsBuilder,
                        public CTxMemPool::OptionsBuilder
{
public:
    /** The network's options: the network globals init sets once, and the network components' options. */
    struct NetOptions {
        bool listen{DEFAULT_LISTEN};
        bool discover{true};
        //! False with -blocksonly.
        bool relay_txes{!DEFAULT_BLOCKSONLY};
        //! -dns: names in -addnode, -seednode, -connect, -proxy and -onion may be looked up.
        bool name_lookup{DEFAULT_NAME_LOOKUP};
        //! -timeout, in milliseconds.
        int32_t connect_timeout{DEFAULT_CONNECT_TIMEOUT};
        //! -port, 1 to 65535.
        uint16_t listen_port{0};
        bool addrman_test{false};
        //! The user agent, with the -uacomment comments.
        std::string sub_version;
        //! -onlynet: the networks connections are made to; empty for all.
        std::set<Network> only_nets;
        //! -proxy, for IPv4, IPv6, onion addresses and name lookups.
        std::optional<proxyType> proxy;
        //! -onion: the proxy for onion addresses, overriding -proxy's.
        std::optional<proxyType> onion_proxy;
        //! -noonion: onion addresses are never connected to.
        bool onion_disabled{false};
        //! -externalip, resolved.
        std::vector<CService> external_ips;
    };

    /** What init reads for the RPC server; the HTTP server reads its own. */
    struct RPCOptions {
        //! -server: run the HTTP server, with RPC and REST.
        bool server{false};
        RPCServerOptions rpc;
    };

    /** What init itself does at start-up, beyond the components' options. */
    struct StartupOptions {
        //! -sysperms: keep the process's umask instead of 077.
        bool sysperms{false};
        //! -mocktime; 0 for the real clock.
        int64_t mock_time{0};
        //! -datadir when it is a relative path, to warn about; empty otherwise.
        std::string relative_data_dir;
        bool txindex{DEFAULT_TXINDEX};
        //! -blocknotify: run with %s replaced by each new tip's hash; empty for none.
        std::string block_notify;
    };

    /** -maxconnections, trimmed to the file descriptors the system allows. */
    struct ConnectionLimits {
        int32_t user_max_connections{0};
        int32_t max_connections{0};
        int32_t available_fds{0};
    };

#ifdef WIN32
    // Win32 LevelDB doesn't use filedescriptors, and the ones used for
    // accessing block files don't count towards the fd_set size limit
    // anyway.
    static constexpr int32_t MIN_CORE_FILEDESCRIPTORS{0};
#else
    static constexpr int32_t MIN_CORE_FILEDESCRIPTORS{150};
#endif

    static constexpr bool DEFAULT_PROXYRANDOMIZE = true;

    NodeArgsManager() = default;

    NodeArgsManager(const NodeArgsManager&) = delete;
    NodeArgsManager& operator=(const NodeArgsManager&) = delete;

    //! Registers the node's options; once per process. The wallet registers its own.
    void RegisterOptions();

    /**
     * Selects the chain and federation params for -dev and -networkid, with
     * the file paths, and the config file's section for the chain. Call it
     * once the config file is read; Params() and FederationParams() are
     * valid after it succeeds.
     * @return false, with error set, for an unsupported chain or network id.
     */
    bool SelectNetwork(std::string& error);

    /**
     * Logs the config file and command-line arguments (sensitive values as ****), soft-sets the
     * options other options imply (e.g. -bind implies -listen), and warns about network-only
     * options in the config file's default section. Call it once the network is selected.
     */
    void InterpretParameters();
    /**
     * Checks options that contradict each other or are no longer supported, and warns about those
     * that are ignored.
     * @return false, with error set, for an option the node cannot start with.
     */
    bool CheckParameters(std::string& error) const;
    /**
     * The paths given explicitly that are otherwise checked only once the node has started: -walletdir.
     * A bad -debuglogfile fails when the log opens, still before any thread starts.
     * @return false, with error set, for one the node cannot use.
     */
    bool CheckPaths(std::string& error) const;
    //! What the node logs and how.
    BCLog::Logger::Options BuildLoggingOptions() const;
    //! -alertnotify and -walletnotify.
    NotificationHub::Options BuildNotificationOptions() const;
    //! @throws OptionsError when too few file descriptors are available.
    ConnectionLimits BuildConnectionLimits() const;
    StartupOptions BuildStartupOptions() const;
    RPCOptions BuildRPCOptions() const;
    PolicySettings::Options BuildPolicyOptions() const override;
    CacheSettings::Options BuildCacheOptions() const override;
    //! -zmqpubhashblock, -zmqpubhashtx, -zmqpubrawblock and -zmqpubrawtx.
    CZMQNotificationInterface::Options BuildZMQOptions() const override;
    HTTPServerManager::Options BuildHTTPServerOptions() const override;
    //! -loadblock, -stopafterblockimport, -persistmempool, and the federation's bootstrap files.
    BlockImporter::Options BuildBlockImportOptions() const override;
    //! -txindex, with the index's share of -dbcache.
    ChainServicesManager::Options BuildChainServicesOptions() const override;
    //! Also the chain's default for -checkblockindex, and the coins cache that -dbcache leaves.
    ChainstateManager::Options BuildChainstateOptions() const override;
    //! -prune, the height pruning waits for, and the federation's directories.
    BlockFileManager::Options BuildBlockFileOptions() const override;
    //! -checkmempool, with the chain's default, -mempoolexpiry and -maxmempool.
    CTxMemPool::Options BuildMempoolOptions() const override;
    //! Also the services offered, the connection limit, and the onion service.
    CConnman::Options BuildConnmanOptions() const override;
    PeerManager::Options BuildPeerManagerOptions() const override;
    bool IsWalletDisabled() const override;
    WalletOptions BuildWalletOptions() const override;
    /**
     * Resolves and checks the node-wide network options; CConnman and PeerManager read their own.
     * @return false, with error set, for an option the node cannot start with.
     */
    bool BuildNetOptions(NetOptions& options, std::string& error) const;

private:
    // Each Parse* below throws OptionsError for an invalid option, unless it says otherwise.
    /** A -<name>=<n> option that must lie in [min, max]. */
    template <typename T>
    T ParseInRange(const std::string& name, int64_t default_value, int64_t min, int64_t max) const;
    /** The fee rate of a -<name>=<amt> option, or default_fee when it is not set. */
    CFeeRate ParseFeeRate(const std::string& name, CAmount default_fee) const;
    //! -minrelaytxfee, or the default raised to incremental_relay_fee.
    CFeeRate ParseMinRelayTxFee(const CFeeRate& incremental_relay_fee) const;
    //! -maxtxfee, which must be at least min_relay_tx_fee so transactions do not get stuck.
    CAmount ParseMaxTxFee(const CFeeRate& min_relay_tx_fee) const;
    uint32_t ParseMaxDatacarrierBytes() const;
    //! -acceptnonstdtxn, only in DEBUG builds and never in prod mode.
    bool ParseAcceptNonStdTxn() const;
    //! -mempoolreplacement, also enabled by a list that names "fee".
    bool ParseEnableReplacement() const;
    //! The proxy -<name> names, resolved; nullopt, with error set, if it does not resolve.
    std::optional<proxyType> ParseProxy(const std::string& name, const std::string& value, bool name_lookup, std::string& error) const;
    std::string ResolveErrMsg(const char* const optname, const std::string& strBind) const;
    //! NODE_NETWORK and NODE_NETWORK_LIMITED, with NODE_BLOOM for -peerbloomfilters and without NODE_NETWORK for -prune.
    ServiceFlags LocalServices() const;
    //! The proxies' addresses, which Tor may connect from: -proxy for IPv4, and -onion, or else -proxy, for onion addresses.
    std::vector<CNetAddr> ProxyAddresses(bool name_lookup) const;
    //! -par: script-check worker threads; -par=0 autodetects, and the result 0 means no worker threads.
    int32_t ParseScriptCheckThreads() const;
    //! -prune, in bytes; the maximum for manual pruning.
    uint64_t ParsePruneTarget() const;
    //! Sets fee to the -<name> amount when it is given; false when it is not an amount.
    bool ParseWalletFee(const std::string& name, std::optional<CAmount>& fee) const;
    //! Each shows message once, however often the options that raise it are built: init builds
    //! them in phase 2 to report invalid ones early, and the components build them again.
    void WarnOnce(const std::string& message) const;
    void LogOnce(const std::string& message) const;
    //! Whether message is new, recording it if so.
    bool FirstTime(const std::string& message) const;

    mutable Mutex m_shown_mutex;
    mutable std::set<std::string> m_shown GUARDED_BY(m_shown_mutex);
};

#endif // TAPYRUS_NODEARGSMANAGER_H
