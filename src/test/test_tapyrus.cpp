// Copyright (c) 2011-2018 The Bitcoin Core developers
// Copyright (c) 2019-2021 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <test/test_tapyrus.h>

#include <chainparams.h>
#include <chainstatemanager.h>
#include <consensus/merkle.h>
#include <consensus/validation.h>
#include <crypto/sha256.h>
#include <federationparams.h>
#include <filesystempaths.h>
#include <consensussettings.h>
#include <genesisfile.h>
#include <genesisblock.h>
#include <issuedcolorids.h>
#include <mempoolaccept.h>
#include <nodeargsmanager.h>
#include <notificationhub.h>
#include <policy/fees.h>
#include <policy/mempoolfeelistener.h>
#include <validation.h>
#include <miner.h>
#include <net_processing.h>
#include <ui_interface.h>
#include <streams.h>
#include <rpc/rpctable.h>
#include <rpc/register.h>
#include <script/sigcache.h>
#include <xfieldindex.h>
#include <util.h>
#include <cachesettings.h>

#include <thread>
#include <fstream>
#include <stdexcept>

void CConnmanTest::AddNode(CConnman& connman, CNode& node)
{
    LOCK(connman.cs_vNodes);
    connman.vNodes.push_back(&node);
}

void CConnmanTest::ClearNodes(CConnman& connman)
{
    LOCK(connman.cs_vNodes);
    for (CNode* node : connman.vNodes) {
        delete node;
    }
    connman.vNodes.clear();
}

uint256 insecure_rand_seed = GetRandHash();
FastRandomContext insecure_rand_ctx(insecure_rand_seed);

extern bool fPrintToConsole;
extern void noui_connect();

std::ostream& operator<<(std::ostream& os, const uint256& num)
{
    os << num.ToString();
    return os;
}


// Tracks whether this fixture has an outstanding ECC_Start() to match. A
// prior test's fixture can die via an assert-triggered SIGABRT anywhere in
// its construction or body; Boost.Test's signal handler recovers by
// unwinding past both this constructor's catch block and
// ~BasicTestingSetup()'s destructor, so ECC_Stop() never runs and the flag
// is left set, telling the next fixture to call ECC_Stop() first.
static bool g_ecc_started = false;

BasicTestingSetup::BasicTestingSetup(const std::string& chainName)
    : m_path_root(fs::temp_directory_path() / "test_tapyrus" / strprintf("%lu_%i", (unsigned long)GetTime(), (int)(InsecureRandRange(1 << 30))))
{
    SHA256AutoDetect();
    RandomInit();
    if (g_ecc_started) {
        ECC_Stop();
    }
    ECC_Start();
    g_ecc_started = true;
    try {
        SetupEnvironment();
        SetupNetworking();
        m_node.cache = std::make_unique<const CacheSettings>(m_args.BuildCacheOptions());
        m_node.chainman = std::make_unique<ChainstateManager>();
        ChainstateManager& chainman = *m_node.chainman;
        {
            LOCK(cs_main);
            chainman.ValidationCaches().Resize(m_node.cache->nValidationCacheBytes);
        }
        // No subscribers: a fatal error in a test is recorded, not shown or shut down on.
        chainman.SetNotifications(&m_node.notifications);
        SelectParams(TAPYRUS_OP_MODE::PROD);
        SetDataDir("tempdir");
        TestFederationParams::Select(m_args, TAPYRUS_OP_MODE::PROD);
        writeTestGenesisBlockToFile(FederationParams().Paths().GenesisFile());
        chainman.InitConsensusSettings(std::make_unique<const ConsensusSettings>(ReadGenesisBlock(FederationParams().Paths().GenesisFile()), TAPYRUS_OP_MODE::PROD, FederationParams().NetworkId()));
        noui_connect();
        m_node.policy = std::make_unique<const PolicySettings>(TestOptionsBuilder::Policy(m_args));
        g_policy_settings = m_node.policy.get();
        chainman.InitXFieldIndex();
        chainman.InitOptions(ChainstateOptionsOverride::TestOptions({}));
        chainman.InitBlockFileManager(TestOptionsBuilder::BlockFiles(m_args, Params().PruneAfterHeight()));
        m_node.fee_estimator = std::make_unique<CBlockPolicyEstimator>();
        CTxMemPool::Options mempool_options = TestOptionsBuilder::Mempool(m_args, /*default_consistency_checks=*/true);
        mempool_options.check_ratio = 1;
        m_node.mempool = std::make_unique<CTxMemPool>(mempool_options);
        // Recreated for each test, as it holds a reference to this test's mempool.
        chainman.InitializeChainstate(*m_node.mempool);
        {
            LOCK(cs_main);
            chainman.IssuedColorIds() = CIssuedColorIds();
        }
    } catch (...) {
        // ~BasicTestingSetup() never runs for a throwing constructor, so
        // ECC_Stop() and clearing the flag must happen here.
        ECC_Stop();
        g_ecc_started = false;
        throw;
    }
}

BasicTestingSetup::~BasicTestingSetup()
{
    {
        LOCK(cs_main);
        m_node.chainman->IssuedColorIds() = CIssuedColorIds();
    }
    m_node.chainman.reset();
    fs::remove_all(m_path_root);
    ECC_Stop();
    g_ecc_started = false;
}

PolicySettingsOverride::PolicySettingsOverride(const std::vector<std::pair<std::string, std::string>>& options)
    : m_previous(g_policy_settings)
{
    NodeArgsManager args;
    for (const auto& option : options) {
        args.ForceSetArg(option.first, option.second);
    }
    m_settings = std::make_unique<const PolicySettings>(TestOptionsBuilder::Policy(args));
    g_policy_settings = m_settings.get();
}

PolicySettingsOverride::~PolicySettingsOverride()
{
    g_policy_settings = m_previous;
}

PolicySettings::Options TestOptionsBuilder::Policy(const NodeArgsManager& args)
{
    PolicySettings::Options options;
    std::string error;
    if (!args.BuildPolicyOptions(options, error)) throw std::runtime_error(error);
    return options;
}

BlockFileManager::Options TestOptionsBuilder::BlockFiles(const NodeArgsManager& args, uint32_t prune_after_height)
{
    BlockFileManager::Options options;
    std::string error;
    if (!args.BuildBlockFileOptions(prune_after_height, options, error)) throw std::runtime_error(error);
    return options;
}

CTxMemPool::Options TestOptionsBuilder::Mempool(const NodeArgsManager& args, bool default_consistency_checks)
{
    CTxMemPool::Options options;
    std::string error;
    if (!args.BuildMempoolOptions(default_consistency_checks, options, error)) throw std::runtime_error(error);
    return options;
}

ChainstateManager::Options ChainstateOptionsOverride::TestOptions(const std::vector<std::pair<std::string, std::string>>& args, uint64_t coinCacheUsage)
{
    NodeArgsManager argsManager;
    // No script-check worker threads unless asked for: none are started, and
    // checks handed to a missing queue would be dropped.
    argsManager.ForceSetArg("-par", "1");
    for (const auto& arg : args) {
        argsManager.ForceSetArg(arg.first, arg.second);
    }
    return argsManager.BuildChainstateOptions(/*default_consistency_checks=*/true, coinCacheUsage);
}

ChainstateOptionsOverride::ChainstateOptionsOverride(ChainstateManager& chainman, const ChainstateManager::Options& options)
    : m_chainman(chainman), m_previous(chainman.GetOptions())
{
    m_chainman.InitOptions(options);
}

ChainstateOptionsOverride::~ChainstateOptionsOverride()
{
    m_chainman.InitOptions(m_previous);
}

uint32_t BasicTestingSetup::MaxBlockSize() const
{
    return m_node.chainman->XFieldIndex().GetCurrentMaxBlockSize();
}

fs::path BasicTestingSetup::SetDataDir(const std::string& name)
{
    fs::path ret = m_path_root / name;
    fs::create_directories(ret);
    m_args.ForceSetArg("-datadir", ret.string());
    return ret;
}

fs::path BasicTestingSetup::GetDataDir()
{
    return m_args.GetArg("-datadir", "");
}

TestingSetup::TestingSetup(const std::string& chainName) : BasicTestingSetup(chainName)
{
    BlockIndexMap& blockIndex = m_node.chainman->BlockIndex();
        SetDataDir("tempdir");
        // Ideally we'd move all the RPC tests to the functional testing framework
        // instead of unit tests, but for now we need these here.

        RegisterAllCoreRPCCommands(tableRPC);

        // We have to run a scheduler thread to prevent ActivateBestChain
        // from blocking due to queue overrun.
        CScheduler::Function serviceLoop = std::bind(&CScheduler::serviceQueue, &scheduler);
        scheduler.m_service_thread = std::thread(&TraceThread, "scheduler", serviceLoop);
        GetMainSignals().RegisterBackgroundSignalScheduler(scheduler);
        GetMainSignals().RegisterWithMempoolSignals(*m_node.mempool);
        m_node.mempool_fee_listener = std::make_unique<MempoolFeeListener>(*m_node.mempool, *m_node.fee_estimator);

        try {
            {
                LOCK(cs_main);
                blockIndex.OpenDB(1 << 20, true, false, m_node.chainman->GetOptions().db_options);
                Chainstate& chainstate = m_node.chainman->ActiveChainstate();
                chainstate.InitCoinsDB(1 << 23, true, false);
                chainstate.InitCoinsCache();
            }
            if (!m_node.chainman->ActiveChainstate().LoadGenesisBlock()) {
                throw std::runtime_error("LoadGenesisBlock failed.");
            }
            {
                CValidationState state;
                if (!m_node.chainman->ActiveChainstate().ActivateBestChain(state, nullptr)) {
                    throw std::runtime_error(strprintf("ActivateBestChain failed. (%s)", FormatStateMessage(state)));
                }
            }
            m_node.chainman->InitOptions(ChainstateOptionsOverride::TestOptions({{"-par", SCRIPT_CHECK_PAR}}));
            m_node.chainman->StartScriptCheckWorkerThreads();
            m_node.connman = std::unique_ptr<CConnman>(new CConnman(0x1337, 0x1337)); // Deterministic randomness for tests.
            m_node.peerman.reset(new PeerManager(PeerManager::Options{}, *m_node.connman, *m_node.chainman, *m_node.mempool, scheduler, m_node.notifications));
        } catch (...) {
            // ~TestingSetup() never runs for a throwing constructor, so the
            // scheduler thread started above must be stopped here. Left
            // running, ~CScheduler()'s assert that no thread is still
            // servicing the queue fires and aborts via SIGABRT - which
            // Boost.Test's signal handler recovers from by long-jumping
            // past the rest of this stack's destructors (including
            // ECC_Stop() in ~BasicTestingSetup()), leaking
            // secp256k1_context_sign for every subsequent test.
            TearDown();
            throw;
        }
}

void TestingSetup::TearDown()
{
        BlockIndexMap& blockIndex = m_node.chainman->BlockIndex();
        scheduler.stop();
        GetMainSignals().FlushBackgroundCallbacks();
        m_node.mempool_fee_listener.reset();
        GetMainSignals().UnregisterWithMempoolSignals(*m_node.mempool);
        GetMainSignals().UnregisterBackgroundSignalScheduler();
        m_node.peerman.reset();
        m_node.connman.reset();
        m_node.chainman->UnloadBlockIndex();
        LOCK(cs_main);
        m_node.chainman->ActiveChainstate().ResetCoinsViews();
        blockIndex.CloseDB();
}

TestingSetup::~TestingSetup()
{
        TearDown();
}

CBlockIndex* InsertBlockIndexForTest(BlockIndexMap& block_index, const uint256& hash)
{
    return block_index.InsertBlockIndex(hash);
}

void EraseBlockIndexForTest(BlockIndexMap& block_index, const uint256& hash)
{
    const auto it{block_index.m_entries.find(hash)};
    if (it == block_index.m_entries.end()) return;
    delete it->second;
    block_index.m_entries.erase(it);
}

void createSignedBlockProof(CBlock &block, std::vector<unsigned char>& blockProof)
{
    CKey privKey;
    privKey.Set(validAggPrivateKey, validAggPrivateKey + 32, true);

    std::vector<unsigned char> vchSig;
    uint256 blockHash = block.GetHashForSign();

    privKey.Sign_Schnorr(blockHash, blockProof);
    return;
}

TestChainSetup::TestChainSetup() : TestingSetup(TAPYRUS_MODES::DEV)
{
    // CreateAndProcessBlock() does not support building SegWit blocks, so don't activate in these tests.
    // Generate a block chain with '5' blocks:
    coinbaseKey.MakeNewKey(true);
    CScript scriptPubKey = CScript() <<  ToByteVector(coinbaseKey.GetPubKey()) << OP_CHECKSIG;
    for (int i = 0; i < 5; i++)
    {
        std::vector<CMutableTransaction> noTxns;
        const CBlock b{CreateAndProcessBlock(noTxns, scriptPubKey)};
        assert(b.proof.size() == CPubKey::SCHNORR_SIGNATURE_SIZE);
        m_coinbase_txns.push_back(b.vtx[0]);
    }
}

//
// Create a new block with just given transactions, coinbase paying to
// scriptPubKey, and try to add it to the current chain.
//
CBlock
TestChainSetup::CreateAndProcessBlock(const std::vector<CMutableTransaction>& txns, const CScript& scriptPubKey)
{
    std::unique_ptr<CBlockTemplate> pblocktemplate;
    {
        // Held across both, so the template builds on the tip the options read.
        LOCK(cs_main);
        pblocktemplate = BlockAssembler(*m_node.chainman, *m_node.policy).CreateNewBlock(scriptPubKey);
    }
    CBlock& block = pblocktemplate->block;

    // Replace mempool-selected txns with just coinbase plus passed-in txns:
    block.vtx.resize(1);
    for (const CMutableTransaction& tx : txns)
        block.vtx.push_back(MakeTransactionRef(tx));
    // IncrementExtraNonce creates a valid coinbase and merkleRoot
    {
        LOCK(cs_main);
        unsigned int extraNonce = 0;
        IncrementExtraNonce(&block, m_node.chainman->ActiveChain().Tip(), extraNonce);
    }
    XFieldAggPubKey aggpubkeyChange;
    m_node.chainman->XFieldIndex().GetLatest(TAPYRUS_XFIELDTYPES::AGGPUBKEY, aggpubkeyChange);
    CPubKey aggpubkey(aggpubkeyChange.getPubKey());
    std::vector<unsigned char> blockProof;
    createSignedBlockProof(pblocktemplate->block, blockProof);
    assert(blockProof.size() == CPubKey::SCHNORR_SIGNATURE_SIZE);
    block.AbsorbBlockProof(blockProof, aggpubkey);
    assert(block.proof.size() == CPubKey::SCHNORR_SIGNATURE_SIZE);

    std::shared_ptr<const CBlock> shared_pblock = std::make_shared<const CBlock>(block);
    m_node.chainman->ProcessNewBlock(shared_pblock, true, nullptr);
    if(block.GetHeight() > 5)
        m_coinbase_txns.push_back(block.vtx[0]);

    return block;
}

bool TestChainSetup::AcceptToMempool(const CTransactionRef& tx)
{
    MempoolAcceptOptions opt;
    opt.bypass_limits = true;
    MempoolAcceptResult accept_result;
    LOCK(cs_main);
    return m_node.chainman->ActiveChainstate().AcceptToMemoryPool(tx, opt, accept_result) && accept_result.state.IsValid();
}

void TestChainSetup::refillCoinbase(int count) {
    CScript scriptPubKey = CScript() <<  ToByteVector(coinbaseKey.GetPubKey()) << OP_CHECKSIG;
    std::vector<CMutableTransaction> noTxns;
    for (int i = 0; i < count; i++)
    {
        CBlock b = CreateAndProcessBlock(noTxns, scriptPubKey);
    }
}

CTxMemPoolEntry TestMemPoolEntryHelper::FromTx(const CMutableTransaction &tx) {
    return FromTx(MakeTransactionRef(tx));
}

CTxMemPoolEntry TestMemPoolEntryHelper::FromTx(const CTransactionRef& tx)
{
    return CTxMemPoolEntry(tx, nFee, nTime, nHeight,
                           spendsCoinbase, sigOpCost, lp);
}

/**
 * @returns a string with the hex encoded signed genesis block.
 */
std::string getTestGenesisBlockHex(const CPubKey& aggregatePubKey, const CKey& aggregatePrivKey)
{
    CBlock genesis(createGenesisBlock(aggregatePubKey, aggregatePrivKey));

    CDataStream ss(SER_NETWORK, PROTOCOL_VERSION);
    ss << genesis;
    std::string genesis_hex = HexStr(ss.begin(), ss.end());

    return genesis_hex;
}
/**
 * @writes the hex encoded signed genesis block to a file in the given path
 */
void TestFederationParams::Select(ArgsManager& args, TAPYRUS_OP_MODE mode)
{
    args.SelectConfigNetwork(TAPYRUS_MODES::GetChainName(mode));
    uint32_t network_id;
    std::string error;
    if (!args.GetNetworkId(mode, network_id, error)) {
        throw std::runtime_error(error);
    }
    SelectFederationParams(mode, network_id, args.GetArgs("-addseeder"), args.BuildFileSystemPaths());
    FederationParams().Paths().CreateDirectories();
}

void writeTestGenesisBlockToFile(const fs::path& genesisFile)
{
    std::ofstream stream(genesisFile.string());
    CKey privKey;
    privKey.Set(validAggPrivateKey, validAggPrivateKey + 32, true);
    CPubKey pubkey;
    pubkey.Set(validAggPubKey, validAggPubKey + 33);
    stream << getTestGenesisBlockHex(pubkey, privKey);
    stream.close();
}

/**
 * @returns a block with 9 txs. It has no proofs of signed-blocks.
 */
CBlock getBlock()
{
    CBlock block;
    CDataStream stream(ParseHex("0100000090f0a9f110702f808219ebea1173056042a714bad51b916cb6800000000000005275289558f51c9966699404ae2294730c3c9f9bda53523ce50e9b95e558da2fab369f96e8680ab07da1fea2ada80e868a1ebe159bec01965b24994b2d0a6ceddb261b4d0121025700236c2890233592fcef262f4520d22af9160e3d9705855140eb2aa06c35d3000901000000010000000000000000000000000000000000000000000000000000000000000000ffffffff07044c86041b0146ffffffff0100f2052a01000000434104e18f7afbe4721580e81e8414fc8c24d7cfacf254bb5c7b949450c3e997c2dc1242487a8169507b631eb3771f2b425483fb13102c4eb5d858eef260fe70fbfae0ac00000000010000000196608ccbafa16abada902780da4dc35dafd7af05fa0da08cf833575f8cf9e836000000004a493046022100dab24889213caf43ae6adc41cf1c9396c08240c199f5225acf45416330fd7dbd022100fe37900e0644bf574493a07fc5edba06dbc07c311b947520c2d514bc5725dcb401ffffffff0100f2052a010000001976a914f15d1921f52e4007b146dfa60f369ed2fc393ce288ac000000000100000001fb766c1288458c2bafcfec81e48b24d98ec706de6b8af7c4e3c29419bfacb56d000000008c493046022100f268ba165ce0ad2e6d93f089cfcd3785de5c963bb5ea6b8c1b23f1ce3e517b9f022100da7c0f21adc6c401887f2bfd1922f11d76159cbc597fbd756a23dcbb00f4d7290141042b4e8625a96127826915a5b109852636ad0da753c9e1d5606a50480cd0c40f1f8b8d898235e571fe9357d9ec842bc4bba1827daaf4de06d71844d0057707966affffffff0280969800000000001976a9146963907531db72d0ed1a0cfb471ccb63923446f388ac80d6e34c000000001976a914f0688ba1c0d1ce182c7af6741e02658c7d4dfcd388ac000000000100000002c40297f730dd7b5a99567eb8d27b78758f607507c52292d02d4031895b52f2ff010000008b483045022100f7edfd4b0aac404e5bab4fd3889e0c6c41aa8d0e6fa122316f68eddd0a65013902205b09cc8b2d56e1cd1f7f2fafd60a129ed94504c4ac7bdc67b56fe67512658b3e014104732012cb962afa90d31b25d8fb0e32c94e513ab7a17805c14ca4c3423e18b4fb5d0e676841733cb83abaf975845c9f6f2a8097b7d04f4908b18368d6fc2d68ecffffffffca5065ff9617cbcba45eb23726df6498a9b9cafed4f54cbab9d227b0035ddefb000000008a473044022068010362a13c7f9919fa832b2dee4e788f61f6f5d344a7c2a0da6ae740605658022006d1af525b9a14a35c003b78b72bd59738cd676f845d1ff3fc25049e01003614014104732012cb962afa90d31b25d8fb0e32c94e513ab7a17805c14ca4c3423e18b4fb5d0e676841733cb83abaf975845c9f6f2a8097b7d04f4908b18368d6fc2d68ecffffffff01001ec4110200000043410469ab4181eceb28985b9b4e895c13fa5e68d85761b7eee311db5addef76fa8621865134a221bd01f28ec9999ee3e021e60766e9d1f3458c115fb28650605f11c9ac000000000100000001cdaf2f758e91c514655e2dc50633d1e4c84989f8aa90a0dbc883f0d23ed5c2fa010000008b48304502207ab51be6f12a1962ba0aaaf24a20e0b69b27a94fac5adf45aa7d2d18ffd9236102210086ae728b370e5329eead9accd880d0cb070aea0c96255fae6c4f1ddcce1fd56e014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffff02404b4c00000000001976a9142b6ba7c9d796b75eef7942fc9288edd37c32f5c388ac002d3101000000001976a9141befba0cdc1ad56529371864d9f6cb042faa06b588ac000000000100000001b4a47603e71b61bc3326efd90111bf02d2f549b067f4c4a8fa183b57a0f800cb010000008a4730440220177c37f9a505c3f1a1f0ce2da777c339bd8339ffa02c7cb41f0a5804f473c9230220585b25a2ee80eb59292e52b987dad92acb0c64eced92ed9ee105ad153cdb12d001410443bd44f683467e549dae7d20d1d79cbdb6df985c6e9c029c8d0c6cb46cc1a4d3cf7923c5021b27f7a0b562ada113bc85d5fda5a1b41e87fe6e8802817cf69996ffffffff0280651406000000001976a9145505614859643ab7b547cd7f1f5e7e2a12322d3788ac00aa0271000000001976a914ea4720a7a52fc166c55ff2298e07baf70ae67e1b88ac00000000010000000586c62cd602d219bb60edb14a3e204de0705176f9022fe49a538054fb14abb49e010000008c493046022100f2bc2aba2534becbdf062eb993853a42bbbc282083d0daf9b4b585bd401aa8c9022100b1d7fd7ee0b95600db8535bbf331b19eed8d961f7a8e54159c53675d5f69df8c014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffff03ad0e58ccdac3df9dc28a218bcf6f1997b0a93306faaa4b3a28ae83447b2179010000008b483045022100be12b2937179da88599e27bb31c3525097a07cdb52422d165b3ca2f2020ffcf702200971b51f853a53d644ebae9ec8f3512e442b1bcb6c315a5b491d119d10624c83014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffff2acfcab629bbc8685792603762c921580030ba144af553d271716a95089e107b010000008b483045022100fa579a840ac258871365dd48cd7552f96c8eea69bd00d84f05b283a0dab311e102207e3c0ee9234814cfbb1b659b83671618f45abc1326b9edcc77d552a4f2a805c0014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffffdcdc6023bbc9944a658ddc588e61eacb737ddf0a3cd24f113b5a8634c517fcd2000000008b4830450221008d6df731df5d32267954bd7d2dda2302b74c6c2a6aa5c0ca64ecbabc1af03c75022010e55c571d65da7701ae2da1956c442df81bbf076cdbac25133f99d98a9ed34c014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffffe15557cd5ce258f479dfd6dc6514edf6d7ed5b21fcfa4a038fd69f06b83ac76e010000008b483045022023b3e0ab071eb11de2eb1cc3a67261b866f86bf6867d4558165f7c8c8aca2d86022100dc6e1f53a91de3efe8f63512850811f26284b62f850c70ca73ed5de8771fb451014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffff01404b4c00000000001976a9142b6ba7c9d796b75eef7942fc9288edd37c32f5c388ac00000000010000000166d7577163c932b4f9690ca6a80b6e4eb001f0a2fa9023df5595602aae96ed8d000000008a4730440220262b42546302dfb654a229cefc86432b89628ff259dc87edd1154535b16a67e102207b4634c020a97c3e7bbd0d4d19da6aa2269ad9dded4026e896b213d73ca4b63f014104979b82d02226b3a4597523845754d44f13639e3bf2df5e82c6aab2bdc79687368b01b1ab8b19875ae3c90d661a3d0a33161dab29934edeb36aa01976be3baf8affffffff02404b4c00000000001976a9144854e695a02af0aeacb823ccbc272134561e0a1688ac40420f00000000001976a914abee93376d6b37b5c2940655a6fcaf1c8e74237988ac0000000001000000014e3f8ef2e91349a9059cb4f01e54ab2597c1387161d3da89919f7ea6acdbb371010000008c49304602210081f3183471a5ca22307c0800226f3ef9c353069e0773ac76bb580654d56aa523022100d4c56465bdc069060846f4fbf2f6b20520b2a80b08b168b31e66ddb9c694e240014104976c79848e18251612f8940875b2b08d06e6dc73b9840e8860c066b7e87432c477e9a59a453e71e6d76d5fe34058b800a098fc1740ce3012e8fc8a00c96af966ffffffff02c0e1e400000000001976a9144134e75a6fcb6042034aab5e18570cf1f844f54788ac404b4c00000000001976a9142b6ba7c9d796b75eef7942fc9288edd37c32f5c388ac00000000"), SER_NETWORK, PROTOCOL_VERSION);
    stream >> block;
    return block;
}


std::string getSignedTestBlock()
{
    /* serialized proof is :
    40eb2aa06c35d340f8f9f7e6decebb9ad19c844722c1a8af292271f942e314b8e87b295b4c5f78a0172eae9149546a78345969a9679de0f748c49f7abf6876db1c7123a27e43fcde
    */
    return
    "0100000090f0a9f110702f808219ebea1173056042a714bad51b916cb6800000000000005275289558f51c9966699404ae2294730c3c9f9bda53523ce50e9b95e558da2fab369f96e8680ab07da1fea2ada80e868a1ebe159bec01965b24994b2d0a6ceddb261b4d0121025700236c2890233592fcef262f4520d22af9160e3d9705855140eb2aa06c35d3405c5e731865e0db753c408c3cb5e51d8b7e21311ba2d1b202d220a1ab2b0dc23fbc1db8a40b7f3ce6b83dd62ff3a951740e82720f089939333aa6cbf778d93bee0901000000010000000000000000000000000000000000000000000000000000000000000000ffffffff07044c86041b0146ffffffff0100f2052a01000000434104e18f7afbe4721580e81e8414fc8c24d7cfacf254bb5c7b949450c3e997c2dc1242487a8169507b631eb3771f2b425483fb13102c4eb5d858eef260fe70fbfae0ac00000000010000000196608ccbafa16abada902780da4dc35dafd7af05fa0da08cf833575f8cf9e836000000004a493046022100dab24889213caf43ae6adc41cf1c9396c08240c199f5225acf45416330fd7dbd022100fe37900e0644bf574493a07fc5edba06dbc07c311b947520c2d514bc5725dcb401ffffffff0100f2052a010000001976a914f15d1921f52e4007b146dfa60f369ed2fc393ce288ac000000000100000001fb766c1288458c2bafcfec81e48b24d98ec706de6b8af7c4e3c29419bfacb56d000000008c493046022100f268ba165ce0ad2e6d93f089cfcd3785de5c963bb5ea6b8c1b23f1ce3e517b9f022100da7c0f21adc6c401887f2bfd1922f11d76159cbc597fbd756a23dcbb00f4d7290141042b4e8625a96127826915a5b109852636ad0da753c9e1d5606a50480cd0c40f1f8b8d898235e571fe9357d9ec842bc4bba1827daaf4de06d71844d0057707966affffffff0280969800000000001976a9146963907531db72d0ed1a0cfb471ccb63923446f388ac80d6e34c000000001976a914f0688ba1c0d1ce182c7af6741e02658c7d4dfcd388ac000000000100000002c40297f730dd7b5a99567eb8d27b78758f607507c52292d02d4031895b52f2ff010000008b483045022100f7edfd4b0aac404e5bab4fd3889e0c6c41aa8d0e6fa122316f68eddd0a65013902205b09cc8b2d56e1cd1f7f2fafd60a129ed94504c4ac7bdc67b56fe67512658b3e014104732012cb962afa90d31b25d8fb0e32c94e513ab7a17805c14ca4c3423e18b4fb5d0e676841733cb83abaf975845c9f6f2a8097b7d04f4908b18368d6fc2d68ecffffffffca5065ff9617cbcba45eb23726df6498a9b9cafed4f54cbab9d227b0035ddefb000000008a473044022068010362a13c7f9919fa832b2dee4e788f61f6f5d344a7c2a0da6ae740605658022006d1af525b9a14a35c003b78b72bd59738cd676f845d1ff3fc25049e01003614014104732012cb962afa90d31b25d8fb0e32c94e513ab7a17805c14ca4c3423e18b4fb5d0e676841733cb83abaf975845c9f6f2a8097b7d04f4908b18368d6fc2d68ecffffffff01001ec4110200000043410469ab4181eceb28985b9b4e895c13fa5e68d85761b7eee311db5addef76fa8621865134a221bd01f28ec9999ee3e021e60766e9d1f3458c115fb28650605f11c9ac000000000100000001cdaf2f758e91c514655e2dc50633d1e4c84989f8aa90a0dbc883f0d23ed5c2fa010000008b48304502207ab51be6f12a1962ba0aaaf24a20e0b69b27a94fac5adf45aa7d2d18ffd9236102210086ae728b370e5329eead9accd880d0cb070aea0c96255fae6c4f1ddcce1fd56e014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffff02404b4c00000000001976a9142b6ba7c9d796b75eef7942fc9288edd37c32f5c388ac002d3101000000001976a9141befba0cdc1ad56529371864d9f6cb042faa06b588ac000000000100000001b4a47603e71b61bc3326efd90111bf02d2f549b067f4c4a8fa183b57a0f800cb010000008a4730440220177c37f9a505c3f1a1f0ce2da777c339bd8339ffa02c7cb41f0a5804f473c9230220585b25a2ee80eb59292e52b987dad92acb0c64eced92ed9ee105ad153cdb12d001410443bd44f683467e549dae7d20d1d79cbdb6df985c6e9c029c8d0c6cb46cc1a4d3cf7923c5021b27f7a0b562ada113bc85d5fda5a1b41e87fe6e8802817cf69996ffffffff0280651406000000001976a9145505614859643ab7b547cd7f1f5e7e2a12322d3788ac00aa0271000000001976a914ea4720a7a52fc166c55ff2298e07baf70ae67e1b88ac00000000010000000586c62cd602d219bb60edb14a3e204de0705176f9022fe49a538054fb14abb49e010000008c493046022100f2bc2aba2534becbdf062eb993853a42bbbc282083d0daf9b4b585bd401aa8c9022100b1d7fd7ee0b95600db8535bbf331b19eed8d961f7a8e54159c53675d5f69df8c014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffff03ad0e58ccdac3df9dc28a218bcf6f1997b0a93306faaa4b3a28ae83447b2179010000008b483045022100be12b2937179da88599e27bb31c3525097a07cdb52422d165b3ca2f2020ffcf702200971b51f853a53d644ebae9ec8f3512e442b1bcb6c315a5b491d119d10624c83014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffff2acfcab629bbc8685792603762c921580030ba144af553d271716a95089e107b010000008b483045022100fa579a840ac258871365dd48cd7552f96c8eea69bd00d84f05b283a0dab311e102207e3c0ee9234814cfbb1b659b83671618f45abc1326b9edcc77d552a4f2a805c0014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffffdcdc6023bbc9944a658ddc588e61eacb737ddf0a3cd24f113b5a8634c517fcd2000000008b4830450221008d6df731df5d32267954bd7d2dda2302b74c6c2a6aa5c0ca64ecbabc1af03c75022010e55c571d65da7701ae2da1956c442df81bbf076cdbac25133f99d98a9ed34c014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffffe15557cd5ce258f479dfd6dc6514edf6d7ed5b21fcfa4a038fd69f06b83ac76e010000008b483045022023b3e0ab071eb11de2eb1cc3a67261b866f86bf6867d4558165f7c8c8aca2d86022100dc6e1f53a91de3efe8f63512850811f26284b62f850c70ca73ed5de8771fb451014104462e76fd4067b3a0aa42070082dcb0bf2f388b6495cf33d789904f07d0f55c40fbd4b82963c69b3dc31895d0c772c812b1d5fbcade15312ef1c0e8ebbb12dcd4ffffffff01404b4c00000000001976a9142b6ba7c9d796b75eef7942fc9288edd37c32f5c388ac00000000010000000166d7577163c932b4f9690ca6a80b6e4eb001f0a2fa9023df5595602aae96ed8d000000008a4730440220262b42546302dfb654a229cefc86432b89628ff259dc87edd1154535b16a67e102207b4634c020a97c3e7bbd0d4d19da6aa2269ad9dded4026e896b213d73ca4b63f014104979b82d02226b3a4597523845754d44f13639e3bf2df5e82c6aab2bdc79687368b01b1ab8b19875ae3c90d661a3d0a33161dab29934edeb36aa01976be3baf8affffffff02404b4c00000000001976a9144854e695a02af0aeacb823ccbc272134561e0a1688ac40420f00000000001976a914abee93376d6b37b5c2940655a6fcaf1c8e74237988ac0000000001000000014e3f8ef2e91349a9059cb4f01e54ab2597c1387161d3da89919f7ea6acdbb371010000008c49304602210081f3183471a5ca22307c0800226f3ef9c353069e0773ac76bb580654d56aa523022100d4c56465bdc069060846f4fbf2f6b20520b2a80b08b168b31e66ddb9c694e240014104976c79848e18251612f8940875b2b08d06e6dc73b9840e8860c066b7e87432c477e9a59a453e71e6d76d5fe34058b800a098fc1740ce3012e8fc8a00c96af966ffffffff02c0e1e400000000001976a9144134e75a6fcb6042034aab5e18570cf1f844f54788ac404b4c00000000001976a9142b6ba7c9d796b75eef7942fc9288edd37c32f5c388ac00000000";
}

