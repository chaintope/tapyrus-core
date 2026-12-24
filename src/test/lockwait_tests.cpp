// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <lockwaitmonitor.h>
#include <sync.h>
#include <test/test_tapyrus.h>

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>
#include <vector>

namespace {
//! A value behind a reader-writer lock, as the validation path's caches are
class GuardedCounter
{
public:
    void Increment()
    {
        LOCK(m_mutex);
        ++m_value;
    }

    int32_t Get() const
    {
        READ_LOCK(m_mutex);
        return m_value;
    }

    SharedMutex& GetMutex() const { return m_mutex; }

private:
    mutable SharedMutex m_mutex;
    int32_t m_value GUARDED_BY(m_mutex){0};
};

void SleepFor(std::chrono::milliseconds duration)
{
    std::this_thread::sleep_for(duration);
}

void WaitUntilSet(const std::atomic<bool>& flag)
{
    while (!flag.load()) std::this_thread::yield();
}

#ifdef DEBUG_LOCKWAIT
uint64_t CountWaits(LockWaitKind kind)
{
    uint64_t count{0};
    for (const LockWaitMonitor::Entry& entry : LockWaitMonitor::Instance().Snapshot()) {
        if (entry.kind == kind) count += entry.count;
    }
    return count;
}

//! Clears the monitor and sets its thresholds for one test, and puts them back
class MonitorScope
{
public:
    MonitorScope()
    {
        LockWaitMonitor::Instance().Reset();
        LockWaitMonitor::Instance().SetRecordThreshold(std::chrono::milliseconds{1});
        LockWaitMonitor::Instance().SetWarnThreshold(std::chrono::milliseconds{50});
    }

    ~MonitorScope()
    {
        LockWaitMonitor::Instance().SetRecordThreshold(std::chrono::microseconds{1});
        LockWaitMonitor::Instance().SetWarnThreshold(std::chrono::milliseconds{100});
        LockWaitMonitor::Instance().Reset();
    }
};

void PrintReport(const char* title)
{
    std::cout << "\n=== " << title << " ===\n" << LockWaitMonitor::Instance().Report() << std::flush;
}
#endif
} // namespace

BOOST_FIXTURE_TEST_SUITE(lockwait_tests, BasicTestingSetup)

#ifdef DEBUG_LOCKWAIT

BOOST_AUTO_TEST_CASE(readers_wait_for_a_writer)
{
    MonitorScope scope;
    GuardedCounter counter;
    std::atomic<bool> writer_holds{false};

    std::thread writer([&] {
        LOCK(counter.GetMutex());
        writer_holds = true;
        SleepFor(std::chrono::milliseconds{100});
    });
    WaitUntilSet(writer_holds);

    std::vector<std::thread> readers;
    for (int32_t i{0}; i < 3; ++i) {
        readers.emplace_back([&] { BOOST_CHECK_EQUAL(counter.Get(), 0); });
    }
    for (std::thread& reader : readers) reader.join();
    writer.join();

    PrintReport("three readers wait for one writer");
    BOOST_CHECK_EQUAL(CountWaits(LockWaitKind::SHARED), uint64_t{3});
    BOOST_CHECK_EQUAL(CountWaits(LockWaitKind::EXCLUSIVE), uint64_t{0});
    const std::vector<LockWaitMonitor::Entry> rows = LockWaitMonitor::Instance().Snapshot();
    BOOST_REQUIRE_EQUAL(rows.size(), size_t{1});
    // The writer took the lock last, so it is named as the holder
    BOOST_CHECK(rows[0].holder.file != nullptr);
    BOOST_CHECK(rows[0].longest >= std::chrono::milliseconds{1});
}

BOOST_AUTO_TEST_CASE(readers_do_not_wait_for_readers)
{
    MonitorScope scope;
    GuardedCounter counter;
    std::atomic<bool> first_reads{false};
    std::atomic<bool> release{false};

    std::thread holder([&] {
        READ_LOCK(counter.GetMutex());
        first_reads = true;
        WaitUntilSet(release);
    });
    WaitUntilSet(first_reads);

    std::vector<std::thread> readers;
    for (int32_t i{0}; i < 4; ++i) {
        readers.emplace_back([&] { BOOST_CHECK_EQUAL(counter.Get(), 0); });
    }
    for (std::thread& reader : readers) reader.join();
    release = true;
    holder.join();

    PrintReport("readers with a reader holding the lock");
    BOOST_CHECK_EQUAL(CountWaits(LockWaitKind::SHARED), uint64_t{0});
    BOOST_CHECK_EQUAL(CountWaits(LockWaitKind::EXCLUSIVE), uint64_t{0});
}

BOOST_AUTO_TEST_CASE(a_writer_waits_for_readers)
{
    MonitorScope scope;
    GuardedCounter counter;
    std::atomic<bool> reader_holds{false};

    std::thread reader([&] {
        READ_LOCK(counter.GetMutex());
        reader_holds = true;
        SleepFor(std::chrono::milliseconds{100});
    });
    WaitUntilSet(reader_holds);

    counter.Increment();
    reader.join();

    PrintReport("a writer waits for a reader");
    BOOST_CHECK_EQUAL(CountWaits(LockWaitKind::EXCLUSIVE), uint64_t{1});
    BOOST_CHECK_EQUAL(CountWaits(LockWaitKind::SHARED), uint64_t{0});
    BOOST_CHECK_EQUAL(counter.Get(), 1);
}

BOOST_AUTO_TEST_CASE(a_plain_mutex_is_measured_too)
{
    MonitorScope scope;
    Mutex mutex;
    std::atomic<bool> holds{false};

    std::thread holder([&] {
        LOCK(mutex);
        holds = true;
        SleepFor(std::chrono::milliseconds{100});
    });
    WaitUntilSet(holds);
    {
        LOCK(mutex);
    }
    holder.join();

    PrintReport("a Mutex waits for another thread");
    BOOST_CHECK_EQUAL(CountWaits(LockWaitKind::EXCLUSIVE), uint64_t{1});
}

BOOST_AUTO_TEST_CASE(waits_under_the_record_threshold_are_dropped)
{
    MonitorScope scope;
    LockWaitMonitor::Instance().SetRecordThreshold(std::chrono::seconds{10});
    GuardedCounter counter;
    std::atomic<bool> writer_holds{false};

    std::thread writer([&] {
        LOCK(counter.GetMutex());
        writer_holds = true;
        SleepFor(std::chrono::milliseconds{20});
    });
    WaitUntilSet(writer_holds);
    BOOST_CHECK_EQUAL(counter.Get(), 0);
    writer.join();

    BOOST_CHECK(LockWaitMonitor::Instance().Snapshot().empty());
}

#else

BOOST_AUTO_TEST_CASE(monitor_is_compiled_out)
{
    // Without DEBUG_LOCKWAIT a mutex carries nothing for the monitor
    BOOST_CHECK_EQUAL(sizeof(Mutex), sizeof(std::mutex));
    BOOST_CHECK_EQUAL(sizeof(SharedMutex), sizeof(std::shared_mutex));
    GuardedCounter counter;
    counter.Increment();
    BOOST_CHECK_EQUAL(counter.Get(), 1);
    std::cout << "\nlock wait monitor is not built in (LOCK_WAIT_MONITOR)\n" << std::flush;
}

#endif

BOOST_AUTO_TEST_CASE(shared_mutex_locks_work)
{
    GuardedCounter counter;
    counter.Increment();
    counter.Increment();
    BOOST_CHECK_EQUAL(counter.Get(), 2);

    // A second thread reads while this one holds the lock for reading
    READ_LOCK(counter.GetMutex());
    bool second_reads{false};
    std::thread other([&] {
        TRY_READ_LOCK(counter.GetMutex(), second);
        second_reads = second.owns_lock();
    });
    other.join();
    BOOST_CHECK(second_reads);
}

BOOST_AUTO_TEST_SUITE_END()
