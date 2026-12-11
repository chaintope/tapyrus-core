// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_INIT_H
#define BITCOIN_INIT_H

#include <memory>
#include <string>
#include <util.h>

class CScheduler;
class CWallet;
class NodeArgsManager;
struct NodeContext;

namespace boost
{
class thread_group;
} // namespace boost

/** Interrupt threads */
void Interrupt(NodeContext& node);
void Shutdown(NodeContext& node);
//!Initialize the logging infrastructure
void InitLogging(const NodeArgsManager& args);

/** Initialize bitcoin core: Basic context setup.
 *  @note This can be done before daemonization. Shutdown() handles a failure here as at any other step.
 *  @pre Parameters should be parsed and config file should be read.
 */
bool AppInitBasicSetup(NodeContext& node, const NodeArgsManager& args);
/**
 * Initialization: parameter interaction.
 * @note This can be done before daemonization. Shutdown() handles a failure here as at any other step.
 * @pre Parameters should be parsed and config file should be read, AppInitBasicSetup should have been called.
 */
bool AppInitParameterInteraction(NodeContext& node, const NodeArgsManager& args);
/**
 * Initialization sanity checks: ecc init, sanity checks, dir lock.
 * @note This can be done before daemonization. Shutdown() handles a failure here as at any other step.
 * @pre Parameters should be parsed and config file should be read, AppInitParameterInteraction should have been called.
 */
bool AppInitSanityChecks();
/**
 * Lock bitcoin core data directory.
 * @note This should only be done after daemonization. Shutdown() handles a failure here as at any other step.
 * @pre Parameters should be parsed and config file should be read, AppInitSanityChecks should have been called.
 */
bool AppInitLockDataDirectory();
/**
 * Bitcoin core main initialization.
 * @note This should only be done after daemonization. Call Shutdown() if this function fails.
 * @pre Parameters should be parsed and config file should be read, AppInitLockDataDirectory should have been called.
 */
bool AppInitMain(NodeContext& node, const NodeArgsManager& args);

/** Returns licensing information (for -version) */
std::string LicenseInfo();

/** Returns combined ciopyright message with Bitcoin and Tapyrus */
std::string CopyrightInfo();
#endif // BITCOIN_INIT_H
