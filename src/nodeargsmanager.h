// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NODEARGSMANAGER_H
#define TAPYRUS_NODEARGSMANAGER_H

#include <amount.h>
#include <blockfilemanager.h>
#include <cachesettings.h>
#include <chainstatemanager.h>
#include <connman.h>
#include <httprpc.h>
#include <httpserver.h>
#include <logging.h>
#include <net_processing.h>
#include <netaddress.h>
#include <netbase.h>
#include <notificationhub.h>
#include <policy/feerate.h>
#include <policy/policysettings.h>
#include <rpc/server.h>
#include <torcontrol.h>
#include <txmempool.h>
#include <wallet/walletoptions.h>
#include <zmq/zmqnotificationinterface.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

class ArgsManager;
class WalletInitInterface;

/**
 * The node's arguments: registers every tapyrusd option with its help text
 * and default, and builds each component's options from them, so the
 * node's components never read arguments themselves. tapyrusd and
 * tapyrus-qt own one for the life of the process; tests make their own to
 * build options the same way.
 */
class NodeArgsManager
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
        //! -peerbloomfilters: offer NODE_BLOOM.
        bool peer_bloom_filters{DEFAULT_PEERBLOOMFILTERS};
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
        bool upnp{DEFAULT_UPNP};
        //! Set when -listenonion makes the node create an onion service.
        std::optional<TorControlOptions> tor_control;
        //! All but the services, the connection limits, the message processor and the UI, which init sets.
        CConnman::Options connman;
        PeerManager::Options peerman;
    };

    /** The RPC and REST servers' options. */
    struct RPCOptions {
        //! -server: run the RPC server.
        bool server{false};
        //! -rest: also serve the REST interface.
        bool rest{DEFAULT_REST_ENABLE};
        HTTPServerOptions http;
        HTTPRPCOptions http_rpc;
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
        bool reindex{false};
        bool txindex{DEFAULT_TXINDEX};
        //! -loadblock: block files imported at start-up.
        std::vector<fs::path> load_blocks;
        bool stop_after_block_import{DEFAULT_STOPAFTERBLOCKIMPORT};
        //! -blocknotify: run with %s replaced by each new tip's hash; empty for none.
        std::string block_notify;
    };

    /** What the file descriptor limit is raised for: -maxconnections and the -bind and -whitebind count. */
    struct ConnectionLimits {
        int32_t max_connections;
        uint64_t binds;
    };

    static constexpr bool DEFAULT_PROXYRANDOMIZE = true;
    static constexpr bool DEFAULT_REST_ENABLE = false;
    static constexpr bool DEFAULT_STOPAFTERBLOCKIMPORT = false;

    explicit NodeArgsManager(ArgsManager& args);

    NodeArgsManager(const NodeArgsManager&) = delete;
    NodeArgsManager& operator=(const NodeArgsManager&) = delete;

    //! Registers the node's options, and the wallet's through wallet_init, on the arguments; once per process.
    void RegisterOptions(const WalletInitInterface& wallet_init);

    /**
     * Selects the chain and federation params for -dev and -networkid, with
     * the file paths, and the config file's section for the chain. Call it
     * once the config file is read; Params() and FederationParams() are
     * valid after it succeeds.
     * @return false, with error set, for an unsupported chain or network id.
     */
    bool SelectNetwork(std::string& error);

    /**
     * Soft-sets the options other options imply (e.g. -bind implies -listen), and warns about
     * network-only options in the config file's default section. Call it once the network is selected.
     */
    void InterpretParameters();
    /**
     * Checks options that contradict each other or are no longer supported, and warns about those
     * that are ignored.
     * @return false, with error set, for an option the node cannot start with.
     */
    bool CheckParameters(std::string& error) const;
    //! What the node logs and how.
    BCLog::Logger::Options BuildLoggingOptions() const;
    //! -alertnotify and -walletnotify.
    NotificationHub::Options BuildNotificationOptions() const;
    ConnectionLimits BuildConnectionLimits() const;
    StartupOptions BuildStartupOptions() const;
    /**
     * Reads and checks the wallet options; only -disablewallet without a wallet.
     * @return false, with error set, for an invalid fee.
     */
    bool BuildWalletOptions(WalletOptions& options, std::string& error) const;
    //! -zmqpubhashblock, -zmqpubhashtx, -zmqpubrawblock and -zmqpubrawtx.
    CZMQNotificationInterface::Options BuildZMQOptions() const;
    /**
     * Reads the RPC options, and with -server checks them.
     * @return false, with error set, for an invalid -rpcallowip or -rpcport, or the unsupported -rpcssl.
     */
    bool BuildRPCOptions(RPCOptions& options, std::string& error) const;
    /**
     * Resolves and checks the network options; warns about the questionable ones.
     * @return false, with error set, for an option the node cannot start with.
     */
    bool BuildNetOptions(NetOptions& options, std::string& error) const;

    /**
     * The relay, mempool and block-creation policy for the selected chain.
     * @return false, with error set, if a policy option is invalid.
     */
    bool BuildPolicyOptions(PolicySettings::Options& options, std::string& error) const;
    //! -dbcache, -txindex and -maxsigcachesize, which the cache sizes are split from.
    CacheSettings::Options BuildCacheOptions() const;
    /**
     * default_consistency_checks is the chain's default for -checkblockindex;
     * coin_cache_usage is what -dbcache leaves for the in-memory coins cache.
     */
    ChainstateManager::Options BuildChainstateOptions(bool default_consistency_checks, uint64_t coin_cache_usage) const;
    /**
     * -prune, and the blocks and data directories of the selected network.
     * @return false, with error set, if -prune is invalid.
     */
    bool BuildBlockFileOptions(uint32_t prune_after_height, BlockFileManager::Options& options, std::string& error) const;
    /**
     * -checkmempool, -mempoolexpiry and -maxmempool; default_consistency_checks is the chain's default for -checkmempool.
     * @return false, with error set, if -maxmempool is too small.
     */
    bool BuildMempoolOptions(bool default_consistency_checks, CTxMemPool::Options& options, std::string& error) const;

private:
    ArgsManager& m_args;

    // Each Parse* below returns false, with error set, for an invalid option.
    /** The fee rate of a -<name>=<amt> option, or its default when it is not set. */
    bool ParseFeeRate(const std::string& name, CAmount defaultFee, CFeeRate& fee_rate, std::string& error) const;
    bool ParseMinRelayTxFee(const CFeeRate& incrementalRelayFee, CFeeRate& min_relay_tx_fee, std::string& error) const;
    bool ParseMaxTxFee(const CFeeRate& minRelayTxFee, CAmount& max_tx_fee, std::string& error) const;
    bool ParseMaxDatacarrierBytes(uint32_t& max_datacarrier_bytes, std::string& error) const;
    bool ParseAcceptNonStdTxn(bool& accept_non_std_txn, std::string& error) const;
    bool ParseEnableReplacement() const;
    /** A -<name>=<n> option that must lie in [min, max], stored in value. */
    template <typename T>
    bool ParseInRange(const std::string& name, int64_t defaultValue, int64_t min, int64_t max, T& value, std::string& error) const;
    //! -par: script-check worker threads, 0 for autodetect.
    int32_t ParseScriptCheckThreads() const;
    //! -prune, in bytes; the maximum for manual pruning.
    bool ParsePruneTarget(uint64_t& prune_target, std::string& error) const;
    //! The proxy -<name> names, resolved; nullopt, with error set, if it does not resolve.
    std::optional<proxyType> ParseProxy(const std::string& name, const std::string& value, bool name_lookup, std::string& error) const;
    std::string ResolveErrMsg(const char* const optname, const std::string& strBind) const;
    //! Sets fee to the -<name> fee in tapyrus per kB when it is given; false, with error set, when it is not an amount.
    bool ParseWalletFee(const std::string& name, std::optional<CAmount>& fee, std::string& error) const;
};

#endif // TAPYRUS_NODEARGSMANAGER_H
