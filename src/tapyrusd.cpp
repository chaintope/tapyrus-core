// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2020 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <tapyrus-config.h>

#include <nodeargsmanager.h>
#include <federationparams.h>
#include <filesystempaths.h>
#include <clientversion.h>
#include <compat.h>
#include <fs.h>
#include <init.h>
#include <nodecontext.h>
#include <noui.h>
#include <util.h>
#include <httpserver.h>
#include <httprpc.h>
#include <logging.h>
#include <random.h>
#include <threadnames.h>
#include <ui_interface.h>
#include <utilargs.h>
#include <utilstrencodings.h>
#include <walletmanagerinterface.h>

#include <algorithm>
#include <chrono>
#include <stdio.h>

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

//! Reads the configuration and starts the node. False when it cannot, after the reason has gone to stderr or the log.
static bool StartNode(NodeContext& node, NodeArgsManager& args, int argc, char* argv[])
{
    std::string error;
    if (args.GetDataDirBase().empty())
    {
        fprintf(stderr, "Error: Specified data directory \"%s\" does not exist.\n", args.GetArg("-datadir", "").c_str());
        return false;
    }
    if (!args.ReadConfigFiles(error, true)) {
        fprintf(stderr, "Error reading configuration file: %s\n", error.c_str());
        return false;
    }
    // Check for -dev and -networkid (Params() and FederationParams() calls are only valid after this clause)
    if (!args.SelectNetwork(error)) {
        fprintf(stderr, "Error: %s\n", error.c_str());
        return false;
    }
    FederationParams().Paths().CreateDirectories();

    // Error out when loose non-argument tokens are encountered on command line
    for (int i = 1; i < argc; i++) {
        if (!IsSwitchChar(argv[i][0])) {
            fprintf(stderr, "Error: Command line contains unexpected token '%s', see tapyrusd -h for a list of options.\n", argv[i]);
            return false;
        }
    }

    // -server defaults to true for tapyrusd but not for the GUI so do this here
    args.SoftSetBoolArg("-server", true);
    // Set this early so that parameter interactions go to console
    InitLogging(args);
    args.InterpretParameters();
    if (!AppInitBasicSetup(node, args))
    {
        // InitError will have been called with detailed error, which ends up on console
        return false;
    }
    if (!AppInitParameterInteraction(node, args))
    {
        // InitError will have been called with detailed error, which ends up on console
        return false;
    }
    if (!AppInitSanityChecks())
    {
        // InitError will have been called with detailed error, which ends up on console
        return false;
    }
    if (args.GetBoolArg("-daemon", false))
    {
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
#else
        fprintf(stderr, "Error: -daemon is not supported on this operating system\n");
        return false;
#endif // HAVE_DECL_DAEMON
    }
    // Lock data directory after daemonization
    if (!AppInitLockDataDirectory())
    {
        // If locking the data directory failed, exit immediately
        return false;
    }

    return AppInitMain(node, args);
}

//////////////////////////////////////////////////////////////////////////////
//
// Start
//
static bool AppInit(int argc, char* argv[])
{
    // Every failure prints or logs its reason and returns false; nothing reaches std::terminate.
    try {
        //
        // Parameters
        //
        // If Qt is used, parameters/tapyrus.conf are parsed in qt/tapyrus.cpp's main()
        std::string error;
        NodeArgsManager args;
        args.RegisterOptions();
        WalletManagerInterface::RegisterOptions(args);

        if (!args.ParseParameters(argc, argv, error)) {
            fprintf(stderr, "Error parsing command line arguments: %s\n", error.c_str());
            return false;
        }

        // Process help and version before taking care about datadir
        if (HelpRequested(args) || args.IsArgSet("-version")) {
            std::string strUsage = PACKAGE_NAME " Daemon version " + FormatFullVersion() + "\n";

            if (args.IsArgSet("-version"))
            {
                strUsage += FormatParagraph(LicenseInfo());
            }
            else
            {
                strUsage += "\nUsage:  tapyrusd [options]                     Start " PACKAGE_NAME " Daemon\n";
                strUsage += "\n" + args.GetHelpMessage();
            }

            fprintf(stdout, "%s", strUsage.c_str());
            return true;
        }

        NodeContext node;

        // From here on every failure takes the same way out: Interrupt() and Shutdown(), which handle a node stopped at any step.
        bool started{false};
        try {
            started = StartNode(node, args, argc, argv);
        } catch (const OptionsError& e) {
            InitError(e.what());
        } catch (const std::exception& e) {
            PrintExceptionContinue(&e, "AppInit()");
        } catch (...) {
            PrintExceptionContinue(nullptr, "AppInit()");
        }

        if (started) {
            // The main thread sleeps until a shutdown is requested, which wakes it at once, or until its next timer is due.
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
        Interrupt(node);
        Shutdown(node);
        // A node stopped by a fatal error exits with a failure, so a service manager can tell.
        return started && !node.node_shutdown.FatalErrorOccurred();
    } catch (const std::exception& e) {
        PrintExceptionContinue(&e, "AppInit()");
    } catch (...) {
        PrintExceptionContinue(nullptr, "AppInit()");
    }
    return false;
}

int main(int argc, char* argv[])
{
    ThreadSetInternalName("init");
    SetupEnvironment();

    // Connect tapyrusd signal handlers
    noui_connect();

    return (AppInit(argc, argv) ? EXIT_SUCCESS : EXIT_FAILURE);
}
