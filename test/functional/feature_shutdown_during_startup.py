#!/usr/bin/env python3
# Copyright (c) 2026 Chaintope Inc.
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test the exit status of a node that is stopped while it starts up.

As in Bitcoin Core, a shutdown requested during start-up, by SIGTERM for example, is a clean stop and
the node exits with status 0, so that a service manager does not count it as a failure. A start-up
that fails still exits with a failure.
"""

import os
import signal
import time

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    NetworkDirName,
    assert_equal,
    wait_until,
)

# How long after the chain load starts the signal arrives. The load of the chain, which -reindex
# makes a full one, takes some tens of milliseconds, so these land in different steps of start-up.
DELAYS = [0, 0.005, 0.02, 0.05, 0.1, 0.2]


class ShutdownDuringStartupTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1

    def log_path(self):
        return os.path.join(self.nodes[0].datadir, NetworkDirName(), "debug.log")

    def log_since(self, offset):
        with open(self.log_path(), encoding="utf-8", errors="replace") as log:
            log.seek(offset)
            return log.read()

    def run_test(self):
        node = self.nodes[0]
        self.stop_node(0)

        for delay in DELAYS:
            self.log.info("SIGTERM %s s after the chain load starts" % delay)
            offset = os.path.getsize(self.log_path())
            node.start(extra_args=["-reindex"])
            # The cache configuration is logged just before the chain load starts.
            wait_until(lambda: "Cache configuration:" in self.log_since(offset), timeout=60)
            time.sleep(delay)
            node.process.send_signal(signal.SIGTERM)
            # Fails unless the node has stopped with exit status 0.
            node.wait_until_stopped()
            assert "Shutdown: done" in self.log_since(offset)

        self.log.info("A start-up that fails exits with a failure")
        self.check_failed_load_exits_with_failure()

    def check_failed_load_exits_with_failure(self):
        """tapyrusd does not ask whether to rebuild the block database, so a chain that cannot be loaded ends the start-up."""
        node = self.nodes[0]
        index = os.path.join(node.datadir, NetworkDirName(), "blocks", "index")
        for name in os.listdir(index):
            if name.startswith("MANIFEST-"):
                with open(os.path.join(index, name), "wb") as manifest:
                    manifest.write(b"not a manifest" * 100)
        offset = os.path.getsize(self.log_path())
        node.start()
        node.process.wait(timeout=60)
        assert_equal(node.process.returncode, 1)
        log = self.log_since(offset)
        assert "Aborted block database rebuild. Exiting." in log
        assert "Shutdown: done" in log
        # The node is gone; the framework has nothing to stop.
        node.running = False
        node.process = None
        node.rpc_connected = False
        node.rpc = None


if __name__ == '__main__':
    ShutdownDuringStartupTest().main()
