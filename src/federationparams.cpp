// Copyright (c) 2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2021 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <federationparams.h>

#include <tinyformat.h>
#include <util.h>
#include <utilargs.h>
#include <utilmemory.h>
#include <utilstrencodings.h>
#include <tapyrusmodes.h>

#include <assert.h>
#include <stdexcept>

void SetupFederationParamsOptions(ArgsManager& args)
{
    args.AddArg("-dev", "Enter regression test mode, which uses a special chain in which blocks can be solved instantly. "
                                   "This is intended for regression testing tools and app development.", true, OptionsCategory::CHAINPARAMS);
}

static std::unique_ptr<CFederationParams> globalChainFederationParams;

const CFederationParams& FederationParams()
{
    assert(globalChainFederationParams);
    return *globalChainFederationParams;
}

std::unique_ptr<CFederationParams> CreateFederationParams(const TAPYRUS_OP_MODE mode, const uint32_t networkId, const std::vector<std::string>& seeds, const FileSystemPaths& paths)
{
    return MakeUnique<CFederationParams>(mode, networkId, TAPYRUS_MODES::GetChainName(mode) + "-" + std::to_string(networkId), seeds, paths);
}

void SelectFederationParams(const TAPYRUS_OP_MODE mode, const uint32_t networkId, const std::vector<std::string>& seeds, const FileSystemPaths& paths)
{
    globalChainFederationParams = CreateFederationParams(mode, networkId, seeds, paths);
}

CFederationParams::CFederationParams(const TAPYRUS_OP_MODE mode, const uint32_t networkId, const std::string& dataDirName, const std::vector<std::string>& seeds, const FileSystemPaths& paths)
    : m_mode(mode), nNetworkId(networkId), strNetworkID(std::to_string(networkId)), dataDir(dataDirName), vSeeds(seeds), m_paths(paths, dataDirName) {

    /**
     * The message start string is designed to be unlikely to occur in normal data.
     * The characters are rarely used upper ASCII, not valid as UTF-8, and produce
     * a large 32-bit integer with any alignment.
     *
     * tapyrus message start string is 0x01 0xFF 0xF0 0x00.
     * testnet message start string is 0x75 0x9A 0x83 0x74. it is xor of mainnet header and testnet ascii codes.
     */

    uint32_t magicBytes = 33550335u + nNetworkId;
    CDataStream stream(SER_NETWORK, PROTOCOL_VERSION);
    stream << magicBytes;
    pchMessageStart[0] = stream[3];
    pchMessageStart[1] = stream[2];
    pchMessageStart[2] = stream[1];
    pchMessageStart[3] = stream[0];
}

