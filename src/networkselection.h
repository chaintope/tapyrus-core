// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NETWORKSELECTION_H
#define TAPYRUS_NETWORKSELECTION_H

#include <string>

class ArgsManager;

/**
 * Selects the network tapyrusd, tapyrus-qt, tapyrus-cli and tapyrus-genesis
 * work with: the chain params for -dev, the config file's section for that
 * chain, and the federation params for -networkid, with the file paths.
 */
class NetworkSelection
{
public:
    /**
     * Call once the config file is read; Params() and FederationParams() are
     * valid after it succeeds.
     * @return false, with error set, for an unsupported chain or network id.
     */
    static bool Select(ArgsManager& args, std::string& error);
};

#endif // TAPYRUS_NETWORKSELECTION_H
