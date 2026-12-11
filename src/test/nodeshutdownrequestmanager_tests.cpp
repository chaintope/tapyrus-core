// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <nodeshutdownrequestmanager.h>
#include <shutdownstatus.h>

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#ifndef WIN32
#include <csignal>
#endif

using Clock = std::chrono::steady_clock;
using State = ShutdownStatus::State;

//! Long enough that a wait reaching it means the wake-up was missed.
static constexpr std::chrono::seconds MISSED_WAKE_UP{30};
//! Short enough to keep the tests fast, long enough to see a wait sleep.
static constexpr std::chrono::milliseconds SHORT_WAIT{50};

//! A node's status and the manager that changes it, as NodeContext holds them.
struct ShutdownRequests {
    ShutdownStatus status;
    NodeShutdownRequestManager manager{status};
};

BOOST_AUTO_TEST_SUITE(nodeshutdownrequestmanager_tests)

BOOST_AUTO_TEST_CASE(a_node_starts_runs_and_stops_in_order)
{
    ShutdownRequests requests;
    BOOST_CHECK(requests.status.Get() == State::STARTING);
    BOOST_CHECK(requests.manager.SetRunning());
    BOOST_CHECK(requests.status.Get() == State::RUNNING);
    BOOST_CHECK(!requests.status.IsShutdownRequested());
    BOOST_CHECK(requests.manager.Request());
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_REQUESTED);
    BOOST_CHECK(requests.status.IsShutdownRequested());
    requests.manager.SetInProgress();
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_IN_PROGRESS);
    BOOST_CHECK(requests.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(a_request_during_start_up_stops_the_loops)
{
    ShutdownRequests requests;
    BOOST_CHECK(requests.manager.Request());
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_REQUESTED);
    BOOST_CHECK(requests.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(a_failed_start_up_stops_without_a_request)
{
    ShutdownRequests requests;
    requests.manager.SetInProgress();
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_IN_PROGRESS);
    BOOST_CHECK(requests.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(each_hub_report_that_stops_the_node_requests_a_shutdown)
{
    ShutdownRequests fatal;
    fatal.manager.ReportFatalError(FatalErrorReason::DISK_SPACE_LOW, "");
    BOOST_CHECK(fatal.status.IsShutdownRequested());

    ShutdownRequests asked;
    asked.manager.ReportShutdownRequested();
    BOOST_CHECK(asked.status.IsShutdownRequested());

    ShutdownRequests stop_height;
    stop_height.manager.ReportStopHeightReached(int32_t{10});
    BOOST_CHECK(stop_height.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(a_request_from_another_thread_wakes_a_waiter)
{
    ShutdownRequests requests;
    const Clock::time_point start{Clock::now()};
    std::thread requester([&] {
        std::this_thread::sleep_for(SHORT_WAIT);
        requests.manager.Request();
    });
    BOOST_CHECK(requests.manager.WaitUntil(start + MISSED_WAKE_UP));
    requester.join();
    BOOST_CHECK(Clock::now() - start < MISSED_WAKE_UP / 3);
}

BOOST_AUTO_TEST_CASE(a_standing_request_returns_at_once_for_every_wait)
{
    ShutdownRequests requests;
    requests.manager.Request();
    const Clock::time_point start{Clock::now()};
    for (int32_t i = 0; i < 3; ++i) BOOST_CHECK(requests.manager.WaitUntil(Clock::now() + MISSED_WAKE_UP));
    BOOST_CHECK(Clock::now() - start < MISSED_WAKE_UP / 3);
    BOOST_CHECK(requests.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(every_waiter_wakes)
{
    ShutdownRequests requests;
    std::atomic<int32_t> woken{0};
    std::vector<std::thread> waiters;
    for (int32_t i = 0; i < 3; ++i) {
        waiters.emplace_back([&] {
            if (requests.manager.WaitUntil(Clock::now() + MISSED_WAKE_UP)) ++woken;
        });
    }
    std::this_thread::sleep_for(SHORT_WAIT);
    requests.manager.Request();
    for (std::thread& waiter : waiters) waiter.join();
    BOOST_CHECK_EQUAL(woken.load(), 3);
}

BOOST_AUTO_TEST_CASE(only_the_first_request_reports_making_it)
{
    ShutdownRequests requests;
    BOOST_CHECK(requests.manager.Request());
    BOOST_CHECK(!requests.manager.Request());
}

BOOST_AUTO_TEST_CASE(a_request_from_a_signal_reaches_the_receiving_manager)
{
    ShutdownRequests requests;
    requests.manager.ReceiveSignals();
    NodeShutdownRequestManager::RequestFromSignal();
    BOOST_CHECK(requests.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(the_last_manager_to_receive_signals_gets_the_request)
{
    ShutdownRequests first;
    ShutdownRequests second;
    first.manager.ReceiveSignals();
    second.manager.ReceiveSignals();
    NodeShutdownRequestManager::RequestFromSignal();
    BOOST_CHECK(!first.status.IsShutdownRequested());
    BOOST_CHECK(second.status.IsShutdownRequested());
}

#ifndef WIN32
static void RequestOnSignal(int)
{
    NodeShutdownRequestManager::RequestFromSignal();
}

BOOST_AUTO_TEST_CASE(a_signal_handler_request_wakes_a_waiter)
{
    ShutdownRequests requests;
    requests.manager.ReceiveSignals();
    struct sigaction action{};
    action.sa_handler = RequestOnSignal;
    struct sigaction previous{};
    BOOST_REQUIRE(sigaction(SIGUSR1, &action, &previous) == 0);

    std::thread signaller([] {
        std::this_thread::sleep_for(SHORT_WAIT);
        std::raise(SIGUSR1);
    });
    BOOST_CHECK(requests.manager.WaitUntil(Clock::now() + MISSED_WAKE_UP));
    signaller.join();

    sigaction(SIGUSR1, &previous, nullptr);
}
#endif

// Negative cases: what must not change, wake or be reached.

BOOST_AUTO_TEST_CASE(nothing_is_requested_at_first)
{
    ShutdownRequests requests;
    BOOST_CHECK(!requests.status.IsShutdownRequested());
    const Clock::time_point start{Clock::now()};
    BOOST_CHECK(!requests.manager.WaitUntil(start + SHORT_WAIT));
    BOOST_CHECK(Clock::now() - start >= SHORT_WAIT);
}

BOOST_AUTO_TEST_CASE(a_past_deadline_returns_at_once)
{
    ShutdownRequests requests;
    BOOST_CHECK(!requests.manager.WaitUntil(Clock::now() - std::chrono::seconds{1}));
}

BOOST_AUTO_TEST_CASE(a_node_asked_to_stop_during_start_up_does_not_become_running)
{
    ShutdownRequests requests;
    requests.manager.Request();
    BOOST_CHECK(!requests.manager.SetRunning());
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_REQUESTED);
}

BOOST_AUTO_TEST_CASE(a_running_node_does_not_start_again)
{
    ShutdownRequests requests;
    BOOST_CHECK(requests.manager.SetRunning());
    BOOST_CHECK(!requests.manager.SetRunning());
    BOOST_CHECK(requests.status.Get() == State::RUNNING);
}

BOOST_AUTO_TEST_CASE(a_shutdown_in_progress_is_final)
{
    ShutdownRequests requests;
    requests.manager.Request();
    requests.manager.SetInProgress();
    BOOST_CHECK(!requests.manager.Request());
    BOOST_CHECK(!requests.manager.SetRunning());
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_IN_PROGRESS);
    // Waits still see the request that started it.
    BOOST_CHECK(requests.manager.WaitUntil(Clock::now() + MISSED_WAKE_UP));
}

BOOST_AUTO_TEST_CASE(a_signal_after_the_receiver_is_destroyed_reaches_nobody)
{
    {
        ShutdownRequests gone;
        gone.manager.ReceiveSignals();
    }
    // Would use the destroyed manager if the destructor left it as the target.
    NodeShutdownRequestManager::RequestFromSignal();
    ShutdownRequests other;
    BOOST_CHECK(!other.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(destroying_a_manager_that_does_not_receive_signals_keeps_the_receiver)
{
    ShutdownRequests receiver;
    receiver.manager.ReceiveSignals();
    {
        ShutdownRequests bystander;
    }
    NodeShutdownRequestManager::RequestFromSignal();
    BOOST_CHECK(receiver.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_SUITE_END()
