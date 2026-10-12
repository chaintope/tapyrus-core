#!/usr/bin/env python3
# Copyright (c) 2017-2018 The Bitcoin Core developers
# Copyright (c) 2019 Chaintope Inc.
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Class for tapyrus node under test"""

import contextlib
from datetime import datetime
import decimal
import errno
from enum import Enum
import http.client
import json
import logging
import os
import re
import subprocess
import tempfile
import time
import urllib.parse

from .authproxy import JSONRPCException
from .util import (
    append_config,
    assert_equal,
    delete_cookie_file,
    get_rpc_proxy,
    rpc_url,
    wait_until,
    p2p_port,
    tor_port,
    NetworkDirName,
    TAPYRUS_MODES
)
from .netutil import test_ipv6_local
from .timeout_config import TAPYRUSD_PROC_TIMEOUT, TAPYRUSD_IMMEDIATE_TIMEOUT

def _parse_float_decimal(value):
    """
    parse_float for json.loads() that raises ValueError (like the rest of
    json's scalar parsing) instead of decimal.InvalidOperation on a
    malformed literal. json.loads's number scanner matches greedily on a
    regex before checking whether the full input was consumed, so a bare,
    unquoted non-JSON string (e.g. a txid tapyrus-cli prints without quotes)
    can be misread as a number with a bogus, out-of-range exponent if it
    contains a hex 'e' followed by a long digit run -- decimal.Decimal
    rejects that with InvalidOperation, a non-ValueError exception that
    would otherwise bypass json.loads's normal "invalid JSON" handling.
    """
    try:
        return decimal.Decimal(value)
    except decimal.InvalidOperation as e:
        raise ValueError("invalid decimal literal: %r" % (value,)) from e

class FailedToStartError(Exception):
    """Raised when a node fails to start correctly."""


class ErrorMatch(Enum):
    FULL_TEXT = 1
    FULL_REGEX = 2
    PARTIAL_REGEX = 3


class TestNode():
    """A class for representing a tapyrusd node under test.

    This class contains:

    - state about the node (whether it's running, etc)
    - a Python subprocess.Popen object representing the running process
    - an RPC connection to the node
    - one or more P2P connections to the node


    To make things easier for the test writer, any unrecognised messages will
    be dispatched to the RPC connection."""

    def __init__(self, i, datadir, *, rpchost, timewait, bitcoind, bitcoin_cli, mocktime, coverage_dir, signblockpubkey, extra_conf=None, extra_args=None, use_cli=False, networkid=TAPYRUS_MODES.DEV.value):
        self.index = i
        self.datadir = datadir
        self.stdout_dir = os.path.join(self.datadir, "stdout")
        self.stderr_dir = os.path.join(self.datadir, "stderr")
        self.rpchost = rpchost
        self.rpc_timeout = timewait
        self.binary = bitcoind
        self.coverage_dir = coverage_dir
        self.signblockpubkey = signblockpubkey
        if extra_conf != None:
            append_config(datadir, extra_conf)
        # Most callers will just need to add extra args to the standard list below.
        # For those callers that need more flexibility, they can just set the args property directly.
        # Note that common args are set in the config file (see initialize_datadir)
        self.extra_args = extra_args
        self.args = [
            self.binary,
            "-datadir=" + self.datadir,
            "-logtimemicros",
            "-debug",
            #"-reindex",
            "-debugexclude=libevent",
            "-debugexclude=leveldb",
            "-mocktime=" + str(mocktime),
            "-uacomment=testnode%d" % i
        ]

        self.cli = TestNodeCLI(bitcoin_cli, self.datadir)
        self.use_cli = use_cli

        self.running = False
        self.process = None
        self.rpc_connected = False
        self.rpc = None
        self.url = None
        self.log = logging.getLogger('TestFramework.node%d' % i)
        self.cleanup_on_exit = True # Whether to kill the node when this object goes away
        self.add_test_binds = True # Whether start() replaces tapyrusd's default binds with the node's own ports
        self.networkid = networkid

        self.p2ps = []

    def _node_msg(self, msg: str) -> str:
        """Return a modified msg that identifies this node by its index as a debugging aid."""
        return "[node %d] %s" % (self.index, msg)

    def _raise_assertion_error(self, msg: str):
        """Raise an AssertionError with msg modified to identify this node."""
        raise AssertionError(self._node_msg(msg))

    def __del__(self):
        # Ensure that we don't leave any tapyrusd processes lying around after
        # the test ends
        if self.process and self.cleanup_on_exit:
            # Should only happen on test failure
            # Avoid using logger, as that may have already been shutdown when
            # this destructor is called.
            print(self._node_msg("Cleaning up leftover process"))
            self.process.kill()

    def __getattr__(self, name):
        """Dispatches any unrecognised messages to the RPC connection or a CLI instance."""
        if self.use_cli:
            return getattr(self.cli, name)
        else:
            assert self.rpc_connected and self.rpc is not None, self._node_msg("Error: no RPC connection")
            return getattr(self.rpc, name)

    def start(self, extra_args=None, *, stdout=None, stderr=None, **kwargs):
        """Start the node."""
        if extra_args is None:
            extra_args = self.extra_args

        # Without -bind, tapyrusd listens for Tor on 127.0.0.1 at its P2P port + 1, which is the
        # next node's P2P port here. Keep the default listening, with the node's own onion port.
        # -bind turns -listen on, so a node whose -connect or -proxy turns it off gets no binds.
        listen_given = any(e == "-listen" or e.startswith("-listen=") or e == "-nolisten" for e in extra_args)
        listen_off = any(e.startswith("-connect=") or e.startswith("-proxy=") for e in extra_args)
        will_listen = (all(e != "-nolisten" and e != "-listen=0" for e in extra_args)
                       and (listen_given or not listen_off))
        if self.add_test_binds and will_listen and not self._has_explicit_bind(extra_args):
            port = p2p_port(self.index)
            binds = ["-bind=0.0.0.0:{}".format(port), "-bind=127.0.0.1:{}=onion".format(tor_port(self.index))]
            if test_ipv6_local():
                binds.insert(0, "-bind=[::]:{}".format(port))
            extra_args = extra_args + binds

        # Add a new stdout and stderr file each time tapyrusd is started
        if stderr is None:
            stderr = tempfile.NamedTemporaryFile(dir=self.stderr_dir, delete=False)
        if stdout is None:
            stdout = tempfile.NamedTemporaryFile(dir=self.stdout_dir, delete=False)
        self.stderr = stderr
        self.stdout = stdout

        # Delete any existing cookie file -- if such a file exists (eg due to
        # unclean shutdown), it will get overwritten anyway by tapyrusd, and
        # potentially interfere with our attempt to authenticate
        delete_cookie_file(self.datadir)

        # add environment variable LIBC_FATAL_STDERR_=1 so that libc errors are written to stderr and not the terminal
        subp_env = dict(os.environ, LIBC_FATAL_STDERR_="1")

        self.process = subprocess.Popen(self.args + extra_args, env=subp_env, stdout=stdout, stderr=stderr, **kwargs)

        self.running = True
        self.log.debug("tapyrusd started, waiting for RPC to come up")

    def _has_explicit_bind(self, extra_args):
        if any(e.startswith("-bind=") for e in extra_args):
            return True
        # tapyrusd reads the last -conf, relative to the datadir, else the datadir's tapyrus.conf.
        conf_args = [e[len("-conf="):] for e in extra_args if e.startswith("-conf=")]
        conf_path = os.path.join(self.datadir, conf_args[-1] if conf_args else "tapyrus.conf")
        if not os.path.exists(conf_path):
            return False
        with open(conf_path, encoding="utf8") as conf:
            return any(line.startswith("bind=") for line in conf)

    def wait_for_rpc_connection(self):
        """Sets up an RPC connection to the tapyrusd process. Returns False if unable to connect."""
        # Poll at a rate of four times per second
        poll_per_s = 4
        start_time = datetime.now()
        for _ in range(poll_per_s * self.rpc_timeout):
            if self.process.poll() is not None:
                raise FailedToStartError(self._node_msg(
                    'tapyrusd exited with status {} during initialization'.format(self.process.returncode)))
            try:
                self.rpc = get_rpc_proxy(rpc_url(self.datadir, self.networkid, self.index, self.rpchost), self.index, timeout=self.rpc_timeout, coveragedir=self.coverage_dir)
                self.rpc.getblockcount()
                # If the call to getblockcount() succeeds then the RPC connection is up
                self.rpc_connected = True
                self.url = self.rpc.url
                self.log.debug("RPC successfully started")
                self.time_to_connect = datetime.now() - start_time
                return self.time_to_connect
            except IOError as e:
                if e.errno not in (errno.ECONNREFUSED, errno.ECONNRESET):  # Port not yet open or connection reset?
                    raise  # unknown IO error
            except JSONRPCException as e:  # Initialization phase
                if e.error['code'] != -28:  # RPC in warmup?
                    raise  # unknown JSON RPC exception
            except ValueError as e:  # cookie file not found and no rpcuser or rpcassword. tapyrusd still starting
                if "No RPC credentials" not in str(e):
                    raise
            time.sleep(1.0 / poll_per_s)
        self._raise_assertion_error("Unable to connect to tapyrusd")

    def get_wallet_rpc(self, wallet_name):
        if self.use_cli:
            return self.cli("-rpcwallet={}".format(wallet_name))
        else:
            assert self.rpc_connected and self.rpc, self._node_msg("RPC not connected")
            wallet_path = "wallet/{}".format(urllib.parse.quote(wallet_name))
            return self.rpc / wallet_path

    def stop_node(self, expected_stderr=''):
        """Stop the node."""
        if not self.running:
            return
        self.log.debug("Stopping node")
        try:
            self.stop()
        except http.client.CannotSendRequest:
            self.log.info("Unable to stop node (CannotSendRequest — may indicate a non-stop-related issue).")
        except ConnectionRefusedError:
            # encryptwallet and similar RPCs trigger an internal shutdown before
            # returning, so by the time we send the stop RPC the HTTP server is
            # already gone.  authproxy retries on RemoteDisconnected (a
            # ConnectionResetError subclass) and gets ConnectionRefusedError.
            # Treat this as "node already stopping" — wait_until_stopped handles the rest.
            self.log.debug("Node already stopping or stopped (connection refused).")
        except subprocess.CalledProcessError as e:
            self.log.debug("Stop command failed, node may already be stopping: %s", e)
        except JSONRPCException as e:
            # -342 is "non-JSON HTTP response" — the 503 the HTTP server returns
            # mid-shutdown.  Any other RPC error is unexpected and should propagate.
            if e.error.get('code') == -342:
                self.log.debug("Node already shutting down (HTTP 503): %s", e)
            else:
                raise

        # Check that stderr is as expected
        self.stderr.seek(0)
        stderr = self.stderr.read().decode('utf-8').strip()
        if stderr != expected_stderr:
            raise AssertionError("Unexpected stderr {} != {}".format(stderr, expected_stderr))

        self.stdout.close()
        self.stderr.close()

        del self.p2ps[:]

    def is_node_stopped(self):
        """Checks whether the node has stopped.

        Returns True if the node has stopped. False otherwise.
        This method is responsible for freeing resources (self.process)."""
        if not self.running:
            return True
        return_code = self.process.poll()
        if return_code is None:
            return False

        # process has stopped. Assert that it didn't return an error code.
        assert return_code == 0, self._node_msg(
            "Node returned non-zero exit code (%d) when stopping" % return_code)
        self.running = False
        self.process = None
        self.rpc_connected = False
        self.rpc = None
        self.log.debug("Node stopped")
        return True

    def wait_until_stopped(self, timeout=TAPYRUSD_PROC_TIMEOUT):
        i = 0
        while i < 2:
            try:
                i = i + 1
                wait_until(self.is_node_stopped, timeout=timeout)
                break  # Exit loop if node stops successfully
            except TimeoutError:
                # Add a delay before retry to allow node more time to shutdown
                time.sleep(1)
                pass


    def assert_start_raises_init_error(self, extra_args=None, expected_msg=None, match=ErrorMatch.FULL_TEXT, *args, **kwargs):
        """Attempt to start the node and expect it to raise an error.

        extra_args: extra arguments to pass through to tapyrusd
        expected_msg: regex that stderr should match when tapyrusd fails

        Will throw if tapyrusd starts without an error.
        Will throw if an expected_msg is provided and it does not match tapyrusd's stdout."""
        with tempfile.NamedTemporaryFile(dir=self.stderr_dir, delete=False) as log_stderr, \
             tempfile.NamedTemporaryFile(dir=self.stdout_dir, delete=False) as log_stdout:
            try:
                self.start(extra_args, stdout=log_stdout, stderr=log_stderr, *args, **kwargs)
                self.wait_for_rpc_connection()
                self.stop_node()
                self.wait_until_stopped()
            except (FailedToStartError, JSONRPCException) as e:
                self.log.debug('tapyrusd failed to start: %s', e)
                self.running = False
                # A start-up error must end in a clean exit, never a crash (a signal gives a negative status).
                if self.process is not None and self.process.poll() is not None and self.process.returncode != 1:
                    self._raise_assertion_error(
                        'tapyrusd exited with status {} instead of 1 on a start-up error'.format(self.process.returncode))
                if self.process is not None:
                    # The process may still be alive (e.g. slow start that timed out,
                    # or RPC timeout on getblockcount). Kill it and wait so it releases
                    # the data directory lock before the next start attempt.
                    try:
                        self.process.kill()
                    except OSError:
                        pass
                    self.process.wait()
                self.process = None
                # Check stderr for expected message
                if expected_msg is not None:
                    log_stderr.seek(0)
                    stderr = log_stderr.read().decode('utf-8').strip()
                    if match == ErrorMatch.PARTIAL_REGEX:
                        if re.search(expected_msg, stderr, flags=re.MULTILINE) is None:
                            self._raise_assertion_error(
                                'Expected message "{}" does not partially match stderr:\n"{}"'.format(expected_msg, stderr))
                    elif match == ErrorMatch.FULL_REGEX:
                        if re.fullmatch(expected_msg, stderr) is None:
                            self._raise_assertion_error(
                                'Expected message "{}" does not fully match stderr:\n"{}"'.format(expected_msg, stderr))
                    elif match == ErrorMatch.FULL_TEXT:
                        if expected_msg != stderr:
                            self._raise_assertion_error(
                                'Expected message "{}" does not fully match stderr:\n"{}"'.format(expected_msg, stderr))
            else:
                if expected_msg is None:
                    assert_msg = "tapyrusd should have exited with an error"
                else:
                    assert_msg = "tapyrusd should have exited with expected error " + expected_msg
                self._raise_assertion_error(assert_msg)

    def node_encrypt_wallet(self, passphrase):
        """"Encrypts the wallet.

        This causes tapyrusd to shutdown, so this method takes
        care of cleaning up resources."""
        self.encryptwallet(passphrase)
        self.wait_until_stopped()

    def add_p2p_connection(self, p2p_conn, *, wait_for_verack=True, **kwargs):
        """Add a p2p connection to the node.

        This method adds the p2p connection to the self.p2ps list and also
        returns the connection to the caller."""
        if 'dstport' not in kwargs:
            kwargs['dstport'] = p2p_port(self.index)
        if 'dstaddr' not in kwargs:
            kwargs['dstaddr'] = '127.0.0.1'
        if 'net' not in kwargs:
            kwargs['net'] = TAPYRUS_MODES.DEV

        p2p_conn.peer_connect(**kwargs)()
        self.p2ps.append(p2p_conn)
        if wait_for_verack:
            p2p_conn.wait_for_verack()

        return p2p_conn

    @property
    def debug_log_path(self):
        return os.path.join(self.datadir, NetworkDirName(self.networkid), 'debug.log')

    def debug_log_size(self, **kwargs):
        with open(self.debug_log_path, **kwargs) as dl:
            dl.seek(0, 2)
            return dl.tell()

    @contextlib.contextmanager
    def assert_debug_log(self, expected_msgs, unexpected_msgs=None, timeout=TAPYRUSD_IMMEDIATE_TIMEOUT):
        if unexpected_msgs is None:
            unexpected_msgs = []
        assert_equal(type(expected_msgs), list)
        assert_equal(type(unexpected_msgs), list)

        time_end = time.time() + timeout
        prev_size = self.debug_log_size(encoding="utf-8")  # Must use same encoding that is used to read() below

        yield

        while True:
            found = True
            with open(self.debug_log_path, encoding="utf-8", errors="replace") as dl:
                dl.seek(prev_size)
                log = dl.read()
            print_log = " - " + "\n - ".join(log.splitlines())
            for unexpected_msg in unexpected_msgs:
                if re.search(re.escape(unexpected_msg), log, flags=re.MULTILINE):
                    self._raise_assertion_error('Unexpected message "{}" partially matches log:\n\n{}\n\n'.format(unexpected_msg, print_log))
            for expected_msg in expected_msgs:
                if re.search(re.escape(expected_msg), log, flags=re.MULTILINE) is None:
                    found = False
            if found:
                return
            if time.time() >= time_end:
                break
            time.sleep(0.05)
        self._raise_assertion_error('Expected messages "{}" does not partially match log:\n\n{}\n\n'.format(str(expected_msgs), print_log))

    @property
    def p2p(self):
        """Return the first p2p connection

        Convenience property - most tests only use a single p2p connection to each
        node, so this saves having to write node.p2ps[0] many times."""
        assert self.p2ps, self._node_msg("No p2p connection")
        return self.p2ps[0]

    def disconnect_p2ps(self):
        """Close all p2p connections to the node."""
        for p in self.p2ps:
            p.peer_disconnect()
        del self.p2ps[:]

class TestNodeCLIAttr:
    def __init__(self, cli, command):
        self.cli = cli
        self.command = command

    def __call__(self, *args, **kwargs):
        return self.cli.send_cli(self.command, *args, **kwargs)

    def get_request(self, *args, **kwargs):
        return lambda: self(*args, **kwargs)

class TestNodeCLI():
    """Interface to tapyrus-cli for an individual node"""

    def __init__(self, binary, datadir):
        self.options = []
        self.binary = binary
        self.datadir = datadir
        self.input = None
        self.log = logging.getLogger('TestFramework.bitcoincli')

    def __call__(self, *options, input=None):
        # TestNodeCLI is callable with tapyrus-cli command-line options
        cli = TestNodeCLI(self.binary, self.datadir)
        cli.options = [str(o) for o in options]
        cli.input = input
        return cli

    def __getattr__(self, command):
        return TestNodeCLIAttr(self, command)

    def generate(self, nblocks=0, signblockprivkey=""):
        return TestNodeCLIAttr(self, "generate")(nblocks,  "{0}".format(signblockprivkey))

    def batch(self, requests):
        results = []
        for request in requests:
            try:
                results.append(dict(result=request()))
            except JSONRPCException as e:
                results.append(dict(error=e))
        return results

    def send_cli(self, command=None, *args, **kwargs):
        """Run tapyrus-cli command. Deserializes returned string as python object."""
        pos_args = [str(arg).lower() if type(arg) is bool else str(arg) for arg in args]
        named_args = [str(key) + "=" + str(value) for (key, value) in kwargs.items()]
        assert not (pos_args and named_args), "Cannot use positional arguments and named arguments in the same tapyrus-cli call"
        p_args = [self.binary, "-datadir=" + self.datadir] + self.options
        if named_args:
            p_args += ["-named"]
        if command is not None:
            p_args += [command]
        p_args += pos_args + named_args
        self.log.debug("Running tapyrus-cli command: %s" % command)
        process = subprocess.Popen(p_args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
        cli_stdout, cli_stderr = process.communicate(input=self.input)
        returncode = process.poll()
        if returncode:
            match = re.match(r'error code: ([-0-9]+)\nerror message:\n(.*)', cli_stderr)
            if match:
                code, message = match.groups()
                self.log.debug("send_cli: command=%r args=%r kwargs=%r returned RPC error code=%s message=%r" % (
                    command, args, kwargs, code, message))
                raise JSONRPCException(dict(code=int(code), message=message))
            #if stop command could not be delivered its not an error.
            if command == 'stop' and re.match(r'error: Could not connect to the server\n(.*)', cli_stderr):
                return 0
            # Ignore cli_stdout, raise with cli_stderr
            self.log.error("send_cli: command=%r args=%r kwargs=%r exited with returncode=%d stderr=%r stdout=%r" % (
                command, args, kwargs, returncode, cli_stderr, cli_stdout))
            raise subprocess.CalledProcessError(returncode, self.binary, output=cli_stderr)
        try:
            return json.loads(cli_stdout, parse_float=_parse_float_decimal)
        except ValueError as e:
            # Expected for any RPC that returns a plain (non-JSON) string --
            # tapyrus-cli prints those unquoted (see CommandLineRPC in
            # tapyrus-cli.cpp), so json.loads() always fails to parse them.
            # Logged at debug level since this is the routine path for most
            # string-returning RPCs, not a real failure; the raw output is
            # included so a *genuine* malformed-response case is still
            # diagnosable from the log instead of just silently passing
            # through as text.
            self.log.debug("send_cli: command=%r args=%r kwargs=%r: %s: %s; stdout=%r treated as plain string" % (
                command, args, kwargs, type(e).__name__, e, cli_stdout))
            return cli_stdout.rstrip("\n")
