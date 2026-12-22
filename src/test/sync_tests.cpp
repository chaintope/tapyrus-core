// Copyright (c) 2012-2020 The Bitcoin Core developers
// Copyright (c) 2019 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <sync.h>
#include <test/test_tapyrus.h>

#include <boost/test/unit_test.hpp>

#include <condition_variable>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
template <typename MutexType>
void TestPotentialDeadLockDetected(MutexType& mutex1, MutexType& mutex2)
{
    {
        LOCK2(mutex1, mutex2);
    }
    BOOST_CHECK(LockStackEmpty());
    bool error_thrown = false;
    try {
        LOCK2(mutex2, mutex1);
    } catch (const std::logic_error& e) {
        BOOST_CHECK_EQUAL(e.what(), "potential deadlock detected");
        error_thrown = true;
    }
    BOOST_CHECK(LockStackEmpty());
#ifdef DEBUG_LOCKORDER
    BOOST_CHECK(error_thrown);
#else
    BOOST_CHECK(!error_thrown);
#endif
}

#ifdef DEBUG_LOCKORDER
template <typename MutexType>
void TestDoubleLock2(MutexType& m)
{
    LOCK(m);
}

template <typename MutexType>
void TestDoubleLock(bool should_throw)
{
    const bool prev = g_debug_lockorder_abort;
    g_debug_lockorder_abort = false;

    MutexType m;
    {
        LOCK(m);
        if (should_throw) {
            BOOST_CHECK_EXCEPTION(
                TestDoubleLock2(m), std::logic_error, [](const std::logic_error& e) {
                    return std::string(e.what()) == "double lock detected";
                });
        } else {
            BOOST_CHECK_NO_THROW(TestDoubleLock2(m));
        }
    }
    BOOST_CHECK(LockStackEmpty());

    g_debug_lockorder_abort = prev;
}
#endif /* DEBUG_LOCKORDER */
} // namespace

BOOST_FIXTURE_TEST_SUITE(sync_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(lock_plain_std_mutex_and_wait_lock)
{
    // LOCK and TRY_LOCK take any mutex a std::unique_lock can lock
    std::mutex plain;
    {
        LOCK(plain);
    }
    {
        TRY_LOCK(plain, locked);
        const bool ok{locked};
        BOOST_CHECK(ok);
    }

    // A lock taken with WAIT_LOCK on a Mutex can be waited on with a condition variable
    Mutex mx;
    std::condition_variable cv;
    bool flag{false};
    std::thread t([&] {
        {
            LOCK(mx);
            flag = true;
        }
        cv.notify_one();
    });
    {
        WAIT_LOCK(mx, lock);
        cv.wait(lock, [&] { return flag; });
    }
    t.join();
}

BOOST_AUTO_TEST_CASE(destroyed_mutex_lock_orders_are_forgotten)
{
    alignas(Mutex) unsigned char a[sizeof(Mutex)];
    alignas(Mutex) unsigned char b[sizeof(Mutex)];
    Mutex* m1 = new (a) Mutex;
    Mutex* m2 = new (b) Mutex;
    {
        LOCK2(*m1, *m2);
    }
    m1->~Mutex();
    m2->~Mutex();

    // New mutexes at the same addresses, locked in the other order: with DEBUG_LOCKORDER,
    // the orders recorded for the destroyed mutexes must not report a potential deadlock.
    // They are new objects, so they have their own names, which the lock order lint reads.
    Mutex* n1 = new (a) Mutex;
    Mutex* n2 = new (b) Mutex;
    {
        LOCK2(*n2, *n1);
    }
    n1->~Mutex();
    n2->~Mutex();
}

BOOST_AUTO_TEST_CASE(potential_deadlock_detected)
{
#ifdef DEBUG_LOCKORDER
    bool prev = g_debug_lockorder_abort;
    g_debug_lockorder_abort = false;
#endif

    RecursiveMutex rmutex1, rmutex2;
    TestPotentialDeadLockDetected(rmutex1, rmutex2);

    Mutex mutex1, mutex2;
    TestPotentialDeadLockDetected(mutex1, mutex2);

#ifdef DEBUG_LOCKORDER
    g_debug_lockorder_abort = prev;
#endif
}

/* Double lock would produce an undefined behavior. Thus, we only do that if
 * DEBUG_LOCKORDER is activated to detect it. We don't want non-DEBUG_LOCKORDER
 * build to produce tests that exhibit known undefined behavior. */
#ifdef DEBUG_LOCKORDER
BOOST_AUTO_TEST_CASE(double_lock_mutex)
{
    TestDoubleLock<Mutex>(true /* should throw */);
}

BOOST_AUTO_TEST_CASE(double_lock_recursive_mutex)
{
    TestDoubleLock<RecursiveMutex>(false /* should not throw */);
}
#endif /* DEBUG_LOCKORDER */

BOOST_AUTO_TEST_SUITE_END()
