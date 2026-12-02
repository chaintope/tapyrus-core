// Copyright (c) 2015-2018 The Bitcoin Core developers
// Copyright (c) 2019-2020 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_TEST_TEST_TAPYRUS_H
#define TAPYRUS_TEST_TEST_TAPYRUS_H

#include <federationparams.h>
#include <chainparams.h>
#include <chainstatemanager.h>
#include <eccverifyhandle.h>
#include <fs.h>
#include <key.h>
#include <nodeargsmanager.h>
#include <nodecontext.h>
#include <blockfilemanager.h>
#include <policy/policysettings.h>
#include <pubkey.h>
#include <random.h>
#include <scheduler.h>
#include <txdb.h>
#include <txmempool.h>
#include <consensusconstants.h>
#include <xfieldindex.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <test/test_keys_helper.h>

extern uint256 insecure_rand_seed;
extern FastRandomContext insecure_rand_ctx;

static inline void SeedInsecureRand(bool fDeterministic = false)
{
    if (fDeterministic) {
        insecure_rand_seed = uint256();
    } else {
        insecure_rand_seed = GetRandHash();
    }
    insecure_rand_ctx = FastRandomContext(insecure_rand_seed);
}

static inline uint32_t InsecureRand32() { return insecure_rand_ctx.rand32(); }
static inline uint256 InsecureRand256() { return insecure_rand_ctx.rand256(); }
static inline uint64_t InsecureRandBits(int bits) { return insecure_rand_ctx.randbits(bits); }
static inline uint64_t InsecureRandRange(uint64_t range) { return insecure_rand_ctx.randrange(range); }
static inline bool InsecureRandBool() { return insecure_rand_ctx.randbool(); }

//utility functions
CBlock getBlock();
std::string getSignedTestBlock();
std::string getTestGenesisBlockHex(const CPubKey& aggregatePubkey,
                                   const CKey& aggregatePrivkey);
void writeTestGenesisBlockToFile(const fs::path& genesisFile);
void createSignedBlockProof(CBlock &block, std::vector<unsigned char>& blockProof);
/** Friends of BlockIndexMap: add an empty entry for hash, and delete the entry for hash. */
CBlockIndex* InsertBlockIndexForTest(BlockIndexMap& block_index, const uint256& hash) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
void EraseBlockIndexForTest(BlockIndexMap& block_index, const uint256& hash) EXCLUSIVE_LOCKS_REQUIRED(cs_main);

/** Selects the federation params and file paths from args, as tapyrusd does once its config file is read. */
class TestFederationParams
{
public:
    //! @throws std::runtime_error for a -networkid out of range.
    static void Select(ArgsManager& args, TAPYRUS_OP_MODE mode);
};
// define an implicit conversion here so that uint256 may be used directly in BOOST_CHECK_*
std::ostream& operator<<(std::ostream& os, const uint256& num);

/** Basic testing setup.
 * This just configures logging and chain parameters.
 */
struct BasicTestingSetup {
    ECCVerifyHandle globalVerifyHandle;
    //! This test's arguments, which it builds the components' options from.
    NodeArgsManager m_args;
    NodeContext m_node;

    explicit BasicTestingSetup(const std::string& chainName = TAPYRUS_MODES::PROD);
    ~BasicTestingSetup();

    //! The block size limit the latest xfield sets, as the node applies it to new transactions.
    uint32_t MaxBlockSize() const;
    fs::path SetDataDir(const std::string& name);
    fs::path GetDataDir();
private:
    const fs::path m_path_root;
};

/**
 * Points g_policy_settings at settings built from the given options on top of
 * the defaults, for its lifetime.
 */
class PolicySettingsOverride
{
public:
    explicit PolicySettingsOverride(const std::vector<std::pair<std::string, std::string>>& options);
    ~PolicySettingsOverride();

private:
    const PolicySettings* const m_previous;
    std::unique_ptr<const PolicySettings> m_settings;
};

class NodeArgsManager;

/** Builds a component's options the way init does; throws the start-up error for an invalid option, which tests do not expect. */
class TestOptionsBuilder
{
public:
    static PolicySettings::Options Policy(const NodeArgsManager& args);
    static BlockFileManager::Options BlockFiles(const NodeArgsManager& args, uint32_t prune_after_height);
    static CTxMemPool::Options Mempool(const NodeArgsManager& args, bool default_consistency_checks);
};

/** Replaces a ChainstateManager's options for the life of this object, then restores the previous ones. */
class ChainstateOptionsOverride
{
public:
    /** The unit tests' coins cache size. */
    static constexpr uint64_t TEST_COIN_CACHE_USAGE{uint64_t{5000} * 300};

    /** Options built from these arguments alone, with -checkblockindex on and -par=1 (no worker threads) unless they say otherwise. */
    static ChainstateManager::Options TestOptions(const std::vector<std::pair<std::string, std::string>>& args, uint64_t coinCacheUsage = TEST_COIN_CACHE_USAGE);

    ChainstateOptionsOverride(ChainstateManager& chainman, const ChainstateManager::Options& options);
    ~ChainstateOptionsOverride();

private:
    ChainstateManager& m_chainman;
    const ChainstateManager::Options m_previous;
};

/** Testing setup that configures a complete environment.
 * Included are data directory, coins database, script check threads setup.
 */
class CConnman;
class CNode;
struct CConnmanTest {
    static void AddNode(CConnman& connman, CNode& node);
    static void ClearNodes(CConnman& connman);
};

struct TestingSetup: public BasicTestingSetup {
    /** -par for the fixture's script-check worker threads; tests that replace the options pass it again. */
    static constexpr const char* SCRIPT_CHECK_PAR{"3"};

    CScheduler scheduler;

    explicit TestingSetup(const std::string& chainName = TAPYRUS_MODES::PROD);
    ~TestingSetup();
private:
    void TearDown();
};

class CBlock;
struct CMutableTransaction;
class CScript;

//
// Testing fixture that pre-creates a
// 5-block REGTEST-mode block chain
//
struct TestChainSetup : public TestingSetup {
    TestChainSetup();

    // Create a new block with just given transactions, coinbase paying to
    // scriptPubKey, and try to add it to the current chain.
    CBlock CreateAndProcessBlock(const std::vector<CMutableTransaction>& txns,
                                 const CScript& scriptPubKey);

    //creates empty blocks and fills m_coinbase_txns with the new txids
    void refillCoinbase(int count = 10);

    //! Adds tx to the mempool with its limits bypassed; true if it was accepted as valid.
    bool AcceptToMempool(const CTransactionRef& tx);

    ~TestChainSetup(){}

    std::vector<CTransactionRef> m_coinbase_txns; // For convenience, coinbase transactions
    CKey coinbaseKey; // private/public key needed to spend coinbase transactions
};

class CTxMemPoolEntry;

struct TestMemPoolEntryHelper
{
    // Default values
    CAmount nFee;
    int64_t nTime;
    unsigned int nHeight;
    bool spendsCoinbase;
    unsigned int sigOpCost;
    LockPoints lp;

    TestMemPoolEntryHelper() :
        nFee(0), nTime(0), nHeight(1),
        spendsCoinbase(false), sigOpCost(1) { }

    CTxMemPoolEntry FromTx(const CMutableTransaction& tx);
    CTxMemPoolEntry FromTx(const CTransactionRef& tx);

    // Change the default value
    TestMemPoolEntryHelper &Fee(CAmount _fee) { nFee = _fee; return *this; }
    TestMemPoolEntryHelper &Time(int64_t _time) { nTime = _time; return *this; }
    TestMemPoolEntryHelper &Height(unsigned int _height) { nHeight = _height; return *this; }
    TestMemPoolEntryHelper &SpendsCoinbase(bool _flag) { spendsCoinbase = _flag; return *this; }
    TestMemPoolEntryHelper &SigOpsCost(unsigned int _sigopsCost) { sigOpCost = _sigopsCost; return *this; }
};

#endif //TAPYRUS_TEST_TEST_TAPYRUS_H
