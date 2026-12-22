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
#include <thread>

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

BOOST_AUTO_TEST_SUITE_END()
