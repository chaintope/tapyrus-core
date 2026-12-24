// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <notificationhub.h>

#include <clientversion.h>
#include <nodeshutdownrequestmanager.h>
#include <shutdownstatus.h>
#include <sync.h>
#include <ui_interface.h>
#include <util.h>
#include <utilstrencodings.h>
#include <wallet/walletmessages.h>

#include <algorithm>
#include <cassert>
#include <thread>

#include <boost/algorithm/string/replace.hpp>

void NotificationHub::Subscribe(Notifications& subscriber)
{
    LOCK(cs_warnings);
    m_subscribers.push_back(&subscriber);
}

void NotificationHub::Unsubscribe(Notifications& subscriber)
{
    LOCK(cs_warnings);
    m_subscribers.erase(std::remove(m_subscribers.begin(), m_subscribers.end(), &subscriber), m_subscribers.end());
}

std::vector<Notifications*> NotificationHub::Subscribers() const
{
    LOCK(cs_warnings);
    return m_subscribers;
}

bool NotificationHub::Store(WarningId id, const std::string& message)
{
    {
        LOCK(cs_warnings);
        auto [it, inserted] = m_messages.try_emplace(id, message);
        if (!inserted) {
            if (it->second == message) return false;
            it->second = message;
        }
    }
    // Readers show the warnings, so they are told about every change.
    uiInterface.NotifyAlertChanged();
    return true;
}

bool NotificationHub::Erase(WarningId id)
{
    {
        LOCK(cs_warnings);
        if (m_messages.erase(id) == 0) return false;
    }
    uiInterface.NotifyAlertChanged();
    return true;
}

void NotificationHub::AlertNotify(const std::string& message) const
{
    std::string strCmd = m_options.alert_notify;
    if (strCmd.empty()) return;

    // Alert text should be plain ascii coming from a trusted source, but to
    // be safe we first strip anything not in safeChars, then add single quotes around
    // the whole string before passing it to the shell:
    std::string singleQuote("'");
    std::string safeStatus = SanitizeString(message);
    safeStatus = singleQuote+safeStatus+singleQuote;
    boost::replace_all(strCmd, "%s", safeStatus);

    std::thread t(runCommand, strCmd);
    t.detach(); // thread runs free
}

void NotificationHub::ReportFatalError(FatalErrorReason reason, const std::string& detail)
{
    const std::string message{FatalErrorMessage(reason, detail)};
    Store(WarningId::FATAL_ERROR, message);
    LogError("*** %s\n", message);
    for (Notifications* subscriber : Subscribers()) subscriber->ReportFatalError(reason, detail);
    PostShutdown(ShutdownCause{ShutdownCause::Kind::FATAL_ERROR, reason});
}

void NotificationHub::PostShutdown(const ShutdownCause& cause)
{
    if (m_shutdown_requests) m_shutdown_requests->Post(cause);
}

void NotificationHub::ReportShutdownRequested()
{
    PostShutdown(ShutdownCause{ShutdownCause::Kind::USER_REQUEST, std::nullopt});
    for (Notifications* subscriber : Subscribers()) subscriber->ReportShutdownRequested();
}

void NotificationHub::ReportClockOutOfSync(std::chrono::minutes threshold)
{
    const std::string message{strprintf(_(
        "Your computer's date and time appear to be more than %d minutes out of sync with the network, "
        "this may lead to consensus failure. After you've confirmed your computer's clock, this message "
        "should no longer appear when you restart your node. Without a restart, it should stop showing "
        "automatically after you've connected to a sufficient number of new outbound peers, which may "
        "take some time. You can inspect the `timeoffset` field of the `getpeerinfo` and `getnetworkinfo` "
        "RPC methods to get more info."
    ), threshold.count())};
    LogWarning("%s\n", message);
    Store(WarningId::CLOCK_OUT_OF_SYNC, message);
    for (Notifications* subscriber : Subscribers()) subscriber->ReportClockOutOfSync(threshold);
}

void NotificationHub::ReportClockInSync()
{
    Erase(WarningId::CLOCK_OUT_OF_SYNC);
    for (Notifications* subscriber : Subscribers()) subscriber->ReportClockInSync();
}

void NotificationHub::ReportUnknownXFieldType()
{
    // A peer can send it as well, so it only says that the node may need an upgrade.
    const std::string text{"a peer sent an xfield type this node does not know. This node may need an upgrade."};
    if (Store(WarningId::UNKNOWN_XFIELD_TYPE, "Warning: " + text)) LogWarning("%s\n", text);
    for (Notifications* subscriber : Subscribers()) subscriber->ReportUnknownXFieldType();
}

void NotificationHub::ReportLargeWorkFork(const uint256& fork_base)
{
    // While the warning is set, this fork has been announced.
    if (Store(WarningId::LARGE_WORK_FORK, "Warning: The network does not appear to fully agree! Some miners appear to be experiencing issues.")) {
        AlertNotify("'Warning: Large-work fork detected, forking after block " + fork_base.ToString() + "'");
    }
    for (Notifications* subscriber : Subscribers()) subscriber->ReportLargeWorkFork(fork_base);
}

void NotificationHub::ReportInvalidChainAhead()
{
    Store(WarningId::LARGE_WORK_INVALID_CHAIN, "Warning: We do not appear to fully agree with our peers! You may need to upgrade, or other nodes may need to upgrade.");
    for (Notifications* subscriber : Subscribers()) subscriber->ReportInvalidChainAhead();
}

void NotificationHub::ReportForkResolved()
{
    Erase(WarningId::LARGE_WORK_FORK);
    Erase(WarningId::LARGE_WORK_INVALID_CHAIN);
    for (Notifications* subscriber : Subscribers()) subscriber->ReportForkResolved();
}

void NotificationHub::ReportStopHeightReached(int height)
{
    LogInfo("Stopping at height %d as -stopatheight asks\n", height);
    for (Notifications* subscriber : Subscribers()) subscriber->ReportStopHeightReached(height);
    PostShutdown(ShutdownCause{ShutdownCause::Kind::STOP_HEIGHT, std::nullopt});
}

void NotificationHub::ReportFeeSettingHigh(WalletFeeSetting setting)
{
    InitWarning(WalletMessages::FeeSettingHigh(setting));
    for (Notifications* subscriber : Subscribers()) subscriber->ReportFeeSettingHigh(setting);
}

void NotificationHub::ReportWalletFileSalvaged(const std::string& wallet_file, const std::string& backup_file, const std::string& wallet_dir)
{
    InitWarning(WalletMessages::WalletFileSalvaged(wallet_file, backup_file, wallet_dir));
    for (Notifications* subscriber : Subscribers()) subscriber->ReportWalletFileSalvaged(wallet_file, backup_file, wallet_dir);
}

void NotificationHub::ReportTransactionDataUnreadable(const std::string& wallet_file)
{
    InitWarning(WalletMessages::TransactionDataUnreadable(wallet_file));
    for (Notifications* subscriber : Subscribers()) subscriber->ReportTransactionDataUnreadable(wallet_file);
}

void NotificationHub::ReportPrivateKeysInDisabledWallet(const std::string& wallet_file)
{
    InitWarning(WalletMessages::PrivateKeysInDisabledWallet(wallet_file));
    for (Notifications* subscriber : Subscribers()) subscriber->ReportPrivateKeysInDisabledWallet(wallet_file);
}

void NotificationHub::ReportTransactionChanged(const std::string& wallet_name, const uint256& txid)
{
    std::string strCmd = m_options.wallet_notify;
    if (!strCmd.empty()) {
        boost::replace_all(strCmd, "%s", txid.GetHex());
        std::thread t(runCommand, strCmd);
        t.detach(); // thread runs free
    }
    for (Notifications* subscriber : Subscribers()) subscriber->ReportTransactionChanged(wallet_name, txid);
}

void NotificationHub::ReportBlockTip(const CBlockIndex& tip)
{
    {
        std::lock_guard<std::mutex> lock(m_chain_mutex);
        m_tip = &tip;
    }
    m_chain_cv.notify_all();
    for (Notifications* subscriber : Subscribers()) subscriber->ReportBlockTip(tip);
}

template <typename Predicate>
bool NotificationHub::WaitForChain(const ShutdownStatus& status, Predicate ready)
{
    std::unique_lock<std::mutex> lock(m_chain_mutex);
    // A signal handler only sets the status, so it is checked between short waits.
    while (!ready()) {
        if (status.IsShutdownRequested()) return false;
        m_chain_cv.wait_for(lock, std::chrono::milliseconds{100});
    }
    return true;
}

bool NotificationHub::WaitForTip(const ShutdownStatus& status)
{
    return WaitForChain(status, [this] { return m_tip != nullptr; });
}

void NotificationHub::ReportUpgradeProgress(int percent)
{
    if (percent < 100) {
        uiInterface.ShowProgress(_("Upgrading txindex database"), percent, true);
    } else {
        uiInterface.ShowProgress("", 100, false);
    }
    for (Notifications* subscriber : Subscribers()) subscriber->ReportUpgradeProgress(percent);
}

std::string NotificationHub::GetWarnings(const std::string& strFor) const
{
    std::string strStatusBar;
    std::string strGUI;
    const std::string uiAlertSeperator = "<hr />";

    LOCK(cs_warnings);

    if (!CLIENT_VERSION_IS_RELEASE) {
        strStatusBar = "This is a pre-release test build - use at your own risk - do not use for mining or merchant applications";
        strGUI = _("This is a pre-release test build - use at your own risk - do not use for mining or merchant applications");
    }

    // Later warnings take the status bar; the GUI shows them all.
    for (const auto& [id, message] : m_messages) {
        // A large-work fork already says the network disagrees.
        if (id == WarningId::LARGE_WORK_INVALID_CHAIN && m_messages.count(WarningId::LARGE_WORK_FORK)) continue;
        strStatusBar = message;
        // The fork and the unknown xfield texts are stored in English, so the RPC shows them as they are
        // and the GUI translates them, each with its own literal so that the translation files list it;
        // the others are stored as shown.
        std::string gui_text{message};
        switch (id) {
        case WarningId::LARGE_WORK_FORK:
            gui_text = _("Warning: The network does not appear to fully agree! Some miners appear to be experiencing issues.");
            break;
        case WarningId::LARGE_WORK_INVALID_CHAIN:
            gui_text = _("Warning: We do not appear to fully agree with our peers! You may need to upgrade, or other nodes may need to upgrade.");
            break;
        case WarningId::UNKNOWN_XFIELD_TYPE:
            gui_text = _("Warning: a peer sent an xfield type this node does not know. This node may need an upgrade.");
            break;
        case WarningId::FATAL_ERROR:
        case WarningId::CLOCK_OUT_OF_SYNC:
            break;
        }
        strGUI += (strGUI.empty() ? "" : uiAlertSeperator) + gui_text;
    }

    if (strFor == "gui")
        return strGUI;
    else if (strFor == "statusbar")
        return strStatusBar;
    assert(!"GetWarnings(): invalid parameter");
    return "error";
}

std::string NotificationHub::FatalErrorMessage(FatalErrorReason reason, const std::string& detail)
{
    switch (reason) {
    case FatalErrorReason::DISK_SPACE_LOW: return "Disk space is low!";
    case FatalErrorReason::BLOCK_WRITE_FAILED: return "Failed to write block";
    case FatalErrorReason::UNDO_WRITE_FAILED: return "Failed to write undo data";
    case FatalErrorReason::BLOCK_FILE_FLUSH_FAILED: return "Flushing block file to disk failed. This is likely the result of an I/O error.";
    case FatalErrorReason::BLOCK_INDEX_WRITE_FAILED: return "Failed to write to block index database";
    case FatalErrorReason::COINS_WRITE_FAILED: return "Failed to write to coin database";
    case FatalErrorReason::COINS_READ_FAILED: return "Error reading from database: " + detail;
    case FatalErrorReason::CORRUPT_BLOCK: return "Corrupt block found indicating potential hardware failure; shutting down";
    case FatalErrorReason::BLOCK_READ_FAILED: return "Failed to read block";
    case FatalErrorReason::SYSTEM_ERROR: return "System error: " + detail;
    case FatalErrorReason::FLUSH_SYSTEM_ERROR: return "System error while flushing: " + detail;
    case FatalErrorReason::BEST_CHAIN_CONNECT_FAILED: return "Failed to connect the best chain: " + detail;
    case FatalErrorReason::INDEX_BLOCK_READ_FAILED: return "Failed to read block " + detail + " from disk";
    case FatalErrorReason::INDEX_BLOCK_WRITE_FAILED: return "Failed to write block " + detail + " to index database";
    case FatalErrorReason::INDEX_FIRST_BLOCK_NOT_GENESIS: return "First block connected is not the genesis block (height=" + detail + ")";
    case FatalErrorReason::INDEX_LOCATOR_BLOCK_NOT_FOUND: return "First block (hash=" + detail + ") in locator was not found";
    case FatalErrorReason::INDEX_INIT_FAILED: return detail + " failed to initialize";
    } // no default case, so the compiler can warn about missing cases
    assert(false);
    return "";
}

FatalErrorDialog& FatalErrorDialog::Instance()
{
    static FatalErrorDialog instance;
    return instance;
}

void FatalErrorDialog::ReportFatalError(FatalErrorReason reason, const std::string& detail)
{
    std::string message;
    switch (reason) {
    case FatalErrorReason::DISK_SPACE_LOW: message = _("Error: Disk space is low!"); break;
    case FatalErrorReason::COINS_READ_FAILED: message = _("Error reading from database, shutting down."); break;
    default: message = _("Error: A fatal internal error occurred, see debug.log for details");
    }
    uiInterface.ThreadSafeMessageBox(message, "", CClientUIInterface::MSG_ERROR);
}

