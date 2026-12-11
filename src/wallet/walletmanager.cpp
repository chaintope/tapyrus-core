// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <interfaces/chain.h>
#include <net.h>
#include <nodecontext.h>
#include <outputtype.h>
#include <policy/policysettings.h>
#include <util.h>
#include <utilargs.h>
#include <utilmoneystr.h>
#include <validation.h>
#include <wallet/walletdb.h>
#include <wallet/walletmanager.h>
#include <wallet/walletnotifications.h>
#include <wallet/wallet.h>
#include <federationparams.h>

#include <algorithm>
#include <cassert>

std::unique_ptr<WalletManagerInterface> WalletManagerInterface::Make(std::unique_ptr<interfaces::Chain> chain, const WalletOptionsBuilder& builder)
{
    if (builder.IsWalletDisabled()) return nullptr;
    return std::make_unique<WalletManager>(std::move(chain), builder);
}

void WalletManagerInterface::RegisterOptions(ArgsManager& args)
{
    args.AddArg("-avoidpartialspends", strprintf(_("Group outputs by address, selecting all or none, instead of selecting on a per-output basis. Privacy is improved as an address is only used once (unless someone sends to it after spending from it), but may result in slightly higher fees as suboptimal coin selection may result due to the added limitation (default: %u)"), DEFAULT_AVOIDPARTIALSPENDS), false, OptionsCategory::WALLET);
    args.AddArg("-disablewallet", "Do not load the wallet and disable wallet RPC calls", false, OptionsCategory::WALLET);
    args.AddArg("-discardfee=<amt>", strprintf("The fee rate (in %s/kB) that indicates your tolerance for discarding change by adding it to the fee (default: %s). "
                                                                "Note: An output is discarded if it is dust at this rate, but we will always discard up to the dust relay fee and a discard fee above that is limited by the fee estimate for the longest target",
                                                              CURRENCY_UNIT, FormatMoney(DEFAULT_DISCARD_FEE)), false, OptionsCategory::WALLET);
    args.AddArg("-fallbackfee=<amt>", strprintf("A fee rate (in %s/kB) that will be used when fee estimation has insufficient data (default: %s)",
                                                               CURRENCY_UNIT, FormatMoney(DEFAULT_FALLBACK_FEE)), false, OptionsCategory::WALLET);
    args.AddArg("-keypool=<n>", strprintf("Set key pool size to <n> (default: %u)", DEFAULT_KEYPOOL_SIZE), false, OptionsCategory::WALLET);
    args.AddArg("-mintxfee=<amt>", strprintf("Fees (in %s/kB) smaller than this are considered zero fee for transaction creation (default: %s)",
                                                            CURRENCY_UNIT, FormatMoney(DEFAULT_TRANSACTION_MINFEE)), false, OptionsCategory::WALLET);
    args.AddArg("-paytxfee=<amt>", strprintf("Fee (in %s/kB) to add to transactions you send (default: %s)",
                                                            CURRENCY_UNIT, FormatMoney(CFeeRate{DEFAULT_PAY_TX_FEE}.GetFeePerK())), false, OptionsCategory::WALLET);
    args.AddArg("-rescan", "Rescan the block chain for missing wallet transactions on startup", false, OptionsCategory::WALLET);
    args.AddArg("-salvagewallet", "Attempt to recover private keys from a corrupt wallet on startup", false, OptionsCategory::WALLET);
    args.AddArg("-spendzeroconfchange", strprintf("Spend unconfirmed change when sending transactions (default: %u)", DEFAULT_SPEND_ZEROCONF_CHANGE), false, OptionsCategory::WALLET);
    args.AddArg("-txconfirmtarget=<n>", strprintf("If paytxfee is not set, include enough fee so transactions begin confirmation on average within n blocks (default: %u)", DEFAULT_TX_CONFIRM_TARGET), false, OptionsCategory::WALLET);
    args.AddArg("-upgradewallet", "Upgrade wallet to latest format on startup", false, OptionsCategory::WALLET);
    args.AddArg("-wallet=<path>", "Specify wallet database path. Can be specified multiple times to load multiple wallets. Path is interpreted relative to <walletdir> if it is not absolute, and will be created if it does not exist (as a directory containing a wallet.dat file and log files). For backwards compatibility this will also accept names of existing data files in <walletdir>.)", false, OptionsCategory::WALLET);
    args.AddArg("-walletbroadcast",  strprintf("Make the wallet broadcast transactions (default: %u)", DEFAULT_WALLETBROADCAST), false, OptionsCategory::WALLET);
    args.AddArg("-walletdir=<dir>", "Specify directory to hold wallets (default: <datadir>/wallets if it exists, otherwise <datadir>)", false, OptionsCategory::WALLET);
    args.AddArg("-walletnotify=<cmd>", "Execute command when a wallet transaction changes (%s in cmd is replaced by TxID)", false, OptionsCategory::WALLET);
    args.AddArg("-walletrbf", strprintf("Send transactions with full-RBF opt-in enabled (RPC only, default: %u)", DEFAULT_WALLET_RBF), false, OptionsCategory::WALLET);
    args.AddArg("-zapwallettxes=<mode>", "Delete all wallet transactions and only recover those parts of the blockchain through -rescan on startup"
                               " (1 = keep tx meta data e.g. account owner and payment request information, 2 = drop tx meta data)", false, OptionsCategory::WALLET);

    args.AddArg("-dblogsize=<n>", strprintf("Flush wallet database activity from memory to disk log every <n> megabytes (default: %u)", DEFAULT_WALLET_DBLOGSIZE), true, OptionsCategory::WALLET_DEBUG_TEST);
    args.AddArg("-flushwallet", strprintf("Run a thread to flush wallet periodically (default: %u)", DEFAULT_FLUSHWALLET), true, OptionsCategory::WALLET_DEBUG_TEST);
    args.AddArg("-privdb", strprintf("Sets the DB_PRIVATE flag in the wallet db environment (default: %u)", DEFAULT_WALLET_PRIVDB), true, OptionsCategory::WALLET_DEBUG_TEST);
    args.AddArg("-walletrejectlongchains", strprintf("Wallet will not create transactions that violate mempool chain limits (default: %u)", DEFAULT_WALLET_REJECT_LONG_CHAINS), true, OptionsCategory::WALLET_DEBUG_TEST);
}

WalletManager::WalletManager(std::unique_ptr<interfaces::Chain> chain, const WalletOptionsBuilder& builder) : m_chain(std::move(chain)), m_options(builder.BuildWalletOptions())
{
    assert(m_chain);
    BerkeleyEnvironment::SetOptions(m_options);
}

WalletManager::~WalletManager()
{
    Stop();
    Close();
}

WalletManager* WalletManager::FromContext(const NodeContext& node)
{
    // The only implementation in a wallet build.
    assert(!node.wallet || dynamic_cast<WalletManager*>(node.wallet.get()) != nullptr);
    return static_cast<WalletManager*>(node.wallet.get());
}

bool WalletManager::StartWallets()
{
    // A node setting, so warned about once here rather than for each wallet.
    if (g_policy_settings->minRelayTxFee.GetFeePerK() > HIGH_TX_FEE_PER_KB) {
        m_chain->notifications().ReportFeeSettingHigh(WalletFeeSetting::MIN_RELAY_TX_FEE);
    }
    if (!Open()) return false;
    Start();
    return true;
}

// Reads and validates the -wallet arguments and verifies the wallet databases. It salvages the wallet if
// requested, as long as only one wallet is being loaded (NodeArgsManager::CheckParameters forbids
// -salvagewallet, -zapwallettxes or -upgradewallet with multiwallet).
bool WalletManager::VerifyWallets()
{
    // NodeArgsManager::CheckPaths() checked -walletdir before the node started.
    LogPrintf("Using wallet directory %s\n", FederationParams().Paths().WalletDir().string());

    uiInterface.InitMessage(_("Verifying wallet(s)..."));

    // NodeArgsManager::CheckParameters refuses -salvagewallet with more than
    // one wallet file, so the wallet_files size check here should have no effect.
    const bool salvage_wallet = m_options.salvage_wallet && m_options.wallet_files.size() <= 1;

    // Keep track of each wallet absolute path to detect duplicates.
    std::set<fs::path> wallet_paths;

    for (const auto& wallet_file : m_options.wallet_files) {
        if (!wallet_paths.insert(WalletPath(wallet_file)).second) {
            return InitError(strprintf(_("Error loading wallet %s. Duplicate -wallet filename specified."), wallet_file));
        }

        std::string error_string;
        std::optional<SalvagedWalletFile> salvaged;
        // Nothing else loads wallets before Open(), so the reservation is dropped at once.
        const bool verify_success = VerifyWalletFile(wallet_file, salvage_wallet, error_string, salvaged) != nullptr;
        if (!error_string.empty()) InitError(error_string);
        if (salvaged) m_chain->notifications().ReportWalletFileSalvaged(salvaged->wallet_file, salvaged->backup_file, salvaged->wallet_dir);
        if (!verify_success) return false;
    }

    return true;
}

bool WalletManager::Open()
{
    m_events.Start(*m_chain);

    for (const std::string& walletFile : m_options.wallet_files) {
        if (!OpenWallet(walletFile)) {
            return false;
        }
    }

    return true;
}

void WalletManager::Start()
{
    for (const std::shared_ptr<CWallet>& pwallet : GetWallets()) {
        pwallet->postInitProcess();
    }

    // The node loaded its mempool before the wallets listened.
    m_events.ReplayMempoolTransactions(m_chain->mempoolTransactions());

    // Periodic wallet flushes and tx rebroadcasts run on the wallet thread
    if (m_options.flush_wallet) m_events.ScheduleEvery([this] { MaybeCompactWalletDB(GetWallets()); }, std::chrono::milliseconds{500});
    m_events.ScheduleEvery([this] { m_events.ResendWalletTransactions(); }, std::chrono::milliseconds{1000});
}

void WalletManager::Flush()
{
    // Shutdown has begun: the resend uses the network and the block files, which go away next.
    m_events.CancelTasks();
    for (const std::shared_ptr<CWallet>& pwallet : GetWallets()) {
        pwallet->Flush(false);
    }
}

void WalletManager::Stop()
{
    // Deliver the events still queued before the wallets flush.
    m_events.Stop();
    for (const std::shared_ptr<CWallet>& pwallet : GetWallets()) {
        pwallet->Flush(true);
    }
}

void WalletManager::Close()
{
    for (const std::shared_ptr<CWallet>& pwallet : GetWallets()) {
        RemoveWallet(pwallet);
    }
}

bool WalletManager::HasWallets() const
{
    LOCK(m_wallets_mutex);
    return !m_wallets.empty();
}

std::vector<std::shared_ptr<CWallet>> WalletManager::GetWallets() const
{
    LOCK(m_wallets_mutex);
    return m_wallets;
}

std::shared_ptr<CWallet> WalletManager::GetWallet(const std::string& name) const
{
    LOCK(m_wallets_mutex);
    for (const std::shared_ptr<CWallet>& wallet : m_wallets) {
        if (wallet->GetName() == name) return wallet;
    }
    return nullptr;
}

bool WalletManager::AddWallet(const std::shared_ptr<CWallet>& wallet)
{
    LOCK(m_wallets_mutex);
    assert(wallet);
    const std::vector<std::shared_ptr<CWallet>>::const_iterator i = std::find(m_wallets.begin(), m_wallets.end(), wallet);
    if (i != m_wallets.end()) return false;
    m_wallets.push_back(wallet);
    return true;
}

bool WalletManager::RemoveWallet(const std::shared_ptr<CWallet>& wallet)
{
    LOCK(m_wallets_mutex);
    assert(wallet);
    const std::vector<std::shared_ptr<CWallet>>::iterator i = std::find(m_wallets.begin(), m_wallets.end(), wallet);
    if (i == m_wallets.end()) return false;
    m_wallets.erase(i);
    return true;
}

fs::path WalletManager::WalletPath(const std::string& wallet_file) const
{
    return fs::path(wallet_file).is_absolute() ? fs::path(wallet_file) : FederationParams().Paths().WalletDir() / fs::path(wallet_file);
}

WalletManager::LoadReservation::LoadReservation(WalletManager& manager, fs::path wallet_path)
    : m_manager(manager), m_wallet_path(std::move(wallet_path))
{
    AssertLockHeld(m_manager.m_wallets_mutex);
    m_manager.m_loading.insert(m_wallet_path);
}

WalletManager::LoadReservation::~LoadReservation()
{
    LOCK(m_manager.m_wallets_mutex);
    m_manager.m_loading.erase(m_wallet_path);
}

std::unique_ptr<WalletManager::LoadReservation> WalletManager::VerifyWalletFile(const std::string& wallet_file, bool salvage_wallet, std::string& error_string, std::optional<SalvagedWalletFile>& salvaged)
{
    const fs::path wallet_path = WalletPath(wallet_file);
    std::unique_ptr<LoadReservation> reservation;
    {
        LOCK(m_wallets_mutex);
        const bool loaded = std::any_of(m_wallets.begin(), m_wallets.end(), [&](const std::shared_ptr<CWallet>& wallet) { return WalletPath(wallet->GetName()) == wallet_path; });
        if (loaded || m_loading.count(wallet_path)) {
            error_string = strprintf("Error loading wallet %s. Duplicate -wallet filename specified.", wallet_file);
            return nullptr;
        }
        reservation = std::make_unique<LoadReservation>(*this, wallet_path);
    }
    if (!CWallet::Verify(wallet_file, salvage_wallet, m_options, error_string, salvaged)) return nullptr;
    return reservation;
}

std::shared_ptr<CWallet> WalletManager::OpenWallet(const std::string& wallet_file, uint64_t wallet_creation_flags)
{
    std::shared_ptr<CWallet> wallet = CWallet::CreateWalletFromFile(m_chain.get(), m_events, wallet_file, WalletPath(wallet_file), m_options, wallet_creation_flags);
    if (wallet) AddWallet(wallet);
    return wallet;
}

bool WalletManager::UnloadWallet(const std::shared_ptr<CWallet>& wallet)
{
    if (!RemoveWallet(wallet)) return false;
    m_events.Unregister(*wallet);
    return true;
}
