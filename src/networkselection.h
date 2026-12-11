// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_NETWORKSELECTION_H
#define TAPYRUS_NETWORKSELECTION_H

#include <chainparams.h>
#include <federationparams.h>
#include <tapyrusmodes.h>
#include <utilargs.h>

#include <cstdint>
#include <exception>
#include <string>

/**
 * Selects the network tapyrusd, tapyrus-qt, tapyrus-cli and tapyrus-genesis
 * work with: the chain params for -dev, the config file's section for that
 * chain, and the federation params for -networkid, with the file paths.
 * Call it once the config file is read; Params() and FederationParams() are
 * valid after it succeeds.
 * @return false, with error set, for an unsupported chain or network id.
 */
inline const auto SelectNetworkFromArgs = [](ArgsManager& args, std::string& error) -> bool {
    const TAPYRUS_OP_MODE mode = args.GetChainMode();
    try {
        SelectParams(mode);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    args.SelectConfigNetwork(TAPYRUS_MODES::GetChainName(mode));
    uint32_t network_id;
    if (!args.GetNetworkId(mode, network_id, error)) {
        return false;
    }
    SelectFederationParams(mode, network_id, args.GetArgs("-addseeder"), args.BuildFileSystemPaths());
    return true;
};

#endif // TAPYRUS_NETWORKSELECTION_H
