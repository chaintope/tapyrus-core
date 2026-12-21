// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2021 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <util.h>

#include <stdexcept>
#include <string_view>

#ifdef HAVE_MALLOPT_ARENA_MAX
#include <malloc.h>
#endif

// Application startup time (used for uptime calculation)
const int64_t nStartupTime = GetTime();


CTranslationInterface translationInterface;

// The lines of the message end with line_end, so the log can have the whole message on one line.
static std::string FormatException(const std::exception* pex, std::string_view thread_name, std::string_view line_end)
{
#ifdef WIN32
    char module[MAX_PATH] = "";
    GetModuleFileNameA(nullptr, module, sizeof(module));
#else
    std::string module = "tapyrus";
#endif
    if (pex)
        return strprintf(
            "EXCEPTION: %s%s%s%s%s in %s%s", typeid(*pex).name(), line_end, pex->what(), line_end, module, thread_name, line_end);
    else
        return strprintf(
            "UNKNOWN EXCEPTION%s%s in %s%s", line_end, module, thread_name, line_end);
}

void PrintExceptionContinue(const std::exception* pex, std::string_view thread_name)
{
    LogError("%s\n", FormatException(pex, thread_name, "; "));
    fprintf(stderr, "\n\n************************\n%s\n", FormatException(pex, thread_name, "       \n").c_str());
}

void runCommand(const std::string& strCommand)
{
    if (strCommand.empty()) return;
    int nErr = ::system(strCommand.c_str());
    if (nErr)
        LogWarning("runCommand error: system(%s) returned %d\n", strCommand, nErr);
}

void SetupEnvironment()
{
#ifdef HAVE_MALLOPT_ARENA_MAX
    // glibc-specific: On 32-bit systems set the number of arenas to 1.
    // By default, since glibc 2.10, the C library will create up to two heap
    // arenas per core. This is known to cause excessive virtual address space
    // usage in our usage. Work around it by setting the maximum number of
    // arenas to 1.
    if (sizeof(void*) == 4) {
        mallopt(M_ARENA_MAX, 1);
    }
#endif
    // On most POSIX systems (e.g. Linux, but not BSD) the environment's locale
    // may be invalid, in which case the "C" locale is used as fallback.
#if !defined(WIN32) && !defined(__APPLE__) && !defined(__FreeBSD__) && !defined(__OpenBSD__)
    try {
        std::locale(""); // Raises a runtime error if current locale is invalid
    } catch (const std::runtime_error&) {
        setenv("LC_ALL", "C", 1);
    }
#endif
}

bool SetupNetworking()
{
#ifdef WIN32
    // Initialize Windows Sockets
    WSADATA wsadata;
    int ret = WSAStartup(MAKEWORD(2,2), &wsadata);
    if (ret != NO_ERROR || LOBYTE(wsadata.wVersion ) != 2 || HIBYTE(wsadata.wVersion) != 2)
        return false;
#endif
    return true;
}

// Obtain the application startup time (used for uptime calculation)
int64_t GetStartupTime()
{
    return nStartupTime;
}
