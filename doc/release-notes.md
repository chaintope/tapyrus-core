(note: this is a temporary file, to be added-to by anybody, and moved to
release-notes at release time)

Notable changes
===============

Block validation
----------------

- A block that follows an xfield change (a new aggregate public key or
  maximum block size) is now checked against the change as soon as the
  changing block's header is known. It used to be checked against the
  changes of connected blocks only, so a correctly signed header or block
  that arrived before the block changing the key had connected was rejected
  as `bad-proof`, and the node stopped syncing it from that peer (#523).
  This applied to headers in a later `headers` message, to full and compact
  blocks, and to blocks imported out of order.

- Tapyrus allows no fork past an xfield change. A block on a branch that
  leaves the active chain below its last connected xfield change is still
  stored, but marked invalid (`bad-fork-prior-to-xfield-change`), and the node
  no longer reorganizes onto such a branch. The peer that relayed it is not
  penalised, and neither is it for the later headers of that branch, which are
  rejected as `bad-prevblk` without a ban score. Before, only the
  `invalidateblock` and `reconsiderblock` RPCs refused to go below the last
  change.
  The rule keeps a key that the federation has replaced from signing a longer
  branch from before the change. It is a consensus rule, and a node applies it
  only if it connected the change while it was running: such a node does not
  leave its branch even if the other becomes longer. A node that has not
  connected the change, such as a new node in initial block download, follows
  the longest branch, including one signed with the replaced key. `-reindex`
  does not bring a node back to the change either: it imports the blocks
  without applying the rule and then takes the branch with the most work,
  whichever side the node was on. So the rule protects the nodes that are
  online when the change connects, not the whole network, and two nodes with
  the same blocks can end on different branches depending on the order the
  blocks reached them.

- Each transaction in a block is now checked against the maximum block size
  in effect at that block's height, as the block itself already was. It used
  to be checked against the latest limit, so after a MAXBLOCKSIZE xfield
  change lowered the limit, a node could reject an earlier block that was
  valid when it was accepted, for example while reindexing.

Configuration options
---------------------

- `-reloadxfield` is deprecated and ignored, with a warning at start-up. The
  node no longer keeps the xfield changes in the block tree database: it
  rebuilds them from the block headers every time it starts. The records
  earlier versions wrote are left unread, and the next release removes them
  the first time it starts. `-reloadxfield` will be removed then too.
  To go back to an earlier version after running this one, start the
  earlier version once with `-reindex`: the xfield records it reads were
  not updated while this version ran, so it would check new blocks against
  outdated xfields.

- `-maxtxfee` now also sets the most fees that `sendrawtransaction`,
  `testmempoolaccept` and `submitpackage` accept unless `allowhighfees` is
  set, so it is a node option rather than a wallet one. An invalid value now
  stops the node at start-up even with `-disablewallet` or in a build without
  the wallet; it used to be checked only while loading a wallet. The warning
  for a very high value is shown with or without a wallet too.

- New option `-maxorphantxsize` (default: 100000) sets the largest orphan
  transaction kept in memory, capped at `-maxstandardtxsize`. Together with
  `-maxorphantx` it bounds the memory orphans use, 10 MB by default, however
  high `-maxstandardtxsize` is set.

- `-minstandardtxsize` must not exceed `-maxstandardtxsize` capped at the
  block size limit. The node now refuses to start once the block chain has
  loaded if it does, rather than starting and treating every transaction as
  non-standard. If a later MAXBLOCKSIZE xfield change lowers the limit below
  `-minstandardtxsize`, the minimum is capped at the new limit.

- Options in a `[prod]` or `[dev]` section of the configuration file now
  apply from start-up. Everything the node read before loading the block
  chain used to ignore them, including the logging, policy, cache, mempool
  and pruning options and the checks between options, while the rest of the
  node used them. For example, `bind=` in the `[dev]` section with `-listen=0`
  now stops the node at start-up, as `-bind` and `-listen=0` together always
  have. A warning is now logged when an option that applies only in its
  network's section, such as `-bind`, `-port` or `-wallet`, is set in the
  default section on dev.

- `-expectedblocktime`, added during development of this release, has been
  removed again. The expected block time is a fixed 15 seconds on every
  network and is used only for estimates and timeouts.

Updated RPCs
------------

- `gettxoutsetinfo` returns a new field, `issued_colorids_hash`: a hash of the
  issued NON_REISSUABLE and NFT colorIds, which are kept in the chainstate
  database alongside the UTXO set. `hash_serialized_3` is unchanged and still
  covers only the UTXO set, so it stays comparable with older versions. To
  check that two nodes have the same chainstate, compare both fields.

- `submitpackage` results now describe the mempool after the whole package
  has been processed. A transaction that was accepted but then removed by a
  later transaction in the same package used to be reported as accepted. It
  is now rejected with `mempool full` if a later transaction pushed it out of
  a full mempool, or with `replaced-in-package` if a later transaction
  replaced it or one of its mempool parents.

P2P
---

- When a block arrives, the node now clears outstanding requests for that
  block to every peer, not only the one that sent it. A block completed from
  one peer's compact block used to leave a request to another peer pending,
  and that peer was disconnected for a block download timeout 10 minutes or
  more later.

- A peer could run a node out of memory by sending TCP urgent data, which made
  the node keep reading from that peer after its receive queue was full. The
  node now never reads from a peer while its queue is full. All platforms were
  exposed, because the node uses `select()` on every platform. Bitcoin Core
  disclosed the same issue as CVE-2026-117350 for its non-Linux systems.

- Tor inbound peers are no longer whitelisted by `-whitelist` (CVE-2025-62860).
  A Tor peer connects from the Tor daemon's address, so a range covering it,
  such as 127.0.0.1 or a container network, whitelisted every Tor peer: they
  could not be banned, their policy-rejected transactions were relayed, and
  they got inventory without the trickle delay. The node now listens for Tor
  on a separate onion bind, `-bind=<addr>[:<port>]=onion`, by default
  127.0.0.1 at the P2P port + 1 (2358, dev 12384), and never applies
  `-whitelist` to peers arriving there. A hidden service set up by hand in
  torrc should forward to this port; see `doc/tor.md`.

- When `-listenonion` forwards to a clearnet `-bind` because no onion bind is
  given, the node refuses to start if a `-whitelist` range covers an address
  Tor connects from: the `-proxy` or `-onion` address, 127.0.0.1, ::1 or the
  `-torcontrol` address. Add an onion bind, narrow the range, or use
  `-listenonion=0`. In other setups, such as the default one with an onion
  bind, the node logs a warning to debug.log, as Tor peers then reach a clearnet port only
  through an onion service set up by hand in torrc.

- `-listenonion` now asks Tor for a v3 onion service. It used to ask for v2,
  which Tor 0.4.6 and later reject, so no automatic onion service was
  created on any current Tor. The key is kept in `onion_v3_private_key`, and
  the old `onion_private_key` file is no longer used. A v3 address can't be
  advertised to peers until addrv2 (BIP155) is supported, so the node only
  logs it.

- With `-listenonion`, the node refuses to start when it can't bind the
  address its onion service forwards to, rather than let Tor forward peers
  to a port another program owns. It also refuses an onion bind on the port
  of a `-bind` or `-whitebind` on the same or a wildcard address, and
  `-port=65535` when an onion bind needs the P2P port + 1. It warns when the
  onion service forwards to a clearnet `-bind`, where Tor peers arrive
  untagged, and when every `-bind` is an onion bind.

- `-onion` now reaches v3 `.onion` names given to `-connect` or `-addnode`.
  They used to go only through `-proxy`, so a node with just `-onion` could
  not connect to them. A `.onion` name is never looked up in DNS, and
  `-noonion` now blocks v3 names too.

Downgrading warning
-------------------

- Block and undo file positions in the block index database are now stored
  as 64-bit values. Undo files (`rev*.dat`) have no size limit, and a
  position past 4 GiB used to wrap around and corrupt the undo data. The
  values use a variable-length encoding, so an existing block index is read
  unchanged and no reindex is needed to upgrade.

  This only works in one direction once an undo file has grown past 4 GiB.
  The block index then holds a position that versions without this change
  cannot read, and those versions will refuse to start against it. To move
  such a node back to an older version, start the older version with
  `-reindex`. Undo files normally stay far below 4 GiB, and a node whose
  undo files all do can be downgraded as before.
