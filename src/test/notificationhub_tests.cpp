// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <blockindex.h>
#include <clientversion.h>
#include <nodecontext.h>
#include <noui.h>
#include <notificationhub.h>
#include <shutdownlistener.h>
#include <test/test_tapyrus.h>
#include <ui_interface.h>

#include <boost/signals2/connection.hpp>
#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {
const std::string FORK_WARNING{"Warning: The network does not appear to fully agree! Some miners appear to be experiencing issues."};
const std::string INVALID_CHAIN_WARNING{"Warning: We do not appear to fully agree with our peers! You may need to upgrade, or other nodes may need to upgrade."};
const std::string PRE_RELEASE{"This is a pre-release test build - use at your own risk - do not use for mining or merchant applications"};

//! The GUI text for these messages, after the pre-release notice a test build may show.
std::string GuiText(const std::string& messages)
{
    if (CLIENT_VERSION_IS_RELEASE) return messages;
    return messages.empty() ? PRE_RELEASE : PRE_RELEASE + "<hr />" + messages;
}

//! The lines -alertnotify wrote to the file, once at least count are there or 10 seconds have passed.
std::vector<std::string> AlertLines(const fs::path& file, size_t count)
{
    std::vector<std::string> lines;
    for (int32_t tries = 0; tries < 100; ++tries) {
        lines.clear();
        std::ifstream in{file.string()};
        for (std::string line; std::getline(in, line);) lines.push_back(line);
        if (lines.size() >= count) break;
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
    }
    return lines;
}

//! The clock warning for a threshold of 10 minutes, as the hub words it.
std::string ClockWarning()
{
    NotificationHub notifications;
    notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    return notifications.GetWarnings("statusbar");
}

//! Writes each call it hears, prefixed by its name, into a shared log.
class Recorder : public Notifications
{
public:
    Recorder(std::string name, std::vector<std::string>& log) : m_name(std::move(name)), m_log(log) {}

    void ReportFatalError(FatalErrorReason reason, const std::string& detail) override { m_log.push_back(m_name + " fatal error " + NotificationHub::FatalErrorMessage(reason, detail)); }
    void ReportClockOutOfSync(std::chrono::minutes threshold) override { m_log.push_back(m_name + " clock " + std::to_string(threshold.count())); }
    void ReportClockInSync() override { m_log.push_back(m_name + " clock ok"); }
    void ReportUnknownXFieldType() override { m_log.push_back(m_name + " unknown xfield"); }
    void ReportLargeWorkFork(const uint256& fork_base) override { m_log.push_back(m_name + " fork " + fork_base.ToString()); }
    void ReportInvalidChainAhead() override { m_log.push_back(m_name + " invalid chain"); }
    void ReportForkResolved() override { m_log.push_back(m_name + " fork resolved"); }
    void ReportStopHeightReached(int height) override { m_log.push_back(m_name + " stop at " + std::to_string(height)); }
    void ReportUpgradeProgress(int percent) override { m_log.push_back(m_name + " upgrade " + std::to_string(percent)); }
    void ReportFeeSettingHigh(WalletFeeSetting setting) override { m_log.push_back(m_name + " fee " + std::to_string(static_cast<int32_t>(setting))); }
    void ReportWalletFileSalvaged(const std::string& wallet_file, const std::string& backup_file, const std::string& wallet_dir) override { m_log.push_back(m_name + " salvaged " + wallet_file); }
    void ReportTransactionDataUnreadable(const std::string& wallet_file) override { m_log.push_back(m_name + " unreadable " + wallet_file); }
    void ReportPrivateKeysInDisabledWallet(const std::string& wallet_file) override { m_log.push_back(m_name + " private keys " + wallet_file); }
    void ReportTransactionChanged(const std::string& wallet_name, const uint256& txid) override { m_log.push_back(m_name + " tx " + wallet_name + " " + txid.ToString()); }

private:
    const std::string m_name;
    std::vector<std::string>& m_log;
};
/** These tests raise warnings on purpose; they go to the debug log, not the console. */
class QuietUiTestingSetup : public BasicTestingSetup
{
public:
    QuietUiTestingSetup() { noui_test_redirect(); }
    ~QuietUiTestingSetup() { noui_reconnect(); }
};
} // namespace

BOOST_FIXTURE_TEST_SUITE(notificationhub_tests, QuietUiTestingSetup)

BOOST_AUTO_TEST_CASE(later_warnings_take_the_status_bar)
{
    NotificationHub notifications;
    notifications.ReportFatalError(FatalErrorReason::SYSTEM_ERROR, "disk full");
    notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), ClockWarning());
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText("System error: disk full<hr />" + ClockWarning()));

    notifications.ReportClockInSync();
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), "System error: disk full");
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText("System error: disk full"));
}

BOOST_AUTO_TEST_CASE(an_unknown_xfield_type_warns_until_restart)
{
    NotificationHub notifications;
    std::vector<std::string> log;
    Recorder recorder{"r", log};
    notifications.Subscribe(recorder);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), "");

    notifications.ReportUnknownXFieldType();
    const std::string warning{"Warning: a peer sent an xfield type this node does not know. This node may need an upgrade."};
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), warning);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), warning);

    // Told again, it is the same warning; it goes on to the subscribers each time and nothing clears it.
    notifications.ReportUnknownXFieldType();
    notifications.ReportClockInSync();
    notifications.ReportForkResolved();
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), warning);
    BOOST_CHECK_EQUAL(log.front(), "r unknown xfield");
    BOOST_CHECK_EQUAL(std::count(log.begin(), log.end(), "r unknown xfield"), 2);
    notifications.Unsubscribe(recorder);
}

BOOST_AUTO_TEST_CASE(a_large_work_fork_hides_the_invalid_chain_warning)
{
    NotificationHub notifications;
    notifications.ReportInvalidChainAhead();
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), INVALID_CHAIN_WARNING);
    notifications.ReportLargeWorkFork(uint256S("01"));
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), FORK_WARNING);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(FORK_WARNING));
    // The fork stays announced while the chain reports only the invalid chain.
    notifications.ReportInvalidChainAhead();
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), FORK_WARNING);
}

BOOST_AUTO_TEST_CASE(readers_are_told_only_about_changes)
{
    NotificationHub notifications;
    int changes{0};
    const boost::signals2::scoped_connection counter{uiInterface.NotifyAlertChanged.connect([&changes] { ++changes; })};

    notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    BOOST_CHECK_EQUAL(changes, 1);
    notifications.ReportClockOutOfSync(std::chrono::minutes{20});
    BOOST_CHECK_EQUAL(changes, 2);
    notifications.ReportClockInSync();
    notifications.ReportClockInSync();
    BOOST_CHECK_EQUAL(changes, 3);
}

BOOST_AUTO_TEST_CASE(a_clock_out_of_sync_names_the_threshold)
{
    NotificationHub notifications;
    notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    BOOST_CHECK(notifications.GetWarnings("statusbar").find("more than 10 minutes out of sync") != std::string::npos);
    notifications.ReportClockInSync();
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(""));
}

BOOST_AUTO_TEST_CASE(the_chain_reports_set_and_clear_the_fork_warnings)
{
    NotificationHub notifications;
    notifications.ReportInvalidChainAhead();
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), INVALID_CHAIN_WARNING);
    notifications.ReportLargeWorkFork(uint256S("01"));
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), FORK_WARNING);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(FORK_WARNING));
    notifications.ReportForkResolved();
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(""));
}

BOOST_AUTO_TEST_CASE(alertnotify_runs_once_per_fork)
{
    const fs::path file{GetDataDir() / "alert.txt"};
    NotificationHub notifications;
    notifications.InitOptions({.alert_notify = "echo %s >> " + file.string(), .wallet_notify = ""});

    notifications.ReportLargeWorkFork(uint256S("01"));
    notifications.ReportLargeWorkFork(uint256S("01"));
    notifications.ReportInvalidChainAhead();
    BOOST_CHECK_EQUAL(AlertLines(file, 1).size(), 1U);
    notifications.ReportForkResolved();
    notifications.ReportLargeWorkFork(uint256S("02"));
    const std::vector<std::string> lines{AlertLines(file, 2)};
    // A second run for the first fork would have written by now.
    std::this_thread::sleep_for(std::chrono::milliseconds{200});
    BOOST_CHECK_EQUAL(AlertLines(file, 2).size(), 2U);
    BOOST_REQUIRE_EQUAL(lines.size(), 2U);
    BOOST_CHECK(lines[0].find(uint256S("01").ToString()) != std::string::npos);
    BOOST_CHECK(lines[1].find(uint256S("02").ToString()) != std::string::npos);
}

BOOST_AUTO_TEST_CASE(a_fatal_error_is_stored_and_passed_on)
{
    std::vector<std::string> log;
    Recorder recorder{"r", log};
    NotificationHub notifications;
    notifications.Subscribe(recorder);
    notifications.ReportFatalError(FatalErrorReason::INDEX_BLOCK_READ_FAILED, "00ab");
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), "Failed to read block 00ab from disk");
    const std::vector<std::string> expected{"r fatal error Failed to read block 00ab from disk"};
    BOOST_CHECK_EQUAL_COLLECTIONS(log.begin(), log.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(every_fatal_error_reason_has_a_message)
{
    for (int32_t reason = 0; reason <= static_cast<int32_t>(FatalErrorReason::INDEX_INIT_FAILED); ++reason) {
        BOOST_CHECK(!NotificationHub::FatalErrorMessage(static_cast<FatalErrorReason>(reason), "detail").empty());
    }
    BOOST_CHECK_EQUAL(NotificationHub::FatalErrorMessage(FatalErrorReason::DISK_SPACE_LOW, ""), "Disk space is low!");
    BOOST_CHECK_EQUAL(NotificationHub::FatalErrorMessage(FatalErrorReason::SYSTEM_ERROR, "disk full"), "System error: disk full");
    BOOST_CHECK_EQUAL(NotificationHub::FatalErrorMessage(FatalErrorReason::INDEX_INIT_FAILED, "txindex"), "txindex failed to initialize");
    BOOST_CHECK_EQUAL(NotificationHub::FatalErrorMessage(FatalErrorReason::BEST_CHAIN_CONNECT_FAILED, "bad-blk"), "Failed to connect the best chain: bad-blk");
}

BOOST_AUTO_TEST_CASE(the_dialog_shows_the_user_message_of_a_fatal_error)
{
    std::vector<std::string> shown;
    const boost::signals2::scoped_connection box{uiInterface.ThreadSafeMessageBox.connect(
        [&shown](const std::string& message, const std::string& caption, unsigned int style) { shown.push_back(message); return false; })};
    FatalErrorDialog::Instance().ReportFatalError(FatalErrorReason::DISK_SPACE_LOW, "");
    FatalErrorDialog::Instance().ReportFatalError(FatalErrorReason::COINS_READ_FAILED, "bad key");
    FatalErrorDialog::Instance().ReportFatalError(FatalErrorReason::BLOCK_WRITE_FAILED, "");
    const std::vector<std::string> expected{
        "Error: Disk space is low!",
        "Error reading from database, shutting down.",
        "Error: A fatal internal error occurred, see debug.log for details"};
    BOOST_CHECK_EQUAL_COLLECTIONS(shown.begin(), shown.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(wallet_start_up_warnings_show_as_warnings)
{
    std::vector<std::pair<std::string, unsigned int>> shown;
    const boost::signals2::scoped_connection box{uiInterface.ThreadSafeMessageBox.connect(
        [&shown](const std::string& message, const std::string& caption, unsigned int style) { shown.emplace_back(message, style); return false; })};
    std::vector<std::string> log;
    Recorder recorder{"r", log};
    NotificationHub notifications;
    notifications.Subscribe(recorder);

    notifications.ReportFeeSettingHigh(WalletFeeSetting::MIN_RELAY_TX_FEE);
    notifications.ReportFeeSettingHigh(WalletFeeSetting::PAY_TX_FEE);
    notifications.ReportWalletFileSalvaged("\"wallet.dat\"", "wallet.dat.1.bak", "\"/w\"");
    notifications.ReportTransactionDataUnreadable("w1");
    notifications.ReportPrivateKeysInDisabledWallet("w2");

    const std::vector<std::pair<std::string, unsigned int>> expected{
        {"-minrelaytxfee is set very high! The wallet will avoid paying less than the minimum relay fee.", CClientUIInterface::MSG_WARNING},
        {"-paytxfee is set very high! This is the transaction fee you will pay if you send a transaction.", CClientUIInterface::MSG_WARNING},
        {"Warning: Wallet file corrupt, data salvaged! Original \"wallet.dat\" saved as wallet.dat.1.bak in \"/w\"; if your balance or transactions are incorrect you should restore from a backup.", CClientUIInterface::MSG_WARNING},
        {"Error reading w1! All keys read correctly, but transaction data or address book entries might be missing or incorrect.", CClientUIInterface::MSG_WARNING},
        {"Warning: Private keys detected in wallet {w2} with disabled private keys", CClientUIInterface::MSG_WARNING}};
    BOOST_CHECK(shown == expected);
    const std::vector<std::string> heard{"r fee 0", "r fee 4", "r salvaged \"wallet.dat\"", "r unreadable w1", "r private keys w2"};
    BOOST_CHECK_EQUAL_COLLECTIONS(log.begin(), log.end(), heard.begin(), heard.end());
}

BOOST_AUTO_TEST_CASE(every_fee_setting_has_its_own_warning)
{
    std::vector<std::string> shown;
    const boost::signals2::scoped_connection box{uiInterface.ThreadSafeMessageBox.connect(
        [&shown](const std::string& message, const std::string& caption, unsigned int style) { shown.push_back(message); return false; })};
    NotificationHub notifications;
    for (int32_t setting = 0; setting <= static_cast<int32_t>(WalletFeeSetting::PAY_TX_FEE); ++setting) {
        notifications.ReportFeeSettingHigh(static_cast<WalletFeeSetting>(setting));
    }
    BOOST_REQUIRE_EQUAL(shown.size(), 5U);
    for (size_t i = 0; i < shown.size(); ++i) {
        for (size_t j = i + 1; j < shown.size(); ++j) BOOST_CHECK(shown[i] != shown[j]);
    }
}

BOOST_AUTO_TEST_CASE(walletnotify_runs_for_each_changed_transaction)
{
    const fs::path file{GetDataDir() / "wallet.txt"};
    NotificationHub notifications;
    notifications.InitOptions({.alert_notify = "", .wallet_notify = "echo %s >> " + file.string()});
    notifications.ReportTransactionChanged("w", uint256S("01"));
    notifications.ReportTransactionChanged("w", uint256S("02"));
    const std::vector<std::string> lines{AlertLines(file, 2)};
    BOOST_REQUIRE_EQUAL(lines.size(), 2U);
    BOOST_CHECK(std::count(lines.begin(), lines.end(), uint256S("01").GetHex()) == 1);
    BOOST_CHECK(std::count(lines.begin(), lines.end(), uint256S("02").GetHex()) == 1);
}

BOOST_AUTO_TEST_CASE(upgrade_progress_reaches_the_gui)
{
    std::vector<std::tuple<std::string, int, bool>> shown;
    const boost::signals2::scoped_connection progress{uiInterface.ShowProgress.connect(
        [&shown](const std::string& title, int percent, bool resume_possible) { shown.emplace_back(title, percent, resume_possible); })};
    NotificationHub notifications;
    notifications.ReportUpgradeProgress(0);
    notifications.ReportUpgradeProgress(42);
    notifications.ReportUpgradeProgress(100);
    const std::vector<std::tuple<std::string, int, bool>> expected{
        {"Upgrading txindex database", 0, true}, {"Upgrading txindex database", 42, true}, {"", 100, false}};
    BOOST_CHECK(shown == expected);
}

/** Records every shutdown request it is told of. */
class CauseRecorder : public ShutdownListener
{
public:
    void OnShutdownRequested(const ShutdownCause& cause) override { m_causes.push_back(cause); }
    std::vector<ShutdownCause> m_causes;
};

BOOST_AUTO_TEST_CASE(every_shutdown_report_tells_the_listeners_its_cause)
{
    // Posted on the main thread, so the listeners are told at once.
    NodeContext node;
    CauseRecorder listener;
    node.node_shutdown.Subscribe(listener);
    node.notifications.ReportShutdownRequested();
    node.notifications.ReportStopHeightReached(42);
    node.notifications.ReportFatalError(FatalErrorReason::DISK_SPACE_LOW, "");
    node.node_shutdown.Unsubscribe(listener);

    BOOST_REQUIRE_EQUAL(listener.m_causes.size(), 3U);
    BOOST_CHECK(listener.m_causes[0].kind == ShutdownCause::Kind::USER_REQUEST);
    BOOST_CHECK(listener.m_causes[1].kind == ShutdownCause::Kind::STOP_HEIGHT);
    BOOST_CHECK(listener.m_causes[2].kind == ShutdownCause::Kind::FATAL_ERROR);
    BOOST_CHECK(listener.m_causes[2].fatal_error == FatalErrorReason::DISK_SPACE_LOW);
    BOOST_CHECK(!listener.m_causes[0].fatal_error);
}

BOOST_AUTO_TEST_CASE(a_fatal_error_stops_the_node_with_a_failure)
{
    NodeContext node;
    node.notifications.ReportFatalError(FatalErrorReason::COINS_WRITE_FAILED, "");
    BOOST_CHECK(node.shutdown_status.IsShutdownRequested());
    BOOST_CHECK(node.node_shutdown.FatalErrorOccurred());
}

BOOST_AUTO_TEST_CASE(a_request_from_another_thread_waits_for_the_main_thread)
{
    NodeContext node;
    CauseRecorder listener;
    node.node_shutdown.Subscribe(listener);
    std::thread reporter([&] { node.notifications.ReportFatalError(FatalErrorReason::COINS_WRITE_FAILED, ""); });
    reporter.join();
    // The reporter only posted and woke the main thread; the components are told when it processes.
    BOOST_CHECK(node.shutdown_status.Get() == ShutdownStatus::State::SHUTDOWN_REQUESTED);
    BOOST_CHECK(listener.m_causes.empty());
    node.node_shutdown.Process();
    BOOST_CHECK(node.shutdown_status.Get() == ShutdownStatus::State::SHUTDOWN_IN_PROGRESS);
    BOOST_REQUIRE_EQUAL(listener.m_causes.size(), 1U);
    BOOST_CHECK(listener.m_causes[0].fatal_error == FatalErrorReason::COINS_WRITE_FAILED);
    // Processed once only.
    node.node_shutdown.Process();
    BOOST_CHECK_EQUAL(listener.m_causes.size(), 1U);
    node.node_shutdown.Unsubscribe(listener);
}

BOOST_AUTO_TEST_CASE(the_chain_manager_stops_its_loops_on_a_request)
{
    // Its long loops read the node's status, which the request changes on the reporting thread.
    BOOST_CHECK(!m_node.chainman->GetShutdownStatus().IsShutdownRequested());
    m_node.notifications.ReportFatalError(FatalErrorReason::BLOCK_WRITE_FAILED, "");
    BOOST_CHECK(m_node.chainman->GetShutdownStatus().IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(a_new_node_context_stops_on_a_hub_request_before_init)
{
    NodeContext node;
    node.notifications.ReportShutdownRequested();
    BOOST_CHECK(node.shutdown_status.IsShutdownRequested());
}

// Negative cases: what must not show, change or happen.

BOOST_AUTO_TEST_CASE(reaching_the_stop_height_is_not_an_error)
{
    std::vector<std::string> log;
    Recorder recorder{"r", log};
    NotificationHub notifications;
    notifications.Subscribe(recorder);
    int changes{0};
    const boost::signals2::scoped_connection counter{uiInterface.NotifyAlertChanged.connect([&changes] { ++changes; })};
    int boxes{0};
    const boost::signals2::scoped_connection box{uiInterface.ThreadSafeMessageBox.connect(
        [&boxes](const std::string& message, const std::string& caption, unsigned int style) { ++boxes; return false; })};

    notifications.ReportStopHeightReached(100);
    FatalErrorDialog::Instance().ReportStopHeightReached(100);
    BOOST_CHECK_EQUAL(changes, 0);
    BOOST_CHECK_EQUAL(boxes, 0);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(""));
    // The subscribers still hear it, so the node stops.
    const std::vector<std::string> expected{"r stop at 100"};
    BOOST_CHECK_EQUAL_COLLECTIONS(log.begin(), log.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(wallet_warnings_are_not_kept_for_the_status_bar)
{
    NotificationHub notifications;
    notifications.ReportFeeSettingHigh(WalletFeeSetting::MIN_TX_FEE);
    notifications.ReportTransactionDataUnreadable("w1");
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(""));
}

BOOST_AUTO_TEST_CASE(resolving_without_a_fork_changes_nothing)
{
    NotificationHub notifications;
    int changes{0};
    const boost::signals2::scoped_connection counter{uiInterface.NotifyAlertChanged.connect([&changes] { ++changes; })};
    notifications.ReportForkResolved();
    BOOST_CHECK_EQUAL(changes, 0);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(""));
}

BOOST_AUTO_TEST_CASE(the_same_fork_reported_again_tells_readers_nothing)
{
    NotificationHub notifications;
    int changes{0};
    const boost::signals2::scoped_connection counter{uiInterface.NotifyAlertChanged.connect([&changes] { ++changes; })};
    notifications.ReportLargeWorkFork(uint256S("01"));
    notifications.ReportLargeWorkFork(uint256S("01"));
    BOOST_CHECK_EQUAL(changes, 1);
}

BOOST_AUTO_TEST_CASE(upgrade_progress_sets_no_warning)
{
    NotificationHub notifications;
    int changes{0};
    const boost::signals2::scoped_connection counter{uiInterface.NotifyAlertChanged.connect([&changes] { ++changes; })};
    notifications.ReportUpgradeProgress(42);
    BOOST_CHECK_EQUAL(changes, 0);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(""));
}

BOOST_AUTO_TEST_CASE(an_empty_store_shows_nothing)
{
    const NotificationHub notifications;
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), CLIENT_VERSION_IS_RELEASE ? "" : PRE_RELEASE);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(""));
}

BOOST_AUTO_TEST_CASE(clearing_a_warning_that_is_not_set_changes_nothing)
{
    NotificationHub notifications;
    notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    int changes{0};
    const boost::signals2::scoped_connection counter{uiInterface.NotifyAlertChanged.connect([&changes] { ++changes; })};

    notifications.ReportForkResolved();
    BOOST_CHECK_EQUAL(changes, 0);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), ClockWarning());
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(ClockWarning()));
}

BOOST_AUTO_TEST_CASE(clearing_one_warning_keeps_the_others)
{
    NotificationHub notifications;
    notifications.ReportLargeWorkFork(uint256S("01"));
    notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    notifications.ReportForkResolved();
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), ClockWarning());
    BOOST_CHECK_EQUAL(notifications.GetWarnings("gui"), GuiText(ClockWarning()));
}

BOOST_AUTO_TEST_CASE(a_clock_in_sync_clears_only_the_clock_warning)
{
    NotificationHub notifications;
    notifications.ReportFatalError(FatalErrorReason::SYSTEM_ERROR, "disk full");
    int changes{0};
    const boost::signals2::scoped_connection counter{uiInterface.NotifyAlertChanged.connect([&changes] { ++changes; })};

    notifications.ReportClockInSync();
    BOOST_CHECK_EQUAL(changes, 0);
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), "System error: disk full");
}

// Subscribers: who hears what, and in which order.

BOOST_AUTO_TEST_CASE(every_subscriber_hears_each_publish_in_order)
{
    std::vector<std::string> log;
    Recorder first{"first", log};
    Recorder second{"second", log};
    NotificationHub notifications;
    notifications.Subscribe(first);
    notifications.Subscribe(second);

    notifications.ReportFatalError(FatalErrorReason::SYSTEM_ERROR, "disk full");
    notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    notifications.ReportClockInSync();
    notifications.ReportLargeWorkFork(uint256S("01"));
    notifications.ReportInvalidChainAhead();
    notifications.ReportForkResolved();
    notifications.ReportStopHeightReached(100);
    notifications.ReportUpgradeProgress(42);
    notifications.ReportTransactionChanged("w", uint256S("02"));

    const std::string fork{uint256S("01").ToString()};
    const std::vector<std::string> expected{
        "first fatal error System error: disk full", "second fatal error System error: disk full",
        "first clock 10", "second clock 10",
        "first clock ok", "second clock ok",
        "first fork " + fork, "second fork " + fork,
        "first invalid chain", "second invalid chain",
        "first fork resolved", "second fork resolved",
        "first stop at 100", "second stop at 100",
        "first upgrade 42", "second upgrade 42",
        "first tx w " + uint256S("02").ToString(), "second tx w " + uint256S("02").ToString()};
    BOOST_CHECK_EQUAL_COLLECTIONS(log.begin(), log.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(subscribers_hear_a_fatal_error_after_it_is_stored)
{
    std::vector<std::string> log;
    Recorder recorder{"r", log};
    NotificationHub notifications;
    notifications.Subscribe(recorder);
    notifications.ReportFatalError(FatalErrorReason::SYSTEM_ERROR, "disk full");
    BOOST_CHECK_EQUAL(notifications.GetWarnings("statusbar"), "System error: disk full");
    const std::vector<std::string> expected{"r fatal error System error: disk full"};
    BOOST_CHECK_EQUAL_COLLECTIONS(log.begin(), log.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(an_unsubscribed_subscriber_hears_nothing)
{
    std::vector<std::string> log;
    Recorder kept{"kept", log};
    Recorder dropped{"dropped", log};
    NotificationHub notifications;
    notifications.Subscribe(kept);
    notifications.Subscribe(dropped);
    notifications.Unsubscribe(dropped);

    notifications.ReportFatalError(FatalErrorReason::SYSTEM_ERROR, "disk full");
    const std::vector<std::string> expected{"kept fatal error System error: disk full"};
    BOOST_CHECK_EQUAL_COLLECTIONS(log.begin(), log.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(unsubscribing_a_stranger_changes_nothing)
{
    std::vector<std::string> log;
    Recorder subscribed{"subscribed", log};
    Recorder stranger{"stranger", log};
    NotificationHub notifications;
    notifications.Subscribe(subscribed);
    notifications.Unsubscribe(stranger);

    notifications.ReportInvalidChainAhead();
    const std::vector<std::string> expected{"subscribed invalid chain"};
    BOOST_CHECK_EQUAL_COLLECTIONS(log.begin(), log.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(a_requested_or_stop_height_shutdown_is_not_a_failure)
{
    NodeContext node;
    node.notifications.ReportStopHeightReached(42);
    node.notifications.ReportShutdownRequested();
    BOOST_CHECK(node.shutdown_status.IsShutdownRequested());
    BOOST_CHECK(!node.node_shutdown.FatalErrorOccurred());
}

BOOST_AUTO_TEST_CASE(an_unsubscribed_or_warning_only_listener_hears_no_shutdown)
{
    NodeContext node;
    NotificationHub& notifications = node.notifications;
    CauseRecorder gone;
    CauseRecorder kept;
    node.node_shutdown.Subscribe(gone);
    node.node_shutdown.Subscribe(kept);
    node.node_shutdown.Unsubscribe(gone);
    // Warnings are not shutdown requests.
    notifications.ReportClockOutOfSync(std::chrono::minutes{70});
    notifications.ReportLargeWorkFork(uint256());
    BOOST_CHECK(kept.m_causes.empty());
    notifications.ReportShutdownRequested();
    BOOST_CHECK(gone.m_causes.empty());
    BOOST_CHECK_EQUAL(kept.m_causes.size(), 1U);
    node.node_shutdown.Unsubscribe(kept);
}

BOOST_AUTO_TEST_CASE(processing_with_nothing_posted_does_not_begin_the_shutdown)
{
    NodeContext node;
    CauseRecorder listener;
    node.node_shutdown.Subscribe(listener);
    node.node_shutdown.Process();
    BOOST_CHECK(node.shutdown_status.Get() == ShutdownStatus::State::STARTING);
    BOOST_CHECK(listener.m_causes.empty());
    node.node_shutdown.Unsubscribe(listener);
}

BOOST_AUTO_TEST_CASE(a_new_node_context_ignores_warnings)
{
    NodeContext node;
    node.notifications.ReportInvalidChainAhead();
    node.notifications.ReportClockOutOfSync(std::chrono::minutes{10});
    BOOST_CHECK(!node.shutdown_status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(a_block_tip_ends_the_wait_for_a_tip)
{
    NodeContext node;
    CBlockIndex tip;
    std::thread chain([&] { node.notifications.ReportBlockTip(tip); });
    BOOST_CHECK(node.notifications.WaitForTip(node.shutdown_status));
    chain.join();
}

BOOST_AUTO_TEST_CASE(a_shutdown_request_ends_the_wait_for_a_tip)
{
    NodeContext node;
    node.notifications.ReportShutdownRequested();
    BOOST_CHECK(!node.notifications.WaitForTip(node.shutdown_status));
}

BOOST_AUTO_TEST_SUITE_END()
