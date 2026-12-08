// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2018-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_INIT_H
#define BITCOIN_INIT_H

#include <string>
#include <vector>

class NodeArgsManager;
struct NodeContext;

// The node's start-up and shutdown, shared by tapyrusd and tapyrus-qt, in the order they run.
// Each step reports its own failure and returns false; none names the thread it runs on.

/** Phase 1: networking, the out-of-memory handler, and the SHA256, RNG and ECC self-tests. */
bool CheckProcess();

/** Phase 2, once the command line is parsed: the data directory, the config files, the network, and
 *  the directories, created with -sysperms applied. error is what to show the user. */
bool LoadConfiguration(NodeArgsManager& args, std::string& error);
/** Where the node logs and how; the log file opens with TakeOverDataDirectory(). */
void InitLogging(const NodeArgsManager& args);
/** The option checks, the paths given explicitly, every component's options (built once, so an invalid
 *  one is reported now), the genesis block's bytes, a probe of the data directory, and the signal handlers. */
bool CheckBeforeStart(NodeContext& node, const NodeArgsManager& args, std::vector<unsigned char>& genesis_block);
/** Holds the data directory's lock until exit, writes the pid file, opens debug.log and verifies the wallet files; after daemonizing. */
bool TakeOverDataDirectory(NodeContext& node, const NodeArgsManager& args);

/** Phase 3: builds and starts the node's components, then the wallets, then marks the node running. A failure,
 *  or a shutdown requested meanwhile, returns false; other exceptions are left to the caller. */
bool AppInitComponents(NodeContext& node, const NodeArgsManager& args, const std::vector<unsigned char>& genesis_block);

/** Phase 5: stops the HTTP server taking requests and tells every component why the node shuts down. */
void Interrupt(NodeContext& node);
/** Stops the components in the reverse of their start order and persists their state. */
void Shutdown(NodeContext& node);

/** Returns licensing information (for -version) */
std::string LicenseInfo();
/** Returns combined ciopyright message with Bitcoin and Tapyrus */
std::string CopyrightInfo();

#endif // BITCOIN_INIT_H
