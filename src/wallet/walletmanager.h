// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_WALLET_WALLETMANAGER_H
#define TAPYRUS_WALLET_WALLETMANAGER_H

#include <fs.h>
#include <sync.h>
#include <wallet/walleteventqueue.h>
#include <wallet/walletoptions.h>
#include <walletmanagerinterface.h>

#include <memory>
#include <optional>
#include <set>
#include <string>

struct NodeContext;
struct SalvagedWalletFile;

/** Owns the loaded wallets, the wallet thread, the wallet options and the chain interface the wallets read. */
class WalletManager : public WalletManagerInterface {
public:
    /** Marks a wallet file as being loaded until destroyed, so a second load of it is refused meanwhile. */
    class LoadReservation
    {
    public:
        LoadReservation(WalletManager& manager, fs::path wallet_path);
        ~LoadReservation();
        LoadReservation(const LoadReservation&) = delete;
        LoadReservation& operator=(const LoadReservation&) = delete;

    private:
        WalletManager& m_manager;
        const fs::path m_wallet_path;
    };

    //! @throws OptionsError for an invalid wallet option.
    WalletManager(std::unique_ptr<interfaces::Chain> chain, const WalletOptionsBuilder& builder);
    //! Stops and closes the wallets, if Stop() and Close() have not.
    ~WalletManager() override;

    //! The node's manager, or null when it has none.
    static WalletManager* FromContext(const NodeContext& node);
    //! The node's manager; throws an RPC_WALLET_ERROR when it has none. Defined with the RPCs in rpcwallet.cpp.
    static WalletManager& EnsureFromContext(const NodeContext& node);

    //! Where the wallet named wallet_file is: the name itself when absolute, else in the wallet directory.
    fs::path WalletPath(const std::string& wallet_file) const;

    //! Register wallet RPCs. Defined with them in rpcwallet.cpp, which uses this class.
    void RegisterRPC(CRPCTable& tableRPC) override;

    bool StartWallets() override;

    //! Flush all wallets in preparation for shutdown.
    void Flush() override;

    //! Stop all wallets. Wallets will be flushed first.
    void Stop() override;

    //! Close all wallets.
    void Close() override;

    void SyncWalletEvents() override { m_events.Sync(); }
    //! Stops the timers, so no rebroadcast or compaction starts; the queued events are still delivered.
    void OnShutdownRequested(const ShutdownCause& cause) override { m_events.InterruptTasks(); }
    bool HasWallets() const override;
    std::vector<std::shared_ptr<CWallet>> GetWallets() const override;

    //! The loaded wallet named name, or null.
    std::shared_ptr<CWallet> GetWallet(const std::string& name) const;
    //! False when wallet is loaded already.
    bool AddWallet(const std::shared_ptr<CWallet>& wallet);
    //! False when wallet is not loaded.
    bool RemoveWallet(const std::shared_ptr<CWallet>& wallet);

    /**
     * CWallet::Verify, refusing a wallet_file that names a wallet loaded or being loaded. The returned reservation,
     * null on failure, marks it as being loaded; a caller loading it keeps it until OpenWallet() has added the wallet.
     * The verification runs without the wallet list's lock, so it does not hold up the other wallet RPCs.
     */
    std::unique_ptr<LoadReservation> VerifyWalletFile(const std::string& wallet_file, bool salvage_wallet, std::string& error_string, std::optional<SalvagedWalletFile>& salvaged);
    //! Loads or creates the wallet at WalletPath(wallet_file) and adds it; null on failure.
    std::shared_ptr<CWallet> OpenWallet(const std::string& wallet_file, uint64_t wallet_creation_flags = 0);
    //! Removes wallet and stops its events; false when it is not loaded.
    bool UnloadWallet(const std::shared_ptr<CWallet>& wallet);

private:
    //! Responsible for reading and validating the -wallet arguments and verifying the wallet database.
    //  This function will perform salvage on the wallet if requested, as long as only one wallet is
    //  being loaded (NodeArgsManager::CheckParameters forbids -salvagewallet, -zapwallettxes or -upgradewallet with multiwallet).
    bool Verify();
    //! Load wallet databases.
    bool Open();
    //! Complete startup of wallets.
    void Start();

    //! Declared first, so it outlives the wallet thread.
    const std::unique_ptr<interfaces::Chain> m_chain;
    //! Every wallet it opens refers to them, so like m_chain they must outlive the wallets.
    const WalletOptions m_options;
    //! The wallet thread and its queue; started when the wallets open.
    WalletEventQueue m_events;
    mutable Mutex m_wallets_mutex;
    std::vector<std::shared_ptr<CWallet>> m_wallets GUARDED_BY(m_wallets_mutex);
    //! The paths of the wallets a LoadReservation marks as being loaded.
    std::set<fs::path> m_loading GUARDED_BY(m_wallets_mutex);
};

#endif // TAPYRUS_WALLET_WALLETMANAGER_H
