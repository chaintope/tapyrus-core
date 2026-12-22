// Copyright (c) 2015-2016 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_REVERSELOCK_H
#define BITCOIN_REVERSELOCK_H

#include <sync.h>

#include <cassert>
#include <memory>
#include <mutex>

/**
 * An RAII-style reverse lock. Unlocks on construction and locks on destruction.
 */
template<typename Lock>
class reverse_lock
{
public:

    explicit reverse_lock(Lock& _lock) : lock(_lock) {
        _lock.unlock();
        _lock.swap(templock);
    }

    ~reverse_lock() {
        templock.lock();
        templock.swap(lock);
    }

private:
    reverse_lock(reverse_lock const&);
    reverse_lock& operator=(reverse_lock const&);

    Lock& lock;
    Lock templock;
};

/** What a TrackedReverseLock needs to take the lock back into the lock order checking; it is
 *  a base class so that it is built before the reverse_lock releases the mutex. */
template <typename Lock>
class LockOrderRecord
{
protected:
    LockOrderRecord(Lock& lock, const void* mutex, const char* name, const char* file, int line)
        : m_mutex(lock.mutex()), m_name(name), m_file(file), m_line(line)
    {
        // The mutex is passed back for the thread safety analysis, which cannot follow the lock's copy of it.
        assert(static_cast<const void*>(m_mutex) == mutex);
    }

    typename Lock::mutex_type* const m_mutex;
    const char* const m_name;
    const char* const m_file;
    const int m_line;
};

/**
 * A reverse_lock for a lock taken with LOCK or WAIT_LOCK: the lock order checking
 * also sees the mutex released, so the locks taken meanwhile are not recorded as taken
 * after it. The lock must be the last one this thread took.
 */
template <typename MutexType>
class SCOPED_LOCKABLE TrackedReverseLock : private LockOrderRecord<typename MutexUniqueLock<MutexType>::type>, public reverse_lock<typename MutexUniqueLock<MutexType>::type>
{
    using Lock = typename MutexUniqueLock<MutexType>::type;

public:
    TrackedReverseLock(Lock& lock, const MutexType& mutex, const char* name, const char* file, int line) UNLOCK_FUNCTION(mutex)
        : LockOrderRecord<Lock>(lock, std::addressof(mutex), name, file, line), reverse_lock<Lock>(lock)
    {
        LeaveCritical();
    }

    ~TrackedReverseLock() UNLOCK_FUNCTION()
    {
        EnterCritical(this->m_name, this->m_file, this->m_line, this->m_mutex);
    }
};

// clang's thread-safety analyzer is unable to deal with aliases of mutexes, so it is not
// possible to use the lock's copy of the mutex for that purpose. The original mutex is
// passed back for the analysis, and checked to be the lock's.
#define REVERSE_LOCK(g, cs) TrackedReverseLock<std::remove_reference_t<decltype(cs)>> PASTE2(revlock, __COUNTER__)(g, cs, #cs, __FILE__, __LINE__)

#endif // BITCOIN_REVERSELOCK_H
