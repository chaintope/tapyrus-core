// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NODEARGSMANAGER_H
#define TAPYRUS_NODEARGSMANAGER_H

#include <amount.h>
#include <blockfilemanager.h>
#include <cachesettings.h>
#include <logging.h>
#include <notificationhub.h>
#include <chainstatemanager.h>
#include <policy/feerate.h>
#include <policy/policysettings.h>
#include <txmempool.h>

#include <cstddef>
#include <cstdint>
#include <string>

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
};

#endif // TAPYRUS_NODEARGSMANAGER_H
