// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_LOCKWAITMONITOR_H
#define TAPYRUS_LOCKWAITMONITOR_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

/** How a lock was asked for: by a writer (LOCK) or by a reader (READ_LOCK). */
enum class LockWaitKind : uint8_t {
    EXCLUSIVE,
    SHARED,
};

/** A place in the source that takes a lock. */
struct LockSite {
    const char* name{nullptr};
    const char* file{nullptr};
    int32_t line{0};
};

#ifdef DEBUG_LOCKWAIT

/**
 * The site of the latest acquisition of a mutex. The mutex classes derive from
 * it, so a thread that has to wait can name who most likely holds the lock. The
 * fields are read without ordering: this is a diagnostic, not a guarantee.
 */
class LockWaitTag
{
public:
    void Stamp(const LockSite& site) noexcept
    {
        m_name.store(site.name, std::memory_order_relaxed);
        m_file.store(site.file, std::memory_order_relaxed);
        m_line.store(site.line, std::memory_order_relaxed);
    }

    LockSite LastAcquirer() const noexcept
    {
        return LockSite{m_name.load(std::memory_order_relaxed), m_file.load(std::memory_order_relaxed), m_line.load(std::memory_order_relaxed)};
    }

private:
    std::atomic<const char*> m_name{nullptr};
    std::atomic<const char*> m_file{nullptr};
    std::atomic<int32_t> m_line{0};
};

/**
 * Counts and times the lock acquisitions that had to wait, per lock and
 * waiting site, and logs a warning when one waits longer than the threshold.
 * Acquisitions that get the lock at once cost one try_lock and are not
 * recorded. Its own state is guarded by a plain std::mutex, as the logger's is,
 * because it must not take part in the lock order it reports on.
 */
class LockWaitMonitor
{
public:
    /** One row of the statistics: a lock as waited for from one place. */
    struct Entry {
        LockSite waiter;
        LockWaitKind kind{LockWaitKind::EXCLUSIVE};
        //! Where the lock was last taken when the latest wait began
        LockSite holder;
        uint64_t count{0};
        std::chrono::nanoseconds total{0};
        std::chrono::nanoseconds longest{0};
    };

    static LockWaitMonitor& Instance();

    /** Notes that waiter had to wait the given time for a lock last taken at holder. */
    void Record(const LockSite& waiter, LockWaitKind kind, const LockSite& holder, std::chrono::nanoseconds waited);

    /** Waits this long or longer are logged; 100 ms at first. */
    void SetWarnThreshold(std::chrono::nanoseconds threshold);
    /** Waits shorter than this are not counted, since try_lock may fail spuriously; 1 microsecond at first. */
    void SetRecordThreshold(std::chrono::nanoseconds threshold);

    /** The rows, longest total wait first. */
    std::vector<Entry> Snapshot() const;
    /** The rows as a table for the log or the console. */
    std::string Report() const;
    /** Forgets all rows. */
    void Reset();

private:
    //! The lock's name, the waiting file and line; the same place can have different string pointers in different files
    using Key = std::tuple<std::string, std::string, int32_t, LockWaitKind>;

    mutable std::mutex m_mutex;
    std::map<Key, Entry> m_entries;
    //! When each row last logged a warning, so a busy lock does not flood the log
    std::map<Key, std::chrono::steady_clock::time_point> m_last_warning;
    std::chrono::nanoseconds m_warn_threshold{std::chrono::milliseconds{100}};
    std::chrono::nanoseconds m_record_threshold{std::chrono::microseconds{1}};
};

#else

/** Empty without DEBUG_LOCKWAIT, so a mutex is no bigger. */
class LockWaitTag
{
};

#endif // DEBUG_LOCKWAIT

#endif // TAPYRUS_LOCKWAITMONITOR_H
