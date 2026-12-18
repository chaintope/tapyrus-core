// Copyright (c) 2017-2018 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_WALLETMANAGERINTERFACE_H
#define TAPYRUS_WALLETMANAGERINTERFACE_H

#include <shutdownlistener.h>

#include <memory>
#include <vector>

class ArgsManager;
class CRPCTable;
class CWallet;
class WalletOptionsBuilder;

namespace interfaces {
class Chain;
} // namespace interfaces

/** What the node calls on the wallets, so it needs no wallet headers. */
class WalletManagerInterface : public ShutdownListener {
public:
    //! The manager, owning chain and building its options with builder, or null without wallet support or with -disablewallet.
    //! @throws OptionsError for an invalid wallet option.
    static std::unique_ptr<WalletManagerInterface> Make(std::unique_ptr<interfaces::Chain> chain, const WalletOptionsBuilder& builder);
    //! Registers the wallet options on args; hidden ones without wallet support.
    static void RegisterOptions(ArgsManager& args);

    virtual ~WalletManagerInterface() = default;

    /** Register wallet RPC*/
    virtual void RegisterRPC(CRPCTable& table) = 0;
    /**
     * Verifies the -wallet wallet files, salvaging one when asked to. It needs no node component, so init runs it
     * before any thread starts; false after reporting a failure.
     */
    virtual bool VerifyWallets() = 0;
    /** Opens and starts the -wallet wallets once the node has started; false after reporting a failure. */
    virtual bool StartWallets() = 0;
    /** Flush Wallets*/
    virtual void Flush() = 0;
    /** Stop Wallets*/
    virtual void Stop() = 0;
    /** Close wallets */
    virtual void Close() = 0;
    /** Waits until the wallet thread has delivered the events queued before the call */
    virtual void SyncWalletEvents() = 0;
    virtual bool HasWallets() const = 0;
    //! The loaded wallets.
    virtual std::vector<std::shared_ptr<CWallet>> GetWallets() const = 0;
};

#endif // TAPYRUS_WALLETMANAGERINTERFACE_H
