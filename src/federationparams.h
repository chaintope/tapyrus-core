// Copyright (c) 2014-2018 The Bitcoin Core developers
// Copyright (c) 2019-2020 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_FEDERATIONPARAMS_H
#define BITCOIN_FEDERATIONPARAMS_H

#include <memory>
#include <string>
#include <vector>
#include <map>
#include <protocol.h>
#include <streams.h>
#include <pubkey.h>
#include <filesystempaths.h>
#include <util.h>

class ArgsManager;

struct SeedSpec6 {
    uint8_t addr[16];
    uint16_t port;
};


/**
 * CFederationParams defines the base parameters (shared between bitcoin-cli and bitcoind)
 * of a given instance of the Bitcoin system.
 */
class CFederationParams
{
public:
    std::string NetworkIDString() const { return strNetworkID; }
    uint32_t NetworkId() const { return nNetworkId; }
    const CMessageHeader::MessageStartChars& MessageStart() const { return pchMessageStart; }
    const std::string& getDataDir() const { return dataDir; }
    /** Return the list of hostnames to look up for DNS seeds */
    const std::vector<std::string>& DNSSeeds() const { return vSeeds; }
    const FileSystemPaths& Paths() const { return m_paths; }
    //! The mode the node runs in: -dev selects DEV.
    TAPYRUS_OP_MODE Mode() const { return m_mode; }
    /** Expected spacing between blocks in seconds, one fixed value for every network; used only for estimates and timeouts. */
    static constexpr int64_t EXPECTED_BLOCK_TIME = 15;

    //! paths gets dataDirName below its data and blocks directories.
    CFederationParams(const TAPYRUS_OP_MODE mode, const uint32_t networkId, const std::string& dataDirName, const std::vector<std::string>& seeds, const FileSystemPaths& paths);

private:
    TAPYRUS_OP_MODE m_mode;
    uint32_t nNetworkId;
    CMessageHeader::MessageStartChars pchMessageStart;
    std::string strNetworkID;
    std::string dataDir;
    std::vector<std::string> vSeeds;
    FileSystemPaths m_paths;
};

// A pruned node keeps the last 288 blocks for relay, which must span at least an hour: ceil(3600 / 288) = 13.
static_assert(CFederationParams::EXPECTED_BLOCK_TIME >= 13, "a pruned node must keep an hour of blocks");

/**
 * Creates and returns a std::unique_ptr<CFederationParams> of the chosen chain.
 * @returns a CFederationParams* of the chosen chain.
 */
std::unique_ptr<CFederationParams> CreateFederationParams(const TAPYRUS_OP_MODE mode, const uint32_t networkId, const std::vector<std::string>& seeds, const FileSystemPaths& paths);

/**
 *Set the arguments for chainparams
 */
void SetupFederationParamsOptions(ArgsManager& args);

/**
 * Return the currently selected parameters. This won't change after app
 * startup, except for unit tests.
 */
const CFederationParams& FederationParams();

/** Sets the params returned by Params() to those for the given network. */
void SelectFederationParams(const TAPYRUS_OP_MODE mode, const uint32_t networkId, const std::vector<std::string>& seeds, const FileSystemPaths& paths);

#endif // BITCOIN_FEDERATIONPARAMS_H
