// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NODEARGSMANAGER_H
#define TAPYRUS_NODEARGSMANAGER_H

#include <string>

class ArgsManager;

/**
 * The node's arguments: registers every tapyrusd option with its help text
 * and default, so the node's components never read arguments themselves.
 * tapyrusd and tapyrus-qt own one for the life of the process.
 */
class NodeArgsManager
{
public:
    static constexpr bool DEFAULT_PROXYRANDOMIZE = true;
    static constexpr bool DEFAULT_REST_ENABLE = false;
    static constexpr bool DEFAULT_STOPAFTERBLOCKIMPORT = false;

    //! Registers the node's options on args.
    explicit NodeArgsManager(ArgsManager& args);

    NodeArgsManager(const NodeArgsManager&) = delete;
    NodeArgsManager& operator=(const NodeArgsManager&) = delete;

    /**
     * Selects the chain and federation params for -dev and -networkid, with
     * the file paths, and the config file's section for the chain. Call it
     * once the config file is read; Params() and FederationParams() are
     * valid after it succeeds.
     * @return false, with error set, for an unsupported chain or network id.
     */
    bool SelectNetwork(std::string& error);

private:
    ArgsManager& m_args;
};

#endif // TAPYRUS_NODEARGSMANAGER_H
