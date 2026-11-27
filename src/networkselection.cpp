// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <networkselection.h>

#include <chainparams.h>
#include <federationparams.h>
#include <tapyrusmodes.h>
#include <utilargs.h>

#include <cstdint>
#include <exception>

bool NetworkSelection::Select(ArgsManager& args, std::string& error)
{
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
}
