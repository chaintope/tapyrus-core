#!/usr/bin/env python3
# Copyright (c) 2026 Chaintope Inc.
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test that peers.dat and banlist.dat are written every 15 minutes while every -addnode slot is in use.

CConnman used to write the files from the thread that opens the -addnode connections, which can wait
for a free -addnode slot for as long as it likes. This test keeps all of them in use.

Ten nodes run:
  - node0 connects to node1 .. node8 with -addnode, which uses all MAX_ADDNODE_CONNECTIONS (8) slots.
  - node9 has no -addnode and no other peer than the test node.
  - node0 .. node8 each also have a connection from the test node, which relays what they tell it:
    each node announces its own (routable) -externalip address, and the test node passes every address
    it hears on to the other nodes, and to node9 once it connects.

On loopback the nodes cannot tell each other about themselves (an address must be routable to be relayed
or stored), so every node gets a made-up public address with -externalip. Nothing connects to it.

The test then waits for two 15-minute periods, and checks that:
  - peers.dat of node0 and node9 is written 15 and 30 minutes after its start-up write, and at no other time,
  - banlist.dat is written then too. The node only writes it when the ban list changed, so a ban that
    expires before each dump makes it change,
  - peers.dat has no address before the first dump, and the expected ones after it,
  - node0 keeps its 8 -addnode connections throughout.

This test takes about 31 minutes, longer than the runner's default test timeout (1800 s), so it is in
HEAVY_SCRIPTS and runs from weekly-heavy-tests.yml, which starts it directly.
"""

import hashlib
import os
import socket
import struct
import time

from test_framework.messages import (
    msg_addr,
)
from test_framework.mininode import (
    P2PInterface,
    mininode_lock,
)
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    NetworkDirName,
    assert_equal,
    p2p_port,
    wait_until,
)

DUMP_INTERVAL = 15 * 60
# The dump thread sleeps the interval, then writes; polling and a slow disk add a little.
DUMP_TOLERANCE = 45
NUM_ADDNODES = 8
# node0 .. node8 announce an address; node9 only hears them.
NUM_ANNOUNCING = NUM_ADDNODES + 1
DUMPED_NODES = [0, 9]
DUMP_FILES = ["peers.dat", "banlist.dat"]
# A node processes one address from a peer at the start, and one more every 10 seconds
# (MAX_ADDR_RATE_PER_SECOND), unless it asked for them, so the test node sends them one at a time.
ADDR_SPACING = 11
# Bans that expire before the next dump, which then finds the ban list changed.
BAN_SUBNETS = ["192.0.2.1", "192.0.2.2"]
BAN_TIME = 120
# Longer than the chain is old, so the nodes are not in initial block download.
MAX_TIP_AGE = 2 ** 31 - 1


def announced_ip(index):
    """The made-up public address node `index` announces with -externalip.

    Each is in a /16 of its own: the address manager picks the bucket of an address from its /16 and
    its slot in the bucket from a hash, so addresses of one /16 share a bucket of 64 slots and often
    lose one to a collision."""
    return "%d.%d.0.1" % (11 + index, 50 + index)


def announced_address(index):
    return (announced_ip(index), p2p_port(index))


def read_peers_dat(path):
    """Returns the (ip, port) of each address in peers.dat, after checking its checksum.

    The file is the network's message start, the address manager, and the double SHA256 of both.
    The address manager is a version byte, the key size and key, the counts of new and tried
    addresses and of buckets, and then the new addresses, the tried ones and the buckets. Each
    address is its disk-serialized CAddress (a version, a time, services, 16 byte IP, port),
    its source (16 bytes), the time of its last success and the number of attempts."""
    with open(path, "rb") as f:
        data = f.read()
    payload, checksum = data[:-32], data[-32:]
    assert_equal(hashlib.sha256(hashlib.sha256(payload).digest()).digest(), checksum)
    pos = 4  # message start
    key_size = data[pos + 1]
    pos += 2 + key_size
    num_new, num_tried, _ = struct.unpack_from("<iii", data, pos)
    pos += 12
    addresses = []
    for _ in range(num_new + num_tried):
        pos += 4 + 4 + 8  # version, time, services
        ip = socket.inet_ntoa(data[pos + 12:pos + 16])
        pos += 16
        port = struct.unpack_from(">H", data, pos)[0]
        pos += 2
        pos += 16 + 8 + 4  # source, last success, attempts
        addresses.append((ip, port))
    return addresses


class AddrHub:
    """What the test node knows, and what it has passed on to whom."""

    def __init__(self, log):
        self.log = log
        # node index -> its connection to the test node
        self.peers = {}
        # (ip, port) -> CAddress, in the order the test node heard them
        self.known = {}
        # (node index, [(ip, port)]) for each addr message the test node sent
        self.sent = []

    def heard(self, index, addrs):
        """Network thread: remembers what node `index` said and passes the new addresses on to every other node."""
        fresh = []
        with mininode_lock:
            for addr in addrs:
                key = (addr.ip, addr.port)
                self.log.info("test node heard %s:%d from node%d" % (key[0], key[1], index))
                if key not in self.known:
                    self.known[key] = addr
                    fresh.append(addr)
            targets = [(i, peer) for i, peer in self.peers.items() if i != index]
        if fresh:
            for i, peer in targets:
                self.send(i, peer, fresh)

    def send(self, index, peer, addrs):
        msg = msg_addr()
        msg.addrs = list(addrs)
        peer.send_message(msg)
        keys = [(a.ip, a.port) for a in addrs]
        self.log.info("test node sends %d address(es) to node%d: %s" % (len(keys), index, ", ".join("%s:%d" % k for k in keys)))
        with mininode_lock:
            self.sent.append((index, keys))

    def send_paced(self, index, peer, addrs, spacing):
        """Sends the addresses one per message, `spacing` seconds apart."""
        for n, addr in enumerate(addrs):
            if n:
                time.sleep(spacing)
            self.send(index, peer, [addr])

    def sent_to(self, index):
        with mininode_lock:
            return {key for i, keys in self.sent for key in keys if i == index}


class AddrHubPeer(P2PInterface):
    def __init__(self, time_to_connect, hub, index):
        super().__init__(time_to_connect)
        self.hub = hub
        self.index = index

    def on_addr(self, message):
        self.hub.heard(self.index, message.addrs)


class PeersDumpTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = NUM_ANNOUNCING + 1
        self.setup_clean_chain = False

    def setup_network(self):
        # The ports depend on the port seed, which is only known once the test runs.
        extra_args = []
        for i in range(self.num_nodes):
            # A node in initial block download announces nothing, and the cached chain is old.
            args = ["-maxtipage=%d" % MAX_TIP_AGE]
            if i < NUM_ANNOUNCING:
                args.append("-externalip=%s" % announced_ip(i))
            if i == 0:
                args += ["-addnode=127.0.0.1:%d" % p2p_port(n) for n in range(1, NUM_ADDNODES + 1)]
            extra_args.append(args)
        self.extra_args = extra_args
        # No connections between the nodes beyond node0's -addnode ones.
        self.setup_nodes()

    def dump_path(self, index, name):
        return os.path.join(self.nodes[index].datadir, NetworkDirName(), name)

    def check_addnodes_in_use(self):
        info = self.nodes[0].getaddednodeinfo()
        assert_equal(len(info), NUM_ADDNODES)
        unconnected = [i["addednode"] for i in info if not i["connected"]]
        assert not unconnected, "node0 lost its -addnode connection to %s" % unconnected

    def run_test(self):
        hub = AddrHub(self.log)

        self.log.info("Wait for node0 to use all %d -addnode slots" % NUM_ADDNODES)
        wait_until(lambda: len(self.nodes[0].getaddednodeinfo()) == NUM_ADDNODES and all(i["connected"] for i in self.nodes[0].getaddednodeinfo()), timeout=120)
        for node in self.nodes:
            assert not node.getblockchaininfo()["initialblockdownload"]

        # The files written at start-up are the first point of each node's 15-minute schedule.
        mtimes = {(i, name): [os.stat(self.dump_path(i, name)).st_mtime] for i in DUMPED_NODES for name in DUMP_FILES}
        for i in DUMPED_NODES:
            assert_equal(read_peers_dat(self.dump_path(i, "peers.dat")), [])

        self.log.info("Connect the test node to node0 .. node8 and let each announce its address")
        for i in range(NUM_ANNOUNCING):
            peer = AddrHubPeer(self.nodes[i].time_to_connect, hub, i)
            hub.peers[i] = peer
            self.nodes[i].add_p2p_connection(peer)
        wait_until(lambda: len(hub.known) == NUM_ANNOUNCING, timeout=300, lock=mininode_lock)
        assert_equal(set(hub.known), {announced_address(i) for i in range(NUM_ANNOUNCING)})

        self.log.info("Connect node9 to the test node, which tells it every address it heard, one at a time")
        peer9 = AddrHubPeer(self.nodes[9].time_to_connect, hub, 9)
        hub.peers[9] = peer9
        self.nodes[9].add_p2p_connection(peer9)
        with mininode_lock:
            known = list(hub.known.values())
        hub.send_paced(9, peer9, known, ADDR_SPACING)
        assert_equal(hub.sent_to(9), {announced_address(i) for i in range(NUM_ANNOUNCING)})
        wait_until(lambda: self.node_received_addr(9), timeout=60)
        self.log.info("node9 logged receiving the addr messages from the test node")

        # Nothing has been dumped since start-up, so the files are still as they were.
        for i in DUMPED_NODES:
            assert_equal(read_peers_dat(self.dump_path(i, "peers.dat")), [])
        for key, seen in mtimes.items():
            assert_equal(os.stat(self.dump_path(*key)).st_mtime, seen[0])

        self.log.info("Ban %s on node0 and node9 for %d s, so the ban list has changed when the first dump comes" % (BAN_SUBNETS[0], BAN_TIME))
        for i in DUMPED_NODES:
            self.nodes[i].setban(BAN_SUBNETS[0], "add", BAN_TIME)

        self.log.info("Wait for two dumps of each file, with all -addnode slots in use")
        starts = {key: seen[0] for key, seen in mtimes.items()}
        checked = set()
        second_ban = False
        deadline = min(starts.values()) + 2 * DUMP_INTERVAL + DUMP_TOLERANCE + 30
        while time.time() < deadline:
            self.check_addnodes_in_use()
            for key, seen in mtimes.items():
                mtime = os.stat(self.dump_path(*key)).st_mtime
                if mtime != seen[-1]:
                    seen.append(mtime)
                    self.log.info("node%d wrote %s %.0f s after its start-up write" % (key[0], key[1], mtime - starts[key]))
            for key in mtimes:
                for period in (1, 2):
                    # Failing as soon as a write is late saves waiting for the rest.
                    if time.time() > starts[key] + period * DUMP_INTERVAL + DUMP_TOLERANCE:
                        self.check_written(mtimes, starts, key, period)
            for i in DUMPED_NODES:
                if self.dumped_in_period(mtimes, starts, (i, "peers.dat"), 1) and i not in checked:
                    self.check_dump_contents(i)
                    checked.add(i)
            if not second_ban and all(self.dumped_in_period(mtimes, starts, key, 1) for key in mtimes):
                self.log.info("Ban %s on node0 and node9 for %d s, so the ban list has changed when the second dump comes" % (BAN_SUBNETS[1], BAN_TIME))
                for i in DUMPED_NODES:
                    self.nodes[i].setban(BAN_SUBNETS[1], "add", BAN_TIME)
                second_ban = True
            if all(self.dumped_in_period(mtimes, starts, key, 2) for key in mtimes):
                break
            time.sleep(5)

        for key in mtimes:
            for period in (1, 2):
                self.check_written(mtimes, starts, key, period)
        for i in DUMPED_NODES:
            # Nothing but the periodic dump writes peers.dat.
            assert_equal(len(mtimes[(i, "peers.dat")]), 3)
            # The second dump has the same addresses.
            self.check_dump_contents(i)
        self.check_addnodes_in_use()
        self.log.info("Both files of node0 and node9 were written every %d s, with node0's %d -addnode slots in use" % (DUMP_INTERVAL, NUM_ADDNODES))

    def check_written(self, mtimes, starts, key, period):
        assert self.dumped_in_period(mtimes, starts, key, period), \
            "node%d did not write %s %d s after its start-up write (within %d s); its writes were %s s after it" % (
                key[0], key[1], period * DUMP_INTERVAL, DUMP_TOLERANCE, [round(m - starts[key]) for m in mtimes[key]])

    def dumped_in_period(self, mtimes, starts, key, period):
        """Whether the file was written `period` dump intervals after its start-up write."""
        due = starts[key] + period * DUMP_INTERVAL
        return any(abs(mtime - due) <= DUMP_TOLERANCE for mtime in mtimes[key])

    def node_received_addr(self, index):
        with open(self.dump_path(index, "debug.log"), encoding="utf-8", errors="replace") as log:
            return "received: addr (" in log.read()

    def check_dump_contents(self, index):
        addresses = read_peers_dat(self.dump_path(index, "peers.dat"))
        assert_equal(len(addresses), len(set(addresses)))
        dumped = set(addresses)
        announced = {announced_address(i) for i in range(NUM_ANNOUNCING)}
        if index == 9:
            # Everything it ever heard came from the test node.
            assert_equal(dumped, announced)
        else:
            # node0 heard from the test node about the others, and from them about themselves.
            others = announced - {announced_address(0)}
            assert others <= dumped, "node0's peers.dat lacks %s" % sorted(others - dumped)
            assert dumped <= announced, "node0's peers.dat has unexpected %s" % sorted(dumped - announced)
        self.log.info("node%d's peers.dat has %d address(es): %s" % (index, len(dumped), ", ".join("%s:%d" % a for a in sorted(dumped))))


if __name__ == '__main__':
    PeersDumpTest().main()
