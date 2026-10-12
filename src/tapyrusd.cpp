// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <tapyrus-config.h>

#include <nodeargsmanager.h>
#include <clientversion.h>
#include <compat.h>
#include <fs.h>
#include <init.h>
#include <nodecontext.h>
#include <noui.h>
#include <util.h>
#include <logging.h>
#include <random.h>
#include <threadnames.h>
#include <ui_interface.h>
#include <utilargs.h>
#include <utilstrencodings.h>
#include <walletmanagerinterface.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdio.h>
#include <string.h>
#include <thread>
#include <vector>

/* Introduction text for doxygen: */

/*! \mainpage Developer documentation
 *
 * \section intro_sec Introduction
 *
 * This is the developer documentation of the reference client for an experimental new digital currency called Bitcoin,
 * which enables instant payments to anyone, anywhere in the world. Bitcoin uses peer-to-peer technology to operate
 * with no central authority: managing transactions and issuing money are carried out collectively by the network.
 *
 * The software is a community-driven open source project, released under the MIT license.
 *
 * See https://github.com/bitcoin/bitcoin and https://bitcoincore.org/ for further information about the project.
 *
 * \section Navigation
 * Use the buttons <code>Namespaces</code>, <code>Classes</code> or <code>Files</code> at the top of the page to start navigating the code.
 */

//! How phase 2's reading of the parameters ended.
enum class ParametersRead : uint8_t {
    //! -help or -version was answered; the process exits with success.
    ANSWERED,
    FAILED,
    READY,
};

//! tapyrusd's part of phase 2: its command line, -help and -version, then the shared LoadConfiguration().
//! Failures go to stderr, as the debug log is not open yet.
static ParametersRead ReadParameters(NodeArgsManager& args, int argc, char* argv[])
{
    std::string error;
    if (!args.ParseParameters(argc, argv, error)) {
        fprintf(stderr, "Error parsing command line arguments: %s\n", error.c_str());
        return ParametersRead::FAILED;
    }

    // Process help and version before taking care about datadir
    if (HelpRequested(args) || args.IsArgSet("-version")) {
        std::string strUsage = PACKAGE_NAME " Daemon version " + FormatFullVersion() + "\n";
        if (args.IsArgSet("-version")) {
            strUsage += FormatParagraph(LicenseInfo());
        } else {
            strUsage += "\nUsage:  tapyrusd [options]                     Start " PACKAGE_NAME " Daemon\n";
            strUsage += "\n" + args.GetHelpMessage();
        }
        fprintf(stdout, "%s", strUsage.c_str());
        return ParametersRead::ANSWERED;
    }

    // Error out when loose non-argument tokens are encountered on command line
    for (int i = 1; i < argc; i++) {
        if (!IsSwitchChar(argv[i][0])) {
            fprintf(stderr, "Error: Command line contains unexpected token '%s', see tapyrusd -h for a list of options.\n", argv[i]);
            return ParametersRead::FAILED;
        }
    }

    if (!LoadConfiguration(args, error)) {
        fprintf(stderr, "%s\n", error.c_str());
        return ParametersRead::FAILED;
    }

    // -server defaults to true for tapyrusd but not for the GUI so do this here
    args.SoftSetBoolArg("-server", true);
    // Set this early so that parameter interaction go to console; the file opens with TakeOverDataDirectory().
    InitLogging(args);
    args.InterpretParameters();
    return ParametersRead::READY;
}

//! -daemon: forks, before any thread starts; the parent exits.
static bool Daemonize(const NodeArgsManager& args)
{
    if (!args.GetBoolArg("-daemon", false)) return true;
#if HAVE_DECL_DAEMON
#if defined(__APPLE__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
    fprintf(stdout, "Tapyrus server starting\n");

    // Daemonize
    if (daemon(1, 0)) { // don't chdir (1), do close FDs (0)
        fprintf(stderr, "Error: daemon() failed: %s\n", strerror(errno));
        return false;
    }
#if defined(__APPLE__)
#pragma GCC diagnostic pop
#endif
    return true;
#else
    fprintf(stderr, "Error: -daemon is not supported on this operating system\n");
    return false;
#endif // HAVE_DECL_DAEMON
}

//////////////////////////////////////////////////////////////////////////////
//
// Start
//
static bool AppInit(int argc, char* argv[])
{
    // Every failure prints or logs its reason and returns false; nothing reaches std::terminate.
    try {
        // Phase 1: sanity and security checks.
        if (!CheckProcess()) return false;

        // Phase 2: the parameters.
        NodeArgsManager args;
        args.RegisterOptions();
        WalletManagerInterface::RegisterOptions(args);
        switch (ReadParameters(args, argc, argv)) {
        case ParametersRead::ANSWERED: return true;
        case ParametersRead::FAILED: return false;
        case ParametersRead::READY: break;
        }
        // Holds no thread yet, so the process can still daemonize; it throws when no file descriptor is left for its pipe.
        NodeContext node;
        // The event loop below runs on this thread, so requests posted from the init thread wake it.
        node.node_shutdown.SetMainThread();

        // The rest of phase 2, before any thread starts; each step reports its own failure.
        // From the checks on, every failure takes the same way out, through Interrupt() and Shutdown().
        std::vector<unsigned char> genesis_block;
        bool ready{CheckBeforeStart(node, args, genesis_block)};
        if (ready) {
            ready = Daemonize(args);
        }
        if (ready) {
            ready = TakeOverDataDirectory(node, args);
        }

        std::atomic<bool> started{false};
        std::thread init_thread;
        if (ready) {
            // Phase 3, on the init thread, so this one stays free to answer a shutdown request.
            init_thread = std::thread([&] {
                RenameThread("tapyrusd-init");
                ThreadLifetimeLog lifetime_log("init");
                // Counts only once every step has finished, so an exception from any of them is a failure.
                bool ok{false};
                try {
                    ok = AppInitComponents(node, args, genesis_block);
                } catch (const std::exception& e) {
                    ok = false;
                    PrintExceptionContinue(&e, "AppInitComponents()");
                } catch (...) {
                    ok = false;
                    PrintExceptionContinue(nullptr, "AppInitComponents()");
                }
                started = ok;
                if (!ok) node.notifications.ReportShutdownRequested();
            });

            // Phase 4: sleeps until a shutdown request wakes it or its next timer is due.
            using Clock = std::chrono::steady_clock;
            Clock::time_point next_entropy{Clock::now() + RAND_ADD_PERIODIC_INTERVAL};
            Clock::time_point next_log_window{Clock::now() + BCLog::RATELIMIT_WINDOW};
            while (!node.node_shutdown.WaitUntil(std::min(next_entropy, next_log_window))) {
                const Clock::time_point now{Clock::now()};
                if (now >= next_entropy) {
                    RandAddPeriodic();
                    next_entropy = now + RAND_ADD_PERIODIC_INTERVAL;
                }
                if (now >= next_log_window) {
                    LogInstance().ResetRateLimiting();
                    next_log_window = now + BCLog::RATELIMIT_WINDOW;
                }
            }
        }

        // Phase 5. Joined first: the init thread may still be building components.
        if (init_thread.joinable()) init_thread.join();
        RenameThread("tapyrusd-shutoff");
        ThreadLifetimeLog lifetime_log("shutoff");
        Interrupt(node);
        Shutdown(node);
        // A node stopped by a fatal error exits with a failure, so a service manager can tell.
        return started && !node.node_shutdown.FatalErrorOccurred();
    } catch (const OptionsError& e) {
        InitError(e.what());
    } catch (const std::exception& e) {
        PrintExceptionContinue(&e, "AppInit()");
    } catch (...) {
        PrintExceptionContinue(nullptr, "AppInit()");
    }
    return false;
}

int main(int argc, char* argv[])
{
    ThreadSetInternalName("tapyrusd-main");
    SetupEnvironment();

    // Connect tapyrusd signal handlers
    noui_connect();

    return (AppInit(argc, argv) ? EXIT_SUCCESS : EXIT_FAILURE);
}
