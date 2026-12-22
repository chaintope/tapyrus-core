// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_SYNC_H
#define BITCOIN_SYNC_H

#include <lockwaitmonitor.h>
#include <threadsafety.h>

#include <chrono>
#include <condition_variable>
#include <shared_mutex>
#include <thread>
#include <type_traits>
#include <mutex>


////////////////////////////////////////////////
//                                            //
// THE SIMPLE DEFINITION, EXCLUDING DEBUG CODE //
//                                            //
////////////////////////////////////////////////

/*
Mutex mutex;
    std::recursive_mutex mutex;

LOCK(mutex);
    std::unique_lock<std::recursive_mutex> criticalblock(mutex);

LOCK2(mutex1, mutex2);
    std::unique_lock<std::recursive_mutex> criticalblock1(mutex1);
    std::unique_lock<std::recursive_mutex> criticalblock2(mutex2);

TRY_LOCK(mutex, name);
    std::unique_lock<std::recursive_mutex> name(mutex, std::try_to_lock_t);
 */

///////////////////////////////
//                           //
// THE ACTUAL IMPLEMENTATION //
//                           //
///////////////////////////////

#ifdef DEBUG_LOCKORDER
/** Records the lock order of a lock this thread is about to take; fRecursive tells whether the mutex may be locked again by the thread that holds it. */
void EnterCriticalInternal(const char* pszName, const char* pszFile, int nLine, void* cs, bool fRecursive, bool fTry);
template <typename MutexType>
void EnterCritical(const char* pszName, const char* pszFile, int nLine, MutexType* cs, bool fTry = false)
{
    EnterCriticalInternal(pszName, pszFile, nLine, (void*)cs, std::is_base_of_v<std::recursive_mutex, MutexType>, fTry);
}
void LeaveCritical();
void CheckLastCritical(void* cs, std::string& lockname, const char* guardname, const char* file, int line);
std::string LocksHeld();
template <typename MutexType>
void AssertLockHeldInternal(const char* pszName, const char* pszFile, int nLine, MutexType* cs) ASSERT_EXCLUSIVE_LOCK(cs);
template <typename MutexType>
void AssertLockNotHeldInternal(const char* pszName, const char* pszFile, int nLine, MutexType* cs) LOCKS_EXCLUDED(cs);
void DeleteLock(void* cs);
/** Whether the calling thread holds no lock the lock order checking knows of */
bool LockStackEmpty();

/**
 * Call abort() if a potential lock order deadlock bug is detected, instead of
 * just logging information and throwing a logic_error. Defaults to true, and
 * set to false in DEBUG_LOCKORDER unit tests.
 */
extern bool g_debug_lockorder_abort;
#else
template <typename MutexType>
void inline EnterCritical(const char* pszName, const char* pszFile, int nLine, MutexType* cs, bool fTry = false) {}
void inline LeaveCritical() {}
void inline CheckLastCritical(void* cs, std::string& lockname, const char* guardname, const char* file, int line) {}
template <typename MutexType>
void inline AssertLockHeldInternal(const char* pszName, const char* pszFile, int nLine, MutexType* cs) ASSERT_EXCLUSIVE_LOCK(cs) {}
template <typename MutexType>
void inline AssertLockNotHeldInternal(const char* pszName, const char* pszFile, int nLine, MutexType* cs) LOCKS_EXCLUDED(cs) {}
void inline DeleteLock(void* cs) {}
bool inline LockStackEmpty() { return true; }
#endif
#define AssertLockHeld(cs) AssertLockHeldInternal(#cs, __FILE__, __LINE__, &cs)
#define AssertLockNotHeld(cs) AssertLockNotHeldInternal(#cs, __FILE__, __LINE__, &cs)

/**
 * Template mixin that adds -Wthread-safety locking annotations and lock order
 * checking to a subset of the mutex API.
 */
template <typename PARENT>
class LOCKABLE AnnotatedMixin : public PARENT, public LockWaitTag
{
public:
    ~AnnotatedMixin() {
        DeleteLock((void*)this);
    }

    void lock() EXCLUSIVE_LOCK_FUNCTION()
    {
        PARENT::lock();
    }

    void unlock() UNLOCK_FUNCTION()
    {
        PARENT::unlock();
    }

    bool try_lock() EXCLUSIVE_TRYLOCK_FUNCTION(true)
    {
        return PARENT::try_lock();
    }

    using UniqueLock = std::unique_lock<PARENT>;

#ifdef __clang__
    //! For negative capabilities in the Clang Thread Safety Analysis.
    //! A negative requirement uses the EXCLUSIVE_LOCKS_REQUIRED attribute, in conjunction
    //! with the ! operator, to indicate that a mutex should not be held.
    const AnnotatedMixin& operator!() const { return *this; }
#endif // __clang__
};


/**
 * Wrapped mutex: supports recursive locking, but no waiting
 * TODO: We should move away from using the recursive lock by default.
 */
using RecursiveMutex = AnnotatedMixin<std::recursive_mutex>;

/** Wrapped mutex: supports waiting but not recursive locking */
using Mutex = AnnotatedMixin<std::mutex>;

/** Different type to mark a Mutex at global scope
 *
 * Thread safety analysis can't handle negative assertions about mutexes
 * with global scope well, so mark them with a separate type, and
 * eventually move all the mutexes into classes so they are not globally
 * visible.
 *
 * See: https://github.com/bitcoin/bitcoin/pull/20272#issuecomment-720755781
 */
class GlobalMutex : public Mutex { };

/**
 * Template mixin that adds the reader side of the thread-safety annotations to
 * a mutex with a shared mode. Writers lock it as any AnnotatedMixin (LOCK);
 * readers use READ_LOCK, so the analysis lets them read what is GUARDED_BY the
 * mutex but not write it.
 */
template <typename PARENT>
class LOCKABLE AnnotatedSharedMixin : public AnnotatedMixin<PARENT>
{
public:
    void lock_shared() SHARED_LOCK_FUNCTION()
    {
        PARENT::lock_shared();
    }

    void unlock_shared() SHARED_UNLOCK_FUNCTION()
    {
        PARENT::unlock_shared();
    }

    bool try_lock_shared() SHARED_TRYLOCK_FUNCTION(true)
    {
        return PARENT::try_lock_shared();
    }
};

/** Wrapped reader-writer mutex: many readers or one writer; no recursive locking, no upgrading a read lock */
using SharedMutex = AnnotatedSharedMixin<std::shared_mutex>;

/** Just a typedef for std::condition_variable, can be wrapped later if desired */
typedef std::condition_variable CConditionVariable;

/** Just a typedef for std::unique_lock, can be wrapped later if desired */
typedef std::unique_lock<std::mutex> WaitableLock;

/** A lock on a Mutex that condition variables can wait on and the thread-safety
 *  analysis can see, so members GUARDED_BY the Mutex can be read under it, as
 *  Core's UniqueLock. */
class SCOPED_LOCKABLE UniqueLock : public std::unique_lock<std::mutex>
{
public:
    explicit UniqueLock(Mutex& mutexIn) EXCLUSIVE_LOCK_FUNCTION(mutexIn) : std::unique_lock<std::mutex>(mutexIn) {}
    ~UniqueLock() UNLOCK_FUNCTION() {}
};

#ifdef DEBUG_LOCKCONTENTION
void PrintLockContention(const char* pszName, const char* pszFile, int nLine);
#endif

#ifdef DEBUG_LOCKWAIT
/** The tag of the mutex a deferred lock is for, or null for a mutex that carries none. */
template <typename MutexType, typename LockType>
LockWaitTag* TagOf(LockType& lock)
{
    if constexpr (std::is_base_of_v<LockWaitTag, MutexType>) {
        // The lock may hold the mutex's std parent (Mutex's UniqueLock is a std::unique_lock<std::mutex>)
        return static_cast<MutexType*>(lock.mutex());
    } else {
        return nullptr;
    }
}

/**
 * Locks a deferred unique or shared lock, timing the wait when it has to block.
 * The mutex remembers the site, so a later waiter can name it.
 */
template <typename MutexType, typename LockType>
void AcquireMeasured(LockType& lock, LockWaitKind kind, const char* name, const char* file, int line)
{
    LockWaitTag* tag = TagOf<MutexType>(lock);
    const LockSite site{name, file, static_cast<int32_t>(line)};
    if (lock.try_lock()) {
        if (tag != nullptr) tag->Stamp(site);
        return;
    }
    const LockSite holder = tag != nullptr ? tag->LastAcquirer() : LockSite{};
    const auto start = std::chrono::steady_clock::now();
    lock.lock();
    const auto waited = std::chrono::steady_clock::now() - start;
    LockWaitMonitor::Instance().Record(site, kind, holder, std::chrono::duration_cast<std::chrono::nanoseconds>(waited));
    if (tag != nullptr) tag->Stamp(site);
}

template <typename MutexType, typename LockType>
void StampAcquired(LockType& lock, const char* name, const char* file, int line)
{
    LockWaitTag* tag = TagOf<MutexType>(lock);
    if (tag != nullptr && lock.owns_lock()) tag->Stamp(LockSite{name, file, static_cast<int32_t>(line)});
}
#endif

/** The lock type of a mutex: its own UniqueLock, or std::unique_lock for a mutex that is not wrapped. */
template <typename MutexType, typename = void>
struct MutexUniqueLock {
    using type = std::unique_lock<MutexType>;
};
template <typename MutexType>
struct MutexUniqueLock<MutexType, std::void_t<typename MutexType::UniqueLock>> {
    using type = typename MutexType::UniqueLock;
};

/** Wrapper around std::unique_lock style lock for Mutex. */
template <typename MutexType, typename Base = typename MutexUniqueLock<MutexType>::type>
class SCOPED_LOCKABLE CCriticalBlock : public Base
{
private:
    void Enter(const char* pszName, const char* pszFile, int nLine)
    {
        EnterCritical(pszName, pszFile, nLine, Base::mutex());
#if defined(DEBUG_LOCKWAIT)
        AcquireMeasured<MutexType>(static_cast<Base&>(*this), LockWaitKind::EXCLUSIVE, pszName, pszFile, nLine);
#elif defined(DEBUG_LOCKCONTENTION)
        if (!Base::try_lock()) {
            PrintLockContention(pszName, pszFile, nLine);
            Base::lock();
        }
#else
        Base::lock();
#endif
    }

    bool TryEnter(const char* pszName, const char* pszFile, int nLine)
    {
        EnterCritical(pszName, pszFile, nLine, Base::mutex(), true);
        if (!Base::try_lock())
            LeaveCritical();
#ifdef DEBUG_LOCKWAIT
        StampAcquired<MutexType>(static_cast<Base&>(*this), pszName, pszFile, nLine);
#endif
        return Base::owns_lock();
    }

public:
    CCriticalBlock(MutexType& mutexIn, const char* pszName, const char* pszFile, int nLine, bool fTry = false) EXCLUSIVE_LOCK_FUNCTION(mutexIn) : Base(mutexIn, std::defer_lock)
    {
        if (fTry)
            TryEnter(pszName, pszFile, nLine);
        else
            Enter(pszName, pszFile, nLine);
    }

    CCriticalBlock(MutexType* pmutexIn, const char* pszName, const char* pszFile, int nLine, bool fTry = false) EXCLUSIVE_LOCK_FUNCTION(pmutexIn)
    {
        if (!pmutexIn) return;

        *static_cast<Base*>(this) = Base(*pmutexIn, std::defer_lock);
        if (fTry)
            TryEnter(pszName, pszFile, nLine);
        else
            Enter(pszName, pszFile, nLine);
    }

    ~CCriticalBlock() UNLOCK_FUNCTION()
    {
        if (Base::owns_lock())
            LeaveCritical();
    }

    operator bool()
    {
        return Base::owns_lock();
    }
};

/**
 * A reader's lock on a SharedMutex (std::shared_lock style), taken with
 * READ_LOCK. Lock order checking sees it as any other acquisition.
 */
template <typename MutexType>
class SCOPED_LOCKABLE CSharedCriticalBlock : public std::shared_lock<MutexType>
{
private:
    using Base = std::shared_lock<MutexType>;

    void Enter(const char* pszName, const char* pszFile, int nLine)
    {
        EnterCritical(pszName, pszFile, nLine, Base::mutex());
#ifdef DEBUG_LOCKWAIT
        AcquireMeasured<MutexType>(static_cast<Base&>(*this), LockWaitKind::SHARED, pszName, pszFile, nLine);
#else
        Base::lock();
#endif
    }

    bool TryEnter(const char* pszName, const char* pszFile, int nLine)
    {
        EnterCritical(pszName, pszFile, nLine, Base::mutex(), true);
        if (!Base::try_lock())
            LeaveCritical();
#ifdef DEBUG_LOCKWAIT
        StampAcquired<MutexType>(static_cast<Base&>(*this), pszName, pszFile, nLine);
#endif
        return Base::owns_lock();
    }

public:
    CSharedCriticalBlock(MutexType& mutexIn, const char* pszName, const char* pszFile, int nLine, bool fTry = false) SHARED_LOCK_FUNCTION(mutexIn) : Base(mutexIn, std::defer_lock)
    {
        if (fTry)
            TryEnter(pszName, pszFile, nLine);
        else
            Enter(pszName, pszFile, nLine);
    }

    ~CSharedCriticalBlock() UNLOCK_FUNCTION()
    {
        if (Base::owns_lock())
            LeaveCritical();
    }

    operator bool()
    {
        return Base::owns_lock();
    }
};

template <typename MutexArg>
using DebugLock = CCriticalBlock<typename std::remove_reference<typename std::remove_pointer<MutexArg>::type>::type>;

#define PASTE(x, y) x ## y
#define PASTE2(x, y) PASTE(x, y)

#define LOCK(cs) DebugLock<decltype(cs)> PASTE2(criticalblock, __COUNTER__)(cs, #cs, __FILE__, __LINE__)
#define LOCK2(cs1, cs2)                                                     \
    DebugLock<decltype(cs1)> criticalblock1(cs1, #cs1, __FILE__, __LINE__); \
    DebugLock<decltype(cs2)> criticalblock2(cs2, #cs2, __FILE__, __LINE__)
#define TRY_LOCK(cs, name) DebugLock<decltype(cs)> name(cs, #cs, __FILE__, __LINE__, true)
#define WAIT_LOCK(cs, name) DebugLock<decltype(cs)> name(cs, #cs, __FILE__, __LINE__)
/** Locks a SharedMutex for reading until the end of the scope */
#define READ_LOCK(cs) CSharedCriticalBlock<std::remove_reference_t<std::remove_pointer_t<decltype(cs)>>> PASTE2(readblock, __COUNTER__)(cs, #cs, __FILE__, __LINE__)
#define TRY_READ_LOCK(cs, name) CSharedCriticalBlock<std::remove_reference_t<std::remove_pointer_t<decltype(cs)>>> name(cs, #cs, __FILE__, __LINE__, true)

class CSemaphore
{
private:
    std::condition_variable condition;
    std::mutex mutex;
    int value;

public:
    explicit CSemaphore(int init) : value(init) {}

    void wait()
    {
        std::unique_lock<std::mutex> lock(mutex);
        condition.wait(lock, [&]() { return value >= 1; });
        value--;
    }

    bool try_wait()
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (value < 1)
            return false;
        value--;
        return true;
    }

    void post()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            value++;
        }
        condition.notify_one();
    }
};

/** RAII-style semaphore lock */
class CSemaphoreGrant
{
private:
    CSemaphore* sem;
    bool fHaveGrant;

public:
    void Acquire()
    {
        if (fHaveGrant)
            return;
        sem->wait();
        fHaveGrant = true;
    }

    void Release()
    {
        if (!fHaveGrant)
            return;
        sem->post();
        fHaveGrant = false;
    }

    bool TryAcquire()
    {
        if (!fHaveGrant && sem->try_wait())
            fHaveGrant = true;
        return fHaveGrant;
    }

    void MoveTo(CSemaphoreGrant& grant)
    {
        grant.Release();
        grant.sem = sem;
        grant.fHaveGrant = fHaveGrant;
        fHaveGrant = false;
    }

    CSemaphoreGrant() : sem(nullptr), fHaveGrant(false) {}

    explicit CSemaphoreGrant(CSemaphore& sema, bool fTry = false) : sem(&sema), fHaveGrant(false)
    {
        if (fTry)
            TryAcquire();
        else
            Acquire();
    }

    ~CSemaphoreGrant()
    {
        Release();
    }

    operator bool() const
    {
        return fHaveGrant;
    }
};

#endif // BITCOIN_SYNC_H
