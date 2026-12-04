// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NOTIFICATIONHUB_H
#define TAPYRUS_NOTIFICATIONHUB_H

#include <notifications.h>
#include <shutdownlistener.h>
#include <sync.h>

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <vector>

class NodeShutdownRequestManager;
class ShutdownStatus;

/**
 * What the components in this process publish to. It keeps the current message
 * of each warning for the GUI and RPC to read, and passes every publish on to
 * its subscribers, in the order they subscribed. NodeContext owns it and posts
 * its shutdown requests to its NodeShutdownRequestManager; init subscribes the error dialog.
 */
class NotificationHub : public Notifications
{
public:
    /** The commands the hub runs, which NodeArgsManager reads once at start-up. */
    struct Options {
        //! -alertnotify: run with %s replaced by the alert message.
        std::string alert_notify;
        //! -walletnotify: run with %s replaced by the changed transaction's id.
        std::string wallet_notify;
    };

    //! Sets the options once at start-up, before any component publishes; tests set them on their own hub.
    void InitOptions(const Options& options) { m_options = options; }

    void Subscribe(Notifications& subscriber);
    void Unsubscribe(Notifications& subscriber);
    //! Where the shutdown requests go; null in tests that only check what is published.
    void SetShutdownRequests(NodeShutdownRequestManager* requests) { m_shutdown_requests = requests; }

    /** Records the fatal error as a warning and logs it. */
    void ReportFatalError(FatalErrorReason reason, const std::string& detail) override;
    /** Posts a user request to the shutdown requests, then passes it on to the subscribers. */
    void ReportShutdownRequested() override;
    /** Sets the clock warning, telling the user how to fix their clock. */
    void ReportClockOutOfSync(std::chrono::minutes threshold) override;
    void ReportClockInSync() override;
    /** Sets the fork warning, running -alertnotify once per fork. */
    void ReportLargeWorkFork(const uint256& fork_base) override;
    void ReportInvalidChainAhead() override;
    void ReportForkResolved() override;
    /** Logs the stop; it is not a warning. */
    void ReportStopHeightReached(int height) override;
    /** Shows the upgrade's progress in the GUI. */
    void ReportUpgradeProgress(int percent) override;
    /** Each of the two below records the tip, wakes the waiters below, then passes it on to the subscribers. */
    void ReportChainLoaded(const CBlockIndex* tip) override;
    void ReportBlockTip(const CBlockIndex& tip) override;
    /** Each of the four below shows its warning to the user as a start-up warning. */
    void ReportFeeSettingHigh(WalletFeeSetting setting) override;
    void ReportWalletFileSalvaged(const std::string& wallet_file, const std::string& backup_file, const std::string& wallet_dir) override;
    void ReportTransactionDataUnreadable(const std::string& wallet_file) override;
    void ReportPrivateKeysInDisabledWallet(const std::string& wallet_file) override;
    /** Runs the -walletnotify command with the transaction id. */
    void ReportTransactionChanged(const std::string& wallet_name, const uint256& txid) override;

    /** Format a string that describes several potential problems detected by the core.
     * @param[in] strFor can have the following values:
     * - "statusbar": get the most important warning
     * - "gui": get all warnings, translated (where possible) for GUI, separated by <hr />
     * @returns the warning string selected by strFor
     */
    std::string GetWarnings(const std::string& strFor) const;

    /** What the log and the warnings say about the fatal error. */
    static std::string FatalErrorMessage(FatalErrorReason reason, const std::string& detail);

    /** Waits until the chain is loaded, true, or a shutdown is requested, false. tip is the loaded tip. */
    bool WaitForChainLoaded(const ShutdownStatus& status, const CBlockIndex*& tip);
    /** Waits until the chain has a tip, true, or a shutdown is requested, false: a fresh chain has one
     *  once the block import connects the genesis block. */
    bool WaitForTip(const ShutdownStatus& status);

private:
    //! What a warning is about; each has at most one current message.
    enum class WarningId {
        FATAL_ERROR,
        LARGE_WORK_FORK,
        LARGE_WORK_INVALID_CHAIN,
        CLOCK_OUT_OF_SYNC,
    };

    //! Each tells the GUI when the stored messages change, and returns whether they did.
    bool Store(WarningId id, const std::string& message);
    bool Erase(WarningId id);
    //! Runs the -alertnotify command with the message.
    void AlertNotify(const std::string& message) const;
    //! Taken out of the lock before calling them, so a subscriber may publish in turn.
    std::vector<Notifications*> Subscribers() const;
    //! Posts cause to the shutdown requests, if there are any.
    void PostShutdown(const ShutdownCause& cause);

    Options m_options;
    mutable Mutex cs_warnings;
    //! The current message of each warning, in increasing statusbar priority.
    std::map<WarningId, std::string> m_messages GUARDED_BY(cs_warnings);
    std::vector<Notifications*> m_subscribers GUARDED_BY(cs_warnings);
    NodeShutdownRequestManager* m_shutdown_requests{nullptr};

    //! Waits until the predicate holds or a shutdown is requested; false for the latter.
    template <typename Predicate>
    bool WaitForChain(const ShutdownStatus& status, Predicate ready);

    //! What start-up waits on: whether the chain is loaded, and its tip.
    std::mutex m_chain_mutex;
    std::condition_variable m_chain_cv;
    bool m_chain_loaded{false};
    const CBlockIndex* m_loaded_tip{nullptr};
    const CBlockIndex* m_tip{nullptr};
};

/** Shows a fatal error to the user. */
class FatalErrorDialog : public Notifications
{
public:
    static FatalErrorDialog& Instance();
    void ReportFatalError(FatalErrorReason reason, const std::string& detail) override;
};

#endif // TAPYRUS_NOTIFICATIONHUB_H
