// Copyright (c) 2015-2018 The Bitcoin Core developers
// Copyright (c) 2019 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <reverselock.h>
#include <sync.h>
#include <test/test_tapyrus.h>

#include <boost/test/unit_test.hpp>

#include <thread>

BOOST_FIXTURE_TEST_SUITE(reverselock_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(reverselock_basics)
{
    std::mutex mutex;
    std::unique_lock<std::mutex> lock(mutex);

    BOOST_CHECK(lock.owns_lock());
    {
        reverse_lock<std::unique_lock<std::mutex> > rlock(lock);
        BOOST_CHECK(!lock.owns_lock());
    }
    BOOST_CHECK(lock.owns_lock());
}

BOOST_AUTO_TEST_CASE(reverselock_errors)
{
    std::mutex mutex;
    std::unique_lock<std::mutex> lock(mutex);

    // Make sure trying to reverse lock an unlocked lock fails
    lock.unlock();

    BOOST_CHECK(!lock.owns_lock());

    bool failed = false;
    try {
        reverse_lock<std::unique_lock<std::mutex> > rlock(lock);
    } catch(...) {
        failed = true;
    }

    BOOST_CHECK(failed);
    BOOST_CHECK(!lock.owns_lock());

    // Locking the original lock after it has been taken by a reverse lock
    // makes no sense. Ensure that the original lock no longer owns the lock
    // after giving it to a reverse one.

    lock.lock();
    BOOST_CHECK(lock.owns_lock());
    {
        reverse_lock<std::unique_lock<std::mutex> > rlock(lock);
        BOOST_CHECK(!lock.owns_lock());
    }

    BOOST_CHECK(failed);
    BOOST_CHECK(lock.owns_lock());
}

BOOST_AUTO_TEST_CASE(tracked_reverselock_recursive_mutex)
{
    RecursiveMutex mutex;
    // Whether another thread can take the mutex right now
    auto other_thread_can_lock = [&mutex]() {
        bool locked = false;
        // try_lock and unlock are paired by the value it returned, which the analysis cannot follow
        std::thread other([&mutex, &locked]() NO_THREAD_SAFETY_ANALYSIS {
            locked = mutex.try_lock();
            if (locked) mutex.unlock();
        });
        other.join();
        return locked;
    };

    WAIT_LOCK(mutex, lock);
    BOOST_CHECK(!other_thread_can_lock());
    {
        REVERSE_LOCK(lock, mutex);
        BOOST_CHECK(!lock.owns_lock());
        BOOST_CHECK(other_thread_can_lock());
    }
    BOOST_CHECK(lock.owns_lock());
    BOOST_CHECK(!other_thread_can_lock());
}

BOOST_AUTO_TEST_CASE(tracked_reverselock_lock_order)
{
#ifdef DEBUG_LOCKORDER
    bool prev = g_debug_lockorder_abort;
    g_debug_lockorder_abort = false;
#endif
    Mutex mutex1, mutex2;
    bool error_thrown = false;
    try {
        {
            WAIT_LOCK(mutex1, lock1);
            BOOST_CHECK(lock1.owns_lock());
            {
                REVERSE_LOCK(lock1, mutex1);
                BOOST_CHECK(!lock1.owns_lock());
                // mutex2 is taken while mutex1 is released, so mutex1 does not come before it.
                LOCK(mutex2);
            }
            BOOST_CHECK(lock1.owns_lock());
        }
        {
            LOCK2(mutex2, mutex1);
        }
    } catch (const std::logic_error&) {
        error_thrown = true;
    }
    BOOST_CHECK(!error_thrown);

    // Without the tracking, the lock taken meanwhile is recorded as taken after mutex3.
    Mutex mutex3, mutex4;
    {
        WAIT_LOCK(mutex3, lock3);
        reverse_lock<std::unique_lock<std::mutex>> rlock(lock3);
        LOCK(mutex4);
    }
    error_thrown = false;
    try {
        LOCK2(mutex4, mutex3);
    } catch (const std::logic_error&) {
        error_thrown = true;
    }
#ifdef DEBUG_LOCKORDER
    BOOST_CHECK(error_thrown);
    g_debug_lockorder_abort = prev;
#else
    BOOST_CHECK(!error_thrown);
#endif
}

BOOST_AUTO_TEST_SUITE_END()
