// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <nodeshutdownrequestmanager.h>
#include <shutdownlistener.h>
#include <shutdownstatus.h>

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <chrono>
#include <optional>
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

static const ShutdownCause USER_REQUEST{ShutdownCause::Kind::USER_REQUEST, std::nullopt};
static const ShutdownCause FATAL_ERROR{ShutdownCause::Kind::FATAL_ERROR, FatalErrorReason::COINS_WRITE_FAILED};

/** Records every shutdown it is told of. */
class CauseRecorder : public ShutdownListener
{
public:
    void OnShutdownRequested(const ShutdownCause& cause) override { m_causes.push_back(cause); }
    std::vector<ShutdownCause> m_causes;
};

//! A node's status and the manager that changes it, as NodeContext holds them; the test's thread is the main thread.
struct ShutdownRequests {
    ShutdownStatus status;
    NodeShutdownRequestManager manager{status};

    //! Posts as a component on its own thread does, so the request waits for the main thread.
    void PostFromAnotherThread(const ShutdownCause& cause)
    {
        std::thread component([&] { manager.Post(cause); });
        component.join();
    }
};

BOOST_AUTO_TEST_SUITE(nodeshutdownrequestmanager_tests)

BOOST_AUTO_TEST_CASE(a_node_starts_runs_and_stops_in_order)
{
    ShutdownRequests requests;
    BOOST_CHECK(requests.status.Get() == State::STARTING);
    BOOST_CHECK(requests.manager.SetRunning());
    BOOST_CHECK(requests.status.Get() == State::RUNNING);
    BOOST_CHECK(!requests.status.IsShutdownRequested());
    requests.PostFromAnotherThread(USER_REQUEST);
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_REQUESTED);
    BOOST_CHECK(requests.status.IsShutdownRequested());
    requests.manager.Process();
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_IN_PROGRESS);
    BOOST_CHECK(requests.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(a_request_on_the_main_thread_is_processed_at_once)
{
    ShutdownRequests requests;
    CauseRecorder listener;
    requests.manager.Subscribe(listener);
    requests.manager.Post(USER_REQUEST);
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_IN_PROGRESS);
    BOOST_CHECK_EQUAL(listener.m_causes.size(), 1U);
    requests.manager.Unsubscribe(listener);
}

BOOST_AUTO_TEST_CASE(a_request_from_another_thread_waits_for_the_main_thread_to_tell_the_listeners)
{
    ShutdownRequests requests;
    CauseRecorder listener;
    requests.manager.Subscribe(listener);
    requests.PostFromAnotherThread(USER_REQUEST);
    requests.PostFromAnotherThread(FATAL_ERROR);
    BOOST_CHECK(listener.m_causes.empty());
    requests.manager.Process();
    BOOST_REQUIRE_EQUAL(listener.m_causes.size(), 2U);
    BOOST_CHECK(listener.m_causes[0].kind == ShutdownCause::Kind::USER_REQUEST);
    BOOST_CHECK(listener.m_causes[1].fatal_error == FatalErrorReason::COINS_WRITE_FAILED);
    BOOST_CHECK(requests.manager.FatalErrorOccurred());
    requests.manager.Unsubscribe(listener);
}

BOOST_AUTO_TEST_CASE(a_request_during_start_up_stops_the_loops)
{
    ShutdownRequests requests;
    requests.PostFromAnotherThread(USER_REQUEST);
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_REQUESTED);
    BOOST_CHECK(requests.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(a_request_from_another_thread_wakes_a_waiter)
{
    ShutdownRequests requests;
    const Clock::time_point start{Clock::now()};
    std::thread requester([&] {
        std::this_thread::sleep_for(SHORT_WAIT);
        requests.manager.Post(USER_REQUEST);
    });
    BOOST_CHECK(requests.manager.WaitUntil(start + MISSED_WAKE_UP));
    requester.join();
    BOOST_CHECK(Clock::now() - start < MISSED_WAKE_UP / 3);
}

BOOST_AUTO_TEST_CASE(a_standing_request_returns_at_once_for_every_wait)
{
    ShutdownRequests requests;
    requests.PostFromAnotherThread(USER_REQUEST);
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
    requests.PostFromAnotherThread(USER_REQUEST);
    for (std::thread& waiter : waiters) waiter.join();
    BOOST_CHECK_EQUAL(woken.load(), 3);
}

BOOST_AUTO_TEST_CASE(a_request_from_a_signal_reaches_the_receiving_manager)
{
    ShutdownRequests requests;
    requests.manager.ReceiveSignals();
    NodeShutdownRequestManager::RequestFromSignal();
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_REQUESTED);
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
    BOOST_CHECK(!requests.manager.WasPosted());
    BOOST_CHECK(!requests.manager.FatalErrorOccurred());
    const Clock::time_point start{Clock::now()};
    BOOST_CHECK(!requests.manager.WaitUntil(start + SHORT_WAIT));
    BOOST_CHECK(Clock::now() - start >= SHORT_WAIT);
}

BOOST_AUTO_TEST_CASE(a_past_deadline_returns_at_once)
{
    ShutdownRequests requests;
    BOOST_CHECK(!requests.manager.WaitUntil(Clock::now() - std::chrono::seconds{1}));
}

BOOST_AUTO_TEST_CASE(a_signal_request_is_not_processed_until_posted)
{
    ShutdownRequests requests;
    CauseRecorder listener;
    requests.manager.Subscribe(listener);
    requests.manager.ReceiveSignals();
    NodeShutdownRequestManager::RequestFromSignal();
    requests.manager.Process();
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_REQUESTED);
    BOOST_CHECK(!requests.manager.WasPosted());
    BOOST_CHECK(listener.m_causes.empty());
    requests.manager.Unsubscribe(listener);
}

BOOST_AUTO_TEST_CASE(a_user_request_is_not_a_failure)
{
    ShutdownRequests requests;
    requests.PostFromAnotherThread(USER_REQUEST);
    BOOST_CHECK(!requests.manager.FatalErrorOccurred());
}

BOOST_AUTO_TEST_CASE(a_node_asked_to_stop_during_start_up_does_not_become_running)
{
    ShutdownRequests requests;
    requests.PostFromAnotherThread(USER_REQUEST);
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

BOOST_AUTO_TEST_CASE(a_cause_posted_before_is_not_told_again)
{
    ShutdownRequests requests;
    CauseRecorder listener;
    requests.manager.Subscribe(listener);
    requests.manager.Post(USER_REQUEST);
    requests.manager.Post(USER_REQUEST);
    requests.PostFromAnotherThread(USER_REQUEST);
    requests.manager.Process();
    BOOST_CHECK_EQUAL(listener.m_causes.size(), 1U);
    requests.manager.Unsubscribe(listener);
}

BOOST_AUTO_TEST_CASE(a_different_cause_is_told_after_the_first)
{
    ShutdownRequests requests;
    CauseRecorder listener;
    requests.manager.Subscribe(listener);
    requests.manager.Post(USER_REQUEST);
    requests.manager.Post(FATAL_ERROR);
    BOOST_REQUIRE_EQUAL(listener.m_causes.size(), 2U);
    BOOST_CHECK(listener.m_causes[0].kind == ShutdownCause::Kind::USER_REQUEST);
    BOOST_CHECK(listener.m_causes[1].kind == ShutdownCause::Kind::FATAL_ERROR);
    // The same fatal error again, but with another reason, is a new cause.
    requests.manager.Post(ShutdownCause{ShutdownCause::Kind::FATAL_ERROR, FatalErrorReason::BLOCK_WRITE_FAILED});
    BOOST_CHECK_EQUAL(listener.m_causes.size(), 3U);
    requests.manager.Unsubscribe(listener);
}

BOOST_AUTO_TEST_CASE(a_shutdown_in_progress_is_final)
{
    ShutdownRequests requests;
    CauseRecorder listener;
    requests.manager.Subscribe(listener);
    requests.manager.Post(USER_REQUEST);
    requests.PostFromAnotherThread(FATAL_ERROR);
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_IN_PROGRESS);
    BOOST_CHECK(!requests.manager.SetRunning());
    BOOST_CHECK(requests.status.Get() == State::SHUTDOWN_IN_PROGRESS);
    // Waits still see the request that started it.
    BOOST_CHECK(requests.manager.WaitUntil(Clock::now() + MISSED_WAKE_UP));
    // A later request is still told, once processed.
    requests.manager.Process();
    BOOST_CHECK_EQUAL(listener.m_causes.size(), 2U);
    requests.manager.Unsubscribe(listener);
}

BOOST_AUTO_TEST_CASE(an_unsubscribed_listener_is_not_told)
{
    ShutdownRequests requests;
    CauseRecorder gone;
    requests.manager.Subscribe(gone);
    requests.manager.Unsubscribe(gone);
    requests.manager.Post(USER_REQUEST);
    BOOST_CHECK(gone.m_causes.empty());
}

BOOST_AUTO_TEST_CASE(a_signal_after_the_receiver_is_destroyed_reaches_nobody)
{
    {
        ShutdownRequests gone;
        gone.manager.ReceiveSignals();
    }
    // Would use the destroyed manager if the destructor left it as the target.
    NodeShutdownRequestManager::RequestFromSignal();
    const ShutdownRequests other;
    BOOST_CHECK(!other.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_CASE(destroying_a_manager_that_does_not_receive_signals_keeps_the_receiver)
{
    ShutdownRequests receiver;
    receiver.manager.ReceiveSignals();
    {
        const ShutdownRequests bystander;
    }
    NodeShutdownRequestManager::RequestFromSignal();
    BOOST_CHECK(receiver.status.IsShutdownRequested());
}

BOOST_AUTO_TEST_SUITE_END()
