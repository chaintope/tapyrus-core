// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2018-2021 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

/**
 * Server/client environment: argument handling, config file parsing,
 * thread wrappers, startup time
 */
#ifndef BITCOIN_UTIL_H
#define BITCOIN_UTIL_H

#include <tapyrus-config.h>

#include <compat.h>
#include <fs.h>
#include <logging.h>
#include <sync.h>
#include <tinyformat.h>
#include <utiltime.h>
#include <utilmemory.h>
#include <tapyrusmodes.h>

#include <atomic>
#include <exception>
#include <map>
#include <set>
#include <stdint.h>
#include <string>
#include <unordered_set>
#include <vector>

#include <boost/signals2/signal.hpp>

// Application startup time (used for uptime calculation)
int64_t GetStartupTime();

/** Signals for translation. */
class CTranslationInterface
{
public:
    /** Translate a message to the native language of the user. */
    boost::signals2::signal<std::string (const char* psz)> Translate;
};

extern CTranslationInterface translationInterface;


/**
 * Translation function: Call Translate signal on UI interface, which returns a boost::optional result.
 * If no translation slot is registered, nothing is returned, and simply return the input.
 */
inline std::string _(const char* psz)
{
    boost::optional<std::string> rv = translationInterface.Translate(psz);
    return rv ? (*rv) : psz;
}

void SetupEnvironment();
bool SetupNetworking();

/**
 * error()'s format string plus the caller's location, so each call site is rate limited on its own.
 * The location comes from the builtins, which are evaluated where the default arguments are used, as in
 * SourceLocation, not from std::source_location, which Apple clang 15 evaluates at the declaration and
 * some macOS toolchains do not have.
 */
struct ErrorFormat {
    const char* fmt;
    SourceLocation loc;
    ErrorFormat(const char* fmt_in, const char* func = __builtin_FUNCTION(), const char* file = __builtin_FILE(), std::uint_least32_t line = __builtin_LINE())
        : fmt(fmt_in), loc(func, file, line) {}
};

/** Log an error and return false. */
template<typename... Args>
bool error(ErrorFormat format, const Args&... args)
{
    LogPrintFormatInternal(format.loc, BCLog::ALL, BCLog::Level::Error, /*should_ratelimit=*/true, format.fmt, args...);
    return false;
}

void PrintExceptionContinue(const std::exception *pex, std::string_view thread_name);
bool FileCommit(FILE *file);
bool TruncateFile(FILE *file, uint64_t length);
int RaiseFileDescriptorLimit(int nMinFD);
void AllocateFileRange(FILE *file, uint64_t offset, unsigned int length);
bool RenameOver(fs::path src, fs::path dest);

enum class LockResult {
 Success,
 ErrorWrite,
 ErrorLock,
};
// Define operator<< for LockResult
std::ostream& operator<<(std::ostream& os, const LockResult& result);

LockResult LockDirectory(const fs::path& directory, const fs::path& lockfile_name, bool probe_only=false);

/** Release all directory locks. This is used for unit testing only, at runtime
 * the global destructor will take care of the locks.
 */
void ReleaseDirectoryLocks();

bool TryCreateDirectories(const fs::path& p);
#ifndef WIN32
void CreatePidFile(const fs::path &path, pid_t pid);
#endif
void runCommand(const std::string& strCommand);

/**
 * Return the number of cores available on the current system.
 * @note This does count virtual cores, such as those provided by HyperThreading.
 */
int GetNumCores();

void RenameThread(const std::string& name);

/**
 * .. and a wrapper that just calls func once
 */
void TraceThread(std::string name,  std::function<void()> func);

/** Logs "<name> thread start" when created and "<name> thread exit" when destroyed, as TraceThread does. */
class ThreadLifetimeLog
{
    const std::string m_name;

public:
    explicit ThreadLifetimeLog(const std::string& name) : m_name(name) { LogInfo("%s thread start\n", m_name); }
    ~ThreadLifetimeLog() { LogInfo("%s thread exit\n", m_name); }
};

/**
 * On platforms that support it, tell the kernel the calling thread is
 * CPU-intensive and non-interactive. See SCHED_BATCH in sched(7) for details.
 *
 * @return The return value of sched_setschedule(), or 1 on systems without
 * sched_setschedule().
 */
int ScheduleBatchPriority(void);

namespace util {

//! Simplification of std insertion
template <typename Tdst, typename Tsrc>
inline void insert(Tdst& dst, const Tsrc& src) {
    dst.insert(dst.begin(), src.begin(), src.end());
}
template <typename TsetT, typename Tsrc>
inline void insert(std::set<TsetT>& dst, const Tsrc& src) {
    dst.insert(src.begin(), src.end());
}

} // namespace util

#endif // BITCOIN_UTIL_H
