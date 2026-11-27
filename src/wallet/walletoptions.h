// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_WALLET_WALLETOPTIONS_H
#define TAPYRUS_WALLET_WALLETOPTIONS_H

#include <amount.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

//! Default for -keypool
static const unsigned int DEFAULT_KEYPOOL_SIZE = 1000;
//! Default for -spendzeroconfchange
static const bool DEFAULT_SPEND_ZEROCONF_CHANGE = true;
//! Default for -walletrejectlongchains
static const bool DEFAULT_WALLET_REJECT_LONG_CHAINS = false;
//! Default for -avoidpartialspends
static const bool DEFAULT_AVOIDPARTIALSPENDS = false;
//! -txconfirmtarget default
static const unsigned int DEFAULT_TX_CONFIRM_TARGET = 6;
//! -walletrbf default
static const bool DEFAULT_WALLET_RBF = false;
static const bool DEFAULT_WALLETBROADCAST = true;
static const bool DEFAULT_DISABLE_WALLET = false;
static const unsigned int DEFAULT_WALLET_DBLOGSIZE = 100;
static const bool DEFAULT_WALLET_PRIVDB = true;
static const bool DEFAULT_FLUSHWALLET = true;

/** The wallet options, which the WalletManager builds once at start-up. */
struct WalletOptions {
    //! -wallet: the wallets loaded at start-up.
    std::vector<std::string> wallet_files;
    //! -walletdir, unchecked; FileSystemPaths gives the directory in use.
    std::optional<std::string> wallet_dir;
    //! -salvagewallet: recover the private keys of a corrupt wallet.
    bool salvage_wallet{false};
    //! -zapwallettxes: delete the wallet's transactions before loading it.
    bool zap_wallet_txes{false};
    //! -zapwallettxes=1 rather than 2: keep their metadata.
    bool zap_keep_metadata{true};
    //! -upgradewallet; unset upgrades only a new wallet.
    std::optional<bool> upgrade_wallet;
    //! The version -upgradewallet=<n> allows; 0 the latest.
    int32_t upgrade_wallet_version{0};
    //! -usehd, when given.
    std::optional<bool> use_hd;
    //! -mintxfee, -fallbackfee, -discardfee and -paytxfee, in tapyrus per kB, when given.
    std::optional<CAmount> min_tx_fee;
    std::optional<CAmount> fallback_fee;
    std::optional<CAmount> discard_fee;
    std::optional<CAmount> pay_tx_fee;
    int32_t confirm_target{DEFAULT_TX_CONFIRM_TARGET};
    bool spend_zero_conf_change{DEFAULT_SPEND_ZEROCONF_CHANGE};
    bool signal_rbf{DEFAULT_WALLET_RBF};
    //! -rescan, when given; unset rescans only a wallet with a bad transaction record.
    std::optional<bool> rescan;
    bool broadcast{DEFAULT_WALLETBROADCAST};
    int64_t keypool_size{DEFAULT_KEYPOOL_SIZE};
    bool reject_long_chains{DEFAULT_WALLET_REJECT_LONG_CHAINS};
    bool avoid_partial_spends{DEFAULT_AVOIDPARTIALSPENDS};
    //! -flushwallet: a timer flushes and compacts the wallets.
    bool flush_wallet{DEFAULT_FLUSHWALLET};
    //! -privdb: open the database environment with DB_PRIVATE.
    bool priv_db{DEFAULT_WALLET_PRIVDB};
    //! -dblogsize, in MB.
    int64_t db_log_size{DEFAULT_WALLET_DBLOGSIZE};
};

/** Builds the wallet options from the arguments; implemented by NodeArgsManager, which keeps the argument names. */
class WalletOptionsBuilder
{
public:
    //! -disablewallet: no wallet is loaded and the wallet RPCs are not registered.
    virtual bool IsWalletDisabled() const = 0;
    //! @throws OptionsError for an invalid fee amount.
    virtual WalletOptions BuildWalletOptions() const = 0;

protected:
    ~WalletOptionsBuilder() = default;
};

#endif // TAPYRUS_WALLET_WALLETOPTIONS_H
