#!/usr/bin/env python3
# Copyright (c) 2014-2018 The Bitcoin Core developers
# Copyright (c) 2019 Chaintope Inc.
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Run regression test suite.

This module calls down into individual test cases via subprocess. It will
forward all unrecognized arguments onto the individual test scripts.

Functional tests are disabled on Windows by default. Use --force to run them anyway.

For a description of arguments recognized by test scripts, see
`test/functional/test_framework/test_framework.py:BitcoinTestFramework.main`.

"""

import argparse
from collections import deque
import configparser
import datetime
import os
import time
import shutil
import signal
import sys
import subprocess
import tempfile
import re
import logging

from combine_logs import read_logs
from test_framework.timeout_config import TAPYRUSD_PROC_TIMEOUT, TOTAL_TEST_DURATION

# Formatting. Default colors to empty strings.
BOLD, BLUE, RED, GREY, YELLOW = ("", ""), ("", ""), ("", ""), ("", ""), ("", "")
try:
    # Make sure python thinks it can write unicode to its stdout
    "\u2713".encode("utf_8").decode(sys.stdout.encoding)
    "\u2727".encode("utf_8").decode(sys.stdout.encoding)
    TICK = "✓ "
    CROSS = "✖ "
    CIRCLE = "○ "
    BOX = "✧ "
except UnicodeDecodeError:
    TICK = "P "
    CROSS = "x "
    CIRCLE = "o "
    BOX = "~ "

if os.name == 'posix':
    # primitive formatting on supported
    # terminal via ANSI escape sequences:
    BOLD = ('\033[0m', '\033[1m')
    BLUE = ('\033[0m', '\033[0;34m')
    RED = ('\033[0m', '\033[0;31m')
    GREY = ('\033[0m', '\033[1;30m')
    YELLOW = ('\033[0m', '\033[1;33m')

TEST_EXIT_PASSED = 0
TEST_EXIT_SKIPPED = 77
TEST_EXIT_TIMEOUT = 124


BASE_SCRIPTS = [
    # Scripts that are run by the travis build process.
    # Longest test should go first, to favor running tests in parallel
    'wallet_hd.py',
    'wallet_backup.py',
    'feature_largeblocksize.py',
    # vv Tests less than 5m vv
    'feature_block.py',
    'rpc_fundrawtransaction.py',
    'rpc_fundrawtransaction.py --scheme SCHNORR',
    # vv Tests less than 2m vv
    'p2p_pstt.py',
    'p2p_pstt.py --scheme SCHNORR',
    'wallet_labels.py',
    'wallet_dump.py',
    'wallet_listtransactions.py',
    # vv Tests less than 60s vv
    'p2p_sendheaders.py',
    'p2p_addr_relay.py',
    'wallet_zapwallettxes.py',
    'wallet_importmulti.py',
    'rpc_txoutproof.py',
    'rpc_txoutproof.py --scheme SCHNORR',
    'wallet_listreceivedby.py',
    'wallet_listreceivedby.py --scheme SCHNORR',
    'wallet_abandonconflict.py',
    'wallet_reorgsrestore.py',
    'wallet_abandonconflict.py --scheme SCHNORR',
    'feature_csv_activation.py',
    'feature_csv_activation.py --scheme SCHNORR',
    'wallet_basic.py',
    'wallet_basic.py --scheme SCHNORR',
    'rpc_rawtransaction.py',
    'rpc_rawtransaction.py --scheme SCHNORR',
    'wallet_address_types.py',
    'feature_reindex.py',
    'feature_shutdown_during_startup.py',
    'feature_serialization.py',
    'feature_serialization.py --scheme SCHNORR',
    # vv Tests less than 30s vv
    'feature_cltv.py',
    'feature_cltv.py --scheme SCHNORR',
    'rpc_scantxoutset.py',
    'wallet_keypool_topup.py',
    'interface_zmq.py',
    'interface_bitcoin_cli.py',
    'mempool_resurrect.py',
    'wallet_txn_doublespend.py --mineblock',
    'wallet_txn_doublespend.py --mineblock --scheme SCHNORR',
    'wallet_txn_clone.py',
    'wallet_txn_clone.py --scheme SCHNORR',
    'rpc_getchaintips.py',
    'interface_rest.py',
    'mempool_spend_coinbase.py',
    'mempool_reorg.py',
    'mempool_reorg.py --scheme SCHNORR',
    'mempool_persist.py',
    'wallet_multiwallet.py',
    'wallet_multiwallet.py --usecli',
    'wallet_disableprivatekeys.py',
    'wallet_disableprivatekeys.py --usecli',
    'interface_http.py',
    'rpc_getnewblock.py',
    'rpc_pstt.py',
    'rpc_pstt.py --scheme SCHNORR',
    'wallet_pstt.py',
    'wallet_pstt.py --scheme SCHNORR',
    'feature_large_pstt.py',
    'rpc_users.py',
    'rpc_whitelist.py',
    'feature_proxy.py',
    'feature_ipv6.py',
    'rpc_packages.py',
    'rpc_signrawtransaction.py',
    'wallet_groups.py',
    'wallet_groups.py --scheme SCHNORR',
    'p2p_disconnect_ban.py',
    'p2p_onion_whitelist.py',
    'rpc_decodescript.py',
    'rpc_blockchain.py',
    'rpc_deprecated.py',
    'wallet_disable.py',
    'rpc_net.py',
    'wallet_keypool.py',
    'p2p_federation_block.py',
    'p2p_mempool.py',
    'p2p_invalid_locator.py',
    'p2p_invalid_block.py',
    'p2p_invalid_tx.py',
    'rpc_createmultisig.py',
    'rpc_createmultisig.py --scheme SCHNORR',
    'rpc_preciousblock.py',
    'wallet_importprunedfunds.py',
    'rpc_zmq.py',
    'rpc_signmessage.py',
    'wallet_balance.py',
    'feature_nulldummy.py',
    'mempool_accept.py',
    'mempool_accept.py --scheme SCHNORR',
    'wallet_import_rescan.py',
    'rpc_bind.py --ipv4',
    'rpc_bind.py --ipv6',
    'rpc_bind.py --nonloopback',
    'feature_signedgenesisblock.py',
    'wallet_bumpfee.py',
    'wallet_bumpfee.py --scheme SCHNORR',
    'rpc_named_arguments.py',
    'wallet_listsinceblock.py',
    'wallet_listsinceblock.py --scheme SCHNORR',
    'p2p_leak.py',
    'wallet_encryption.py',
    'wallet_coloredcoin.py',
    'wallet_coloredcoin.py --scheme SCHNORR',
    'wallet_coloredcoin.py --usecli',
    'wallet_coloredcoin.py --usecli --scheme SCHNORR',
    'p2p_initial_headers_sync.py',
    'feature_dersig.py',
    'rpc_uptime.py',
    'rpc_getnetworkinfo.py',
    'wallet_resendwallettransactions.py',
    'wallet_fallbackfee.py',
    'rpc_getblockstats.py',
    'p2p_fingerprint.py',
    'feature_uacomment.py',
    'p2p_unrequested_blocks.py',
    'rpc_generate.py',
    'feature_includeconf.py',
    'feature_tokencreation.py',
    'feature_tokencreation.py  --usecli',
    'feature_logging.py',
    'feature_blocksdir.py',
    'feature_config_args.py',
    'rpc_help.py',
    'p2p_getdata.py',
    'feature_help.py',
    'feature_help.py --usecli',
    'feature_coloredcoin.py',
    'feature_cp2sh_softfork.py',
    'rpc_dumptxoutset.py',
    'feature_reindex_outoforder_block.py'
    # Don't append tests at the end to avoid merge conflicts
    # Put them in a random line within the section that fits their approximate run-time
]

EXTENDED_SCRIPTS = [
    # These tests are not run by the travis build process.
    # Longest test should go first, to favor running tests in parallel
    # vv Tests of about 31m; run the runner with --test-timeout=2400 vv
    'feature_peers_dump.py',
    # vv Tests less than 20m vv
    'feature_fee_estimation.py',
    'feature_fee_estimation.py --scheme SCHNORR',
    # vv Tests less than 5m vv
    'feature_maxuploadtarget.py',
    'mempool_packages.py',
    'mempool_packages.py --scheme SCHNORR',
    # vv Tests less than 2m vv
    'feature_bip68_sequence.py',
    'feature_bip68_sequence.py --scheme SCHNORR',
    'p2p_compactblocks.py',
    'mining_getblocktemplate_longpoll.py',
    'p2p_timeouts.py',
    # vv Tests less than 60s vv
    'p2p_feefilter.py',
    # vv Tests less than 30s vv
    'feature_assumevalid.py',
    'example_test.py',
    'wallet_txn_doublespend.py',
    'wallet_txn_doublespend.py --scheme SCHNORR',
    'wallet_txn_clone.py --mineblock',
    'feature_notifications.py',
    'rpc_invalidateblock.py',
    'feature_rbf.py',
    'feature_rbf.py --scheme SCHNORR',
    'mempool_limit.py',
    'mempool_limit.py  --scheme SCHNORR',
    'p2p_node_network_limited.py',
    'feature_federation_management.py',
    'feature_federation_management.py --scheme SCHNORR',
    'feature_xfield_maxblocksize.py',
    'feature_xfield_maxblocksize.py --scheme SCHNORR',
]

# Scripts that require a debug build (-acceptnonstdtxn is only available in debug mode).
# Run with --debugscripts flag.
DEBUG_MODE_SCRIPTS = [
    'feature_nonstd_txn.py',
]

# TODO: enable these scripts in CI.
# Now they fail with errors while compiling the script embedded inside these python tests
USDT_SCRIPTS = [
    'interface_usdt_net.py',
    'interface_usdt_utxocache.py',
    'interface_usdt_coinselection.py',
    'interface_usdt_mempool.py',
]

# Tests that are too slow/resource-intensive for daily CI (90 min – 4 hours, 4 GB disk).
# weekly-heavy-tests.yml's matrix now lists each of these directly as its own
# job (matrix.config.scripts) instead of running this list wholesale, so
# this list itself no longer drives what runs weekly -- it's kept alive only
# by the completeness check below (test_runner.py:678). Keep it in lockstep
# with that matrix whenever a heavy test is added or removed.
HEAVY_SCRIPTS = [
    'feature_pruning.py',
    'feature_dbcrash.py',
    'feature_dbcrash.py --scheme SCHNORR',
]

# Place EXTENDED_SCRIPTS first since it has the 3 longest running tests
ALL_SCRIPTS = EXTENDED_SCRIPTS + BASE_SCRIPTS
NON_SCRIPTS = [
    # These are python files that live in the functional tests directory, but are not test scripts.
    "combine_logs.py",
    "create_cache.py",
    "test_runner.py",
]

def main():
    # Parse arguments and pass through unrecognised args
    parser = argparse.ArgumentParser(add_help=False,
                                     usage='%(prog)s [test_runner.py options] [script options] [scripts]',
                                     description=__doc__,
                                     epilog='''
    Help text and arguments for individual test script:''',
                                     formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument('--combinedlogslen', '-c', type=int, default=0, help='print a combined log (of length n lines) from all test nodes and test framework to the console on failure.')
    parser.add_argument('--coverage', action='store_true', help='generate a basic coverage report for the RPC interface')
    parser.add_argument('--exclude', '-x', help='specify a comma-separated-list of scripts to exclude.')
    parser.add_argument('--extended', action='store_true', help='run the extended test suite in addition to the basic tests')
    parser.add_argument('--force', '-f', action='store_true', help='run tests even on platforms where they are disabled by default (e.g. windows).')
    parser.add_argument('--help', '-h', '-?', action='store_true', help='print help text and exit')
    parser.add_argument('--jobs', '-j', type=int, default=4, help='how many test scripts to run in parallel. Default=4.')
    parser.add_argument('--keepcache', '-k', action='store_true', help='the default behavior is to flush the cache directory on startup. --keepcache retains the cache from the previous testrun.')
    parser.add_argument('--quiet', '-q', action='store_true', help='only print results summary and failure logs')
    parser.add_argument('--tmpdirprefix', '-t', default=tempfile.gettempdir(), help="Root directory for datadirs")
    parser.add_argument('--failfast', action='store_true', help='stop execution after the first test failure')
    parser.add_argument('--test-timeout', type=int, default=TOTAL_TEST_DURATION,
                         help='maximum wall-clock duration in seconds for a single test before it is aborted with '
                              'SIGINT (default: %(default)ss from TOTAL_TEST_DURATION in timeout_config.py). Heavy/slow '
                              'tests like feature_pruning.py need a much larger value than the default.')
    parser.add_argument('--debugscripts', action='store_true', default = False, help='execute debug mode scripts')
    args, unknown_args = parser.parse_known_args()

    # args to be passed on always start with two dashes; tests are the remaining unknown args
    tests = [arg for arg in unknown_args if arg[:2] != "--"]
    passon_args = [arg for arg in unknown_args if arg[:2] == "--"]

    # Read config generated by configure.
    config = configparser.ConfigParser()
    configfile = os.path.abspath(os.path.dirname(__file__)) + "/../config.ini"
    config.read_file(open(configfile, encoding="utf8"))

    passon_args.append("--configfile=%s" % configfile)

    # Set up logging
    logging_level = logging.INFO if args.quiet else logging.DEBUG
    logging.basicConfig(format='%(message)s', level=logging_level)

    # Create base test directory
    tmpdir = "%s/test_runner_₿_🏃_%s" % (args.tmpdirprefix, datetime.datetime.now().strftime("%Y%m%d_%H%M%S"))
    os.makedirs(tmpdir)

    logging.debug("Temporary test directory at %s" % tmpdir)

    enable_wallet = config["components"].getboolean("ENABLE_WALLET")
    enable_utils = config["components"].getboolean("BUILD_UTILS")
    enable_tapyrusd = config["components"].getboolean("BUILD_DAEMON")
    enable_usdt = config["components"].getboolean("ENABLE_USDT")

    if config["environment"]["EXEEXT"] == ".exe" and not args.force:
        # https://github.com/bitcoin/bitcoin/commit/d52802551752140cf41f0d9a225a43e84404d3e9
        # https://github.com/bitcoin/bitcoin/pull/5677#issuecomment-136646964
        print("Tests currently disabled on Windows by default. Use --force option to enable")
        sys.exit(0)

    if not (enable_wallet and enable_utils and enable_tapyrusd):
        print("No functional tests to run. Wallet, utils, and tapyrusd must all be enabled")
        print("Rerun")
        print("`configure` with -enable-wallet, -with-utils and -with-daemon and rerun make")
        print("or")
        print("`cmake' -DENABLE_WALLET=true -DBUILD_UTILS=true -DBUILD_DAEMON=true and rerun make")
        sys.exit(0)

    # Build list of tests
    test_list = []
    if tests:
        # Individual tests have been specified. Run specified tests that exist
        # in the ALL_SCRIPTS list. Accept the name with or without .py extension.
        tests = [re.sub(r"\.py$", "", test) + ".py" for test in tests]
        for test in tests:
            if test in ALL_SCRIPTS:
                test_list.append(test)
            elif any(test == h.split()[0] for h in HEAVY_SCRIPTS):
                print("{}ERROR!{} Test '{}' is a heavy test — invoke it directly with "
                      "python3 test/functional/{}, not via test_runner.py.".format(BOLD[1], BOLD[0], test, test))
                sys.exit(1)
            else:
                print("{}WARNING!{} Test '{}' not found in full test list.".format(BOLD[1], BOLD[0], test))
    elif args.extended:
        # Include extended tests
        test_list += ALL_SCRIPTS
    else:
        # Run base tests only
        test_list += BASE_SCRIPTS

    if args.debugscripts:
        test_list += DEBUG_MODE_SCRIPTS

    if enable_usdt:
        test_list += USDT_SCRIPTS

    # Remove the test cases that the user has explicitly asked to exclude.
    if args.exclude:
        exclude_tests = [re.sub(r"\.py$", "", test) + ".py" for test in args.exclude.split(',')]
        for exclude_test in exclude_tests:
            if exclude_test in test_list:
                test_list.remove(exclude_test)
            else:
                print("{}WARNING!{} Test '{}' not found in current test list.".format(BOLD[1], BOLD[0], exclude_test))

    if not test_list:
        print("No valid test scripts specified. Check that your test is in one "
              "of the test lists in test_runner.py, or run test_runner.py with no arguments to run all tests")
        sys.exit(0)

    if args.help:
        # Print help for test_runner.py, then print help of the first script (with args removed) and exit.
        parser.print_help()
        subprocess.check_call([sys.executable, os.path.join(config["environment"]["SRCDIR"], 'test', 'functional', test_list[0].split()[0]), '-h'])
        sys.exit(0)

    check_script_list(config["environment"]["SRCDIR"])
    check_script_prefixes()

    if not args.keepcache:
        shutil.rmtree("%s/test/cache" % config["environment"]["BUILDDIR"], ignore_errors=True)

    # One coverage directory for both passes, so the report covers the whole
    # run rather than only the retried tests.
    coverage = None
    if args.coverage:
        coverage = RPCCoverage(tmpdir)
        logging.debug("Initializing coverage directory at %s" % coverage.dir)

    start_time = time.time()
    test_results, retry_list = run_tests(
        test_list,
        config["environment"]["SRCDIR"],
        config["environment"]["BUILDDIR"],
        tmpdir,
        jobs=args.jobs,
        coverage=coverage,
        args=passon_args,
        combined_logs_len=args.combinedlogslen,
        failfast=args.failfast,
        test_timeout=args.test_timeout,
    )

    # The exit code is decided from both passes together, so a failure in the
    # first pass is never hidden by a timeout that passes on retry.
    stopped_by_failfast = args.failfast and any(r.status in ("Failed", "Killed") for r in test_results)
    if retry_list and stopped_by_failfast:
        print("Not retrying TIMEOUT tests: --failfast stopped the run after a failure.")
    elif retry_list:
        print("Retrying TIMEOUT tests.")

        retry_results, _ = run_tests(
            retry_list,
            config["environment"]["SRCDIR"],
            config["environment"]["BUILDDIR"],
            # A test that timed out keeps its directory, and the retry can give
            # it the same name, so retries get a directory of their own.
            os.path.join(tmpdir, "retry"),
            jobs=1,
            coverage=coverage,
            args=passon_args,
            combined_logs_len=args.combinedlogslen,
            failfast=args.failfast,
            test_timeout=args.test_timeout,
            retry=True,
        )

        retried = {r.name: r for r in retry_results}
        for i, test_result in enumerate(test_results):
            if test_result.name in retried:
                test_results[i] = retried[test_result.name]
                if test_results[i].status == "Passed":
                    test_results[i].status = "Flaky"

        print(BOLD[1] + "\nCombined results of both passes:" + BOLD[0])
        print_results(test_results, len(max((r.name for r in test_results), key=len)), int(time.time() - start_time))

        flaky = sorted(r.name for r in test_results if r.status == "Flaky")
        if flaky:
            print("{}WARNING!{} These tests timed out in the first pass and passed only on retry; "
                  "their first-pass output is printed above:\n  {}".format(BOLD[1], BOLD[0], "\n  ".join(flaky)))

    if coverage:
        coverage.report_rpc_coverage()

        logging.debug("Cleaning up coverage data")
        coverage.cleanup()
        if not os.listdir(tmpdir):
            os.rmdir(tmpdir)

    failed = [r for r in test_results if not r.was_successful]
    if failed:
        print(BOLD[1] + "\nFailure summary:" + BOLD[0])
        for test_result in sorted(failed, key=TestResult.sort_key):
            print("{}{}{} | {}".format(BOLD[1], test_result.name, BOLD[0], test_result.status))
            logs = test_result.logs
            if test_result.status == "Killed":
                print("  error:      killed after exceeding --test-timeout=%s s" % args.test_timeout)
            elif logs is not None:
                print("  error:      %s" % (logs.error_type or "no traceback in test_framework.log"))
            if logs is None:
                print("  logs:       no test directory was created")
                continue
            print("  last ERROR: %s" % (logs.error_line or "none"))
            print("  logs:       %s" % (logs.read_error or logs.combined_log))

    sys.exit(0 if all(r.was_successful for r in test_results) else 1)


def run_tests(test_list, src_dir, build_dir, tmpdir, jobs=1, coverage=None, args=None, combined_logs_len=0, failfast=False, test_timeout=TOTAL_TEST_DURATION, retry = False):
    args = args or []

    # Warn if tapyrusd is already running (unix only)
    try:
        if subprocess.check_output(["pidof", "tapyrusd"]) is not None:
            print("%sWARNING!%s There is already a tapyrusd process running on this system. Tests may fail unexpectedly due to resource contention!" % (BOLD[1], BOLD[0]))
    except (OSError, subprocess.SubprocessError):
        pass

    tests_dir = src_dir + '/test/functional/'
    os.makedirs(tmpdir, exist_ok=True)

    # The retry pass needs --cachedir too, or its tests fall back to a cache
    # in the source tree.
    cache_dir = "%s/test/cache" % build_dir
    flags = ['--cachedir={}'.format(cache_dir)] + args

    if coverage:
        flags.append(coverage.flag)

    # create cache only on first attempt
    if not retry :

        # Warn if there is a cache directory
        if os.path.isdir(cache_dir):
            print("%sWARNING!%s There is a cache directory here: %s. If tests fail unexpectedly, try deleting the cache directory." % (BOLD[1], BOLD[0], cache_dir))

        if len(test_list) > 1 and jobs > 1:
            # Populate cache
            try:
                subprocess.check_output([sys.executable, tests_dir + 'create_cache.py'] + flags + ["--tmpdir=%s/cache" % tmpdir])
            except subprocess.CalledProcessError as e:
                sys.stdout.buffer.write(e.output)
                raise

    #Run Tests
    job_queue = TestHandler(jobs, tests_dir, tmpdir, test_list, flags, test_timeout=test_timeout)
    start_time = time.time()
    test_results = []
    retry_list = []

    max_len_name = len(max(test_list, key=len))

    try:
        for _ in range(len(test_list)):
            test_result, testdir, stdout, stderr = job_queue.get_next()
            test_results.append(test_result)

            if test_result.status == "Passed":
                logging.debug("\n%s%s%s passed, Duration: %s s" % (BOLD[1], test_result.name, BOLD[0], test_result.time))
                continue
            if test_result.status == "Skipped":
                logging.debug("\n%s%s%s skipped" % (BOLD[1], test_result.name, BOLD[0]))
                continue

            if os.path.isdir(testdir):
                test_result.logs = FailedTestLogs(testdir)

            # Timeouts print their output too: if the retry passes, this is the
            # only record of why the test timed out.
            will_retry = test_result.status == "Timeout" and not retry
            if will_retry:
                print("\n%s%s%s timed out inside the test, will retry, Duration: %s s\n" % (BOLD[1], test_result.name, BOLD[0], test_result.time))
                retry_list.append(test_result.name)
            elif test_result.status == "Killed":
                print("\n%s%s%s killed by test_runner after exceeding --test-timeout=%s s, Duration: %s s\n" % (BOLD[1], test_result.name, BOLD[0], test_timeout, test_result.time))
            else:
                print("\n%s%s%s failed, Duration: %s s\n" % (BOLD[1], test_result.name, BOLD[0], test_result.time))
            print(BOLD[1] + 'stdout:\n' + BOLD[0] + stdout + '\n')
            print(BOLD[1] + 'stderr:\n' + BOLD[0] + stderr + '\n')
            if combined_logs_len and os.path.isdir(testdir):
                # Print the final `combinedlogslen` lines of the combined logs
                print('{}Combine the logs and print the last {} lines ...{}'.format(BOLD[1], combined_logs_len, BOLD[0]))
                print('\n============')
                print('{}Combined log for {}:{}'.format(BOLD[1], testdir, BOLD[0]))
                print('============\n')
                combined_logs, _ = subprocess.Popen([sys.executable, os.path.join(tests_dir, 'combine_logs.py'), '-c', testdir], universal_newlines=True, stdout=subprocess.PIPE).communicate()
                print("\n".join(deque(combined_logs.splitlines(), combined_logs_len)))

            if failfast and not will_retry:
                logging.debug("Early exiting after test failure")
                break
    except KeyboardInterrupt:
        # Tests run in their own sessions, so a terminal Ctrl-C reaches only
        # the runner; pass it on so each test stops its nodes.
        print("\nInterrupted, stopping running tests.")
        job_queue.interrupt_and_join()
        raise

    print_results(test_results, max_len_name, (int(time.time() - start_time)))

    # Clear up the temp directory if all subdirectories are gone
    if not os.listdir(tmpdir):
        os.rmdir(tmpdir)

    # This will be a no-op unless failfast is True in which case there may be dangling
    # processes which need to be killed.
    job_queue.kill_and_join()

    return test_results, retry_list

def print_results(test_results, max_len_name, runtime):
    results = "\n" + BOLD[1] + "%s | %s | %s\n\n" % ("TEST".ljust(max_len_name), "STATUS   ", "DURATION") + BOLD[0]

    test_results.sort(key=TestResult.sort_key)
    all_passed = True
    time_sum = 0

    for test_result in test_results:
        all_passed = all_passed and test_result.was_successful
        time_sum += test_result.time
        test_result.padding = max_len_name
        results += str(test_result)

    status = TICK + "Passed" if all_passed else CROSS + "Failed"
    if not all_passed:
        results += RED[1]
    results += BOLD[1] + "\n%s | %s | %s s (accumulated) \n" % ("ALL".ljust(max_len_name), status.ljust(9), time_sum) + BOLD[0]
    if not all_passed:
        results += RED[0]
    results += "Runtime: %s s\n" % (runtime)
    print(results)

class TestHandler:
    """
    Trigger the test scripts passed in via the list.
    """

    def __init__(self, num_tests_parallel, tests_dir, tmpdir, test_list=None, flags=None, test_timeout=TOTAL_TEST_DURATION):
        assert(num_tests_parallel >= 1)
        self.num_jobs = num_tests_parallel
        self.tests_dir = tests_dir
        self.tmpdir = tmpdir
        self.test_list = test_list
        self.flags = flags
        self.test_timeout = test_timeout
        # How long a test may take to stop its nodes after SIGINT before its
        # process group is killed.
        self.kill_grace = TAPYRUSD_PROC_TIMEOUT
        self.num_running = 0
        self.jobs = []
        self.interrupt_times = {}
        # --noshutdown leaves a test's nodes running on purpose.
        self.keep_nodes = "--noshutdown" in (flags or [])

    def get_next(self):
        while self.num_running < self.num_jobs and self.test_list:
            # Add tests
            self.num_running += 1
            test = self.test_list.pop(0)
            portseed = len(self.test_list)
            portseed_arg = ["--portseed={}".format(portseed)]
            log_stdout = tempfile.SpooledTemporaryFile(max_size=2**16)
            log_stderr = tempfile.SpooledTemporaryFile(max_size=2**16)
            test_argv = test.split()
            testdir = "{}/{}_{}".format(self.tmpdir, re.sub(".py$", "", test_argv[0]), portseed)
            tmpdir_arg = ["--tmpdir={}".format(testdir)]
            self.jobs.append((test,
                              time.time(),
                              subprocess.Popen([sys.executable, self.tests_dir + test_argv[0]] + test_argv[1:] + self.flags + portseed_arg + tmpdir_arg,
                              universal_newlines=True,
                              stdout=log_stdout,
                              stderr=log_stderr,
                              # Own session, so the test and its nodes can be killed as one group.
                              start_new_session=True),
                              testdir,
                              log_stdout,
                              log_stderr))
        if not self.jobs:
            raise IndexError('pop from empty list')
        while True:
            # Return first proc that finishes
            time.sleep(.5)
            for job in self.jobs:
                (name, start_time, proc, testdir, log_out, log_err) = job
                if proc.poll() is None and int(time.time() - start_time) > self.test_timeout:
                    # Stop a hung test: SIGINT lets it shut down its nodes, and
                    # if it is still running after the grace period its whole
                    # process group is killed.
                    if proc not in self.interrupt_times:
                        proc.send_signal(signal.SIGINT)
                        self.interrupt_times[proc] = time.time()
                    elif time.time() - self.interrupt_times[proc] > self.kill_grace:
                        self._kill_group(proc)
                if proc.poll() is not None:
                    log_out.seek(0), log_err.seek(0)
                    [stdout, stderr] = [log_file.read().decode('utf-8') for log_file in (log_out, log_err)]
                    log_out.close(), log_err.close()
                    if self.interrupt_times.pop(proc, None) is not None:
                        status = "Killed"
                    elif proc.returncode == TEST_EXIT_PASSED and stderr == "":
                        status = "Passed"
                    elif proc.returncode == TEST_EXIT_SKIPPED:
                        status = "Skipped"
                    elif proc.returncode == TEST_EXIT_TIMEOUT:
                        status = "Timeout"
                    else:
                        status = "Failed"
                    # A test that exits with nodes still running would leave
                    # them behind for the rest of the run.
                    if not self.keep_nodes and self._group_alive(proc):
                        if status != "Killed":
                            print("\n%sWARNING!%s %s exited with processes still running in its group; killing them." % (BOLD[1], BOLD[0], name))
                        self._kill_group(proc)
                    self.num_running -= 1
                    self.jobs.remove(job)

                    return TestResult(name, status, int(time.time() - start_time)), testdir, stdout, stderr
            print('.', end='', flush=True)

    def kill_and_join(self):
        """Send SIGKILL to all jobs and their nodes and block until all have ended."""
        procs = [i[2] for i in self.jobs]

        for proc in procs:
            self._kill_group(proc)

        for proc in procs:
            proc.wait()

    def interrupt_and_join(self):
        """Send SIGINT to all jobs, give them the grace period to stop their
        nodes, then kill whatever is left."""
        procs = [i[2] for i in self.jobs]

        for proc in procs:
            proc.send_signal(signal.SIGINT)

        deadline = time.time() + self.kill_grace
        for proc in procs:
            try:
                proc.wait(timeout=max(0, deadline - time.time()))
            except subprocess.TimeoutExpired:
                pass

        self.kill_and_join()

    def _group_alive(self, proc):
        if os.name != 'posix':
            return False
        try:
            os.killpg(proc.pid, 0)
            return True
        except (ProcessLookupError, PermissionError):
            return False

    def _kill_group(self, proc):
        if os.name != 'posix':
            proc.kill()
            return
        try:
            # The group outlives an exited test while its nodes still run.
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass


class FailedTestLogs():
    """Writes a failed test's combined log into its test directory, so the
    uploaded test directory carries it, and picks out what the failure
    summary shows from it."""

    TRACEBACK = "Traceback (most recent call last):"

    def __init__(self, testdir):
        self.combined_log = os.path.join(testdir, "combined.log")
        self.error_type = None
        self.error_line = None
        self.read_error = None
        try:
            self._combine(testdir)
        except (OSError, UnicodeDecodeError) as e:
            # The summary must still print when a log is unreadable.
            self.read_error = "could not combine logs: %s" % e

    def _combine(self, testdir):
        with open(self.combined_log, "w", encoding="utf8") as combined:
            for event in read_logs(testdir):
                combined.write("{} {}\n".format(event.source.ljust(5), event.event))
                lines = event.event.splitlines()
                if not lines:
                    continue
                if "ERROR" in lines[0]:
                    self.error_line = "{} {}".format(event.source.ljust(5), lines[0])
                # The traceback's last line names the exception, e.g.
                # "AssertionError: not(1 == 2)".
                if event.source == "test" and self.TRACEBACK in event.event:
                    self.error_type = lines[-1].strip()


class TestResult():
    def __init__(self, name, status, time):
        self.name = name
        self.status = status
        self.time = time
        self.padding = 0
        self.logs = None

    def sort_key(self):
        if self.status == "Passed":
            return 0, self.name.lower()
        elif self.status == "Skipped":
            return 1, self.name.lower()
        elif self.status == "Flaky":
            return 2, self.name.lower()
        elif self.status == "Failed":
            return 3, self.name.lower()
        elif self.status == "Killed":
            return 4, self.name.lower()
        elif self.status == "Timeout":
            return 5, self.name.lower()

    def __repr__(self):
        if self.status == "Passed":
            color = BLUE
            glyph = TICK
        elif self.status in ("Failed", "Killed"):
            color = RED
            glyph = CROSS
        elif self.status == "Skipped":
            color = GREY
            glyph = CIRCLE
        elif self.status in ("Timeout", "Flaky"):
            color = YELLOW
            glyph = BOX

        return color[1] + "%s | %s%s | %s s\n" % (self.name.ljust(self.padding), glyph, self.status.ljust(7), self.time) + color[0]

    @property
    def was_successful(self):
        return self.status not in ("Failed", "Killed", "Timeout")


def check_script_prefixes():
    """Check that test scripts start with one of the allowed name prefixes."""

    good_prefixes_re = re.compile("(example|feature|interface|mempool|mining|p2p|rpc|wallet)_")
    bad_script_names = [script for script in ALL_SCRIPTS if good_prefixes_re.match(script) is None]

    if bad_script_names:
        print("%sERROR:%s %d tests not meeting naming conventions:" % (BOLD[1], BOLD[0], len(bad_script_names)))
        print("  %s" % ("\n  ".join(sorted(bad_script_names))))
        raise AssertionError("Some tests are not following naming convention!")


def check_script_list(src_dir):
    """Check scripts directory.

    Check that there are no scripts in the functional tests directory which are
    not being run by pull-tester.py."""
    script_dir = src_dir + '/test/functional/'
    python_files = set([test_file for test_file in os.listdir(script_dir) if test_file.endswith(".py")])
    missed_tests = list(python_files - set(map(lambda x: x.split()[0], ALL_SCRIPTS + NON_SCRIPTS + DEBUG_MODE_SCRIPTS + HEAVY_SCRIPTS + USDT_SCRIPTS)))
    if len(missed_tests) != 0:
        print("%sWARNING!%s The following scripts are not being run: %s. Check the test lists in test_runner.py." % (BOLD[1], BOLD[0], str(missed_tests)))

class RPCCoverage():
    """
    Coverage reporting utilities for test_runner.

    Coverage calculation works by having each test script subprocess write
    coverage files into a particular directory. These files contain the RPC
    commands invoked during testing, as well as a complete listing of RPC
    commands per `bitcoin-cli help` (`rpc_interface.txt`).

    After all tests complete, the commands run are combined and diff'd against
    the complete list to calculate uncovered RPC commands.

    See also: test/functional/test_framework/coverage.py

    """
    def __init__(self, tmpdir):
        # Under the run's tmpdir, so it is uploaded with the test results and
        # is not left in the system temp directory if the run is interrupted.
        self.dir = os.path.join(tmpdir, "coverage")
        os.makedirs(self.dir)
        self.flag = '--coveragedir=%s' % self.dir

    def report_rpc_coverage(self):
        """
        Print out RPC commands that were unexercised by tests.

        """
        uncovered = self._get_uncovered_rpc_commands()

        if uncovered:
            print("Uncovered RPC commands:")
            print("".join(("  - %s\n" % command) for command in sorted(uncovered)))
        else:
            print("All RPC commands covered.")

    def cleanup(self):
        return shutil.rmtree(self.dir)

    def _get_uncovered_rpc_commands(self):
        """
        Return a set of currently untested RPC commands.

        """
        # This is shared from `test/functional/test-framework/coverage.py`
        reference_filename = 'rpc_interface.txt'
        coverage_file_prefix = 'coverage.'

        coverage_ref_filename = os.path.join(self.dir, reference_filename)
        coverage_filenames = set()
        all_cmds = set()
        covered_cmds = set()

        if not os.path.isfile(coverage_ref_filename):
            raise RuntimeError("No coverage reference found")

        with open(coverage_ref_filename, 'r', encoding="utf8") as coverage_ref_file:
            all_cmds.update([line.strip() for line in coverage_ref_file.readlines()])

        for root, dirs, files in os.walk(self.dir):
            for filename in files:
                if filename.startswith(coverage_file_prefix):
                    coverage_filenames.add(os.path.join(root, filename))

        for filename in coverage_filenames:
            with open(filename, 'r', encoding="utf8") as coverage_file:
                covered_cmds.update([line.strip() for line in coverage_file.readlines()])

        return all_cmds - covered_cmds


if __name__ == '__main__':
    main()
