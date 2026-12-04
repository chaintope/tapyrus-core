// Copyright (c) 2015-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_HTTPRPC_H
#define BITCOIN_HTTPRPC_H

#include <string>
#include <map>
#include <vector>

struct NodeContext;

/** Who may call RPCs over HTTP, which NodeArgsManager reads once at start-up. */
struct HTTPRPCOptions {
    //! -rpcuser and -rpcpassword; with no password, a random cookie is used.
    std::string user;
    std::string password;
    //! -rpcauth: <user>:<salt>$<hash> entries.
    std::vector<std::string> auth;
    //! -rpcwhitelist: <user>:<rpc 1>,<rpc 2>,... entries.
    std::vector<std::string> whitelist;
    //! -rpcwhitelistdefault: users with no -rpcwhitelist entry may call nothing.
    bool whitelist_default{false};
};

/** Start HTTP RPC subsystem.
 * Precondition; HTTP and RPC has been started.
 * Every request runs against the given node.
 */
bool StartHTTPRPC(NodeContext& node, const HTTPRPCOptions& options);
/** Interrupt HTTP RPC subsystem.
 */
void InterruptHTTPRPC();
/** Stop HTTP RPC subsystem.
 * Precondition; HTTP and RPC has been stopped.
 */
void StopHTTPRPC();

/** Start HTTP REST subsystem.
 * Precondition; HTTP and RPC has been started.
 */
bool StartREST(NodeContext& node);
/** Interrupt RPC REST subsystem.
 */
void InterruptREST();
/** Stop HTTP REST subsystem.
 * Precondition; HTTP and RPC has been stopped.
 */
void StopREST();

#endif
