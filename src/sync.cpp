// Copyright (c) 2011-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <sync.h>

#include <logging.h>
#include <utilstrencodings.h>

#include <stdio.h>

#include <map>
#include <memory>
#include <set>
#include <stdexcept>

#ifdef DEBUG_LOCKCONTENTION
void PrintLockContention(const char* pszName, const char* pszFile, int nLine)
{
    LogInfo("LOCKCONTENTION: %s waited for at %s:%d\n", pszName, pszFile, nLine);
}
#else
// Provide stub implementation when DEBUG_LOCKCONTENTION is not enabled
void PrintLockContention(const char* pszName, const char* pszFile, int nLine)
{
    // No-op when debug lock contention is disabled
}
#endif /* DEBUG_LOCKCONTENTION */

#ifdef DEBUG_LOCKORDER
//
// Early deadlock detection.
// Problem being solved:
//    Thread 1 locks A, then B, then C
//    Thread 2 locks D, then C, then A
//     --> may result in deadlock between the two threads, depending on when they run.
// Solution implemented here:
// Keep track of pairs of locks: (A before B), (A before C), etc.
// Complain if any thread tries to lock in a different order.
//

struct CLockLocation {
    CLockLocation(const char* pszName, const char* pszFile, int nLine, bool fTryIn)
    {
        mutexName = pszName;
        sourceFile = pszFile;
        sourceLine = nLine;
        fTry = fTryIn;
    }

    std::string ToString() const
    {
        return mutexName + "  " + sourceFile + ":" + itostr(sourceLine) + (fTry ? " (TRY)" : "");
    }

private:
    bool fTry;
    std::string mutexName;
    std::string sourceFile;
    int sourceLine;
};

typedef std::vector<std::pair<void*, CLockLocation> > LockStack;
typedef std::map<std::pair<void*, void*>, LockStack> LockOrders;
typedef std::set<std::pair<void*, void*> > InvLockOrders;

struct LockData {
    LockOrders lockorders;
    InvLockOrders invlockorders;
    std::mutex dd_mutex;
};

LockData& GetLockData() {
    // This approach guarantees that the object is not destroyed until after its last use.
    // The operating system automatically reclaims all the memory in a program's heap when that program exits.
    static LockData& lock_data = *new LockData();
    return lock_data;
}

static thread_local LockStack g_lockstack;

static void potential_deadlock_detected(const std::pair<void*, void*>& mismatch, const LockStack& s1, const LockStack& s2, const CLockLocation& locklocation)
{
    LogError("POTENTIAL DEADLOCK DETECTED\n");
    LogError("Previous lock order was:\n");
    for (const std::pair<void*, CLockLocation> & i : s2) {
        std::string prefix;
        if (i.first == mismatch.first) prefix += " (1)";
        if (i.first == mismatch.second) prefix += " (2)";
        LogError("%s %s\n", prefix, i.second.ToString());
    }
    LogError("Current lock order is:\n");
    for (const std::pair<void*, CLockLocation> & i : s1) {
        std::string prefix;
        if (i.first == mismatch.first) prefix += " (1)";
        if (i.first == mismatch.second) prefix += " (2)";
        LogError("%s %s\n", prefix, i.second.ToString());
    }
    if (g_debug_lockorder_abort) {
        fprintf(stderr, "Assertion failed: detected inconsistent lock order when taking %s, details in debug log.\n", locklocation.ToString().c_str());
        abort();
    }
    throw std::logic_error("potential deadlock detected");
}

[[noreturn]] static void double_lock_detected(void* mutex, const LockStack& lock_stack, const CLockLocation& locklocation)
{
    LogError("DOUBLE LOCK DETECTED\n");
    LogError("Lock order:\n");
    for (const std::pair<void*, CLockLocation>& i : lock_stack) {
        LogError("%s %s\n", i.first == mutex ? " (*)" : "", i.second.ToString());
    }
    if (g_debug_lockorder_abort) {
        fprintf(stderr, "Assertion failed: detected double lock when taking %s, details in debug log.\n", locklocation.ToString().c_str());
        abort();
    }
    throw std::logic_error("double lock detected");
}

static void push_lock(void* c, const CLockLocation& locklocation, bool fRecursive)
{
    LockData& lockdata = GetLockData();
    std::lock_guard<std::mutex> lock(lockdata.dd_mutex);

    g_lockstack.push_back(std::make_pair(c, locklocation));

    // The entry just pushed is the last one; the loop looks at the locks the thread held before it.
    for (uint64_t j = 0; j + 1 < g_lockstack.size(); ++j) {
        const std::pair<void*, CLockLocation>& i = g_lockstack[j];
        if (i.first == c) {
            if (fRecursive) {
                break;
            }
            // Locking the same non-recursive mutex twice from one thread is undefined behaviour.
            const LockStack lock_stack_copy = g_lockstack;
            g_lockstack.pop_back();
            double_lock_detected(c, lock_stack_copy, locklocation);
        }

        std::pair<void*, void*> p1 = std::make_pair(i.first, c);
        if (lockdata.lockorders.count(p1))
            continue;
        lockdata.lockorders[p1] = g_lockstack;

        std::pair<void*, void*> p2 = std::make_pair(c, i.first);
        lockdata.invlockorders.insert(p2);
        if (lockdata.lockorders.count(p2)) {
            // The lock is not taken, so the thread's stack must not keep it when the report throws.
            g_lockstack.pop_back();
            potential_deadlock_detected(p1, lockdata.lockorders[p2], lockdata.lockorders[p1], locklocation);
        }
    }
}

static void pop_lock()
{
    g_lockstack.pop_back();
}

void EnterCriticalInternal(const char* pszName, const char* pszFile, int nLine, void* cs, bool fRecursive, bool fTry)
{
    push_lock(cs, CLockLocation(pszName, pszFile, nLine, fTry), fRecursive);
}

void LeaveCritical()
{
    pop_lock();
}

std::string LocksHeld()
{
    std::string result;
    for (const std::pair<void*, CLockLocation>& i : g_lockstack)
        result += i.second.ToString() + std::string("\n");
    return result;
}

template <typename MutexType>
void AssertLockHeldInternal(const char* pszName, const char* pszFile, int nLine, MutexType* cs)
{
    for (const std::pair<void*, CLockLocation>& i : g_lockstack)
        if (i.first == (void*)cs)
            return;
    fprintf(stderr, "Assertion failed: lock %s not held in %s:%i; locks held:\n%s", pszName, pszFile, nLine, LocksHeld().c_str());
    abort();
}

template <typename MutexType>
void AssertLockNotHeldInternal(const char* pszName, const char* pszFile, int nLine, MutexType* cs)
{
    for (const std::pair<void*, CLockLocation>& i : g_lockstack) {
        if (i.first == (void*)cs) {
            fprintf(stderr, "Assertion failed: lock %s held in %s:%i; locks held:\n%s", pszName, pszFile, nLine, LocksHeld().c_str());
            abort();
        }
    }
}


#ifdef DEBUG_LOCKORDER
// Explicit instantiations for the actual types we use
// These are the typedef names from sync.h and will work across all standard library implementations
template void AssertLockHeldInternal<RecursiveMutex>(const char*, const char*, int, RecursiveMutex*);
template void AssertLockHeldInternal<Mutex>(const char*, const char*, int, Mutex*);
template void AssertLockHeldInternal<GlobalMutex>(const char*, const char*, int, GlobalMutex*);
template void AssertLockNotHeldInternal<RecursiveMutex>(const char*, const char*, int, RecursiveMutex*);
template void AssertLockNotHeldInternal<Mutex>(const char*, const char*, int, Mutex*);
template void AssertLockNotHeldInternal<GlobalMutex>(const char*, const char*, int, GlobalMutex*);
#endif

void DeleteLock(void* cs)
{
    LockData& lockdata = GetLockData();
    std::lock_guard<std::mutex> lock(lockdata.dd_mutex);
    std::pair<void*, void*> item = std::make_pair(cs, nullptr);
    LockOrders::iterator it = lockdata.lockorders.lower_bound(item);
    while (it != lockdata.lockorders.end() && it->first.first == cs) {
        std::pair<void*, void*> invitem = std::make_pair(it->first.second, it->first.first);
        lockdata.invlockorders.erase(invitem);
        lockdata.lockorders.erase(it++);
    }
    InvLockOrders::iterator invit = lockdata.invlockorders.lower_bound(item);
    while (invit != lockdata.invlockorders.end() && invit->first == cs) {
        std::pair<void*, void*> invinvitem = std::make_pair(invit->second, invit->first);
        lockdata.lockorders.erase(invinvitem);
        lockdata.invlockorders.erase(invit++);
    }
}

bool LockStackEmpty()
{
    return g_lockstack.empty();
}

bool g_debug_lockorder_abort = true;

#endif /* DEBUG_LOCKORDER */


