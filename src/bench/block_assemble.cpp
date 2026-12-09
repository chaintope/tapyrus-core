// Copyright (c) 2011-2018 The Bitcoin Core developers
// Copyright (c) 2019-2020 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <bench/benchoptionsbuilder.h>
#include <chainparams.h>
#include <cachesettings.h>
#include <chainstatemanager.h>
#include <coinsviewcache.h>
#include <consensus/merkle.h>
#include <consensus/validation.h>
#include <consensussettings.h>
#include <federationparams.h>
#include <genesisfile.h>
#include <mempoolaccept.h>
#include <miner.h>
#include <notificationhub.h>
#include <policy/fees.h>
#include <policy/mempoolfeelistener.h>
#include <policy/policy.h>
#include <signalsmanager.h>
#include <txdb.h>
#include <txmempool.h>
#include <utiltime.h>
#include <validation.h>
#include <validationinterface.h>
#include <tapyrusmodes.h>
#include <key_io.h>
#include <keystore.h>
#include <script/sign.h>
#include <script/signaturecreator.h>
#include <script/signaturedata.h>
#include <xfieldhistory.h>

#include <list>
#include <vector>
#include <array>
#include <thread>

static std::shared_ptr<CBlock> PrepareBlock(ChainstateManager& chainman, const CScript& coinbase_scriptPubKey)
{
    std::shared_ptr<CBlock> block;
    {
        // Held across both, so the template builds on the tip the options read.
        LOCK(cs_main);
        block = std::make_shared<CBlock>(BlockAssembler(chainman, *g_policy_settings).CreateNewBlock(coinbase_scriptPubKey)->block);
    }

    block->nTime = chainman.ActiveChain().Tip()->GetMedianTimePast() + 1;
    block->hashMerkleRoot = BlockMerkleRoot(*block);
    block->hashImMerkleRoot = BlockMerkleRoot(*block, nullptr, true);

    std::vector<unsigned char> proof;
    uint256 blockHash = block->GetHashForSign();

    CKey privKey = DecodeSecret(SIGN_BLOCK_PRIVKEY);
    assert(privKey.IsValid());
    privKey.Sign_Schnorr(blockHash, proof);

    XFieldAggPubKey aggpubkeyChange;
    chainman.XFieldHistory().GetLatest(TAPYRUS_XFIELDTYPES::AGGPUBKEY, aggpubkeyChange);

    block->AbsorbBlockProof(proof, aggpubkeyChange.getPubKey());

    return block;
}


static CTxIn MineBlock(ChainstateManager& chainman, const CScript& coinbase_scriptPubKey)
{
    auto block = PrepareBlock(chainman, coinbase_scriptPubKey);

    bool processed{chainman.ProcessNewBlock(block, true, nullptr)};
    assert(processed);

    return CTxIn{block->vtx[0]->GetHashMalFix(), 0};
}


static void AssembleBlock(benchmark::State& state)
{
    // Switch to dev so we can mine faster
    SelectParams(TAPYRUS_OP_MODE::DEV);
    // The data directory bench_tapyrus selected, with the DEV network's directory below it.
    const FileSystemPaths paths = FederationParams().Paths();
    SelectFederationParams(TAPYRUS_OP_MODE::DEV, TAPYRUS_MODES::GetDefaultNetworkId(TAPYRUS_OP_MODE::DEV), {}, paths);
    FederationParams().Paths().CreateDirectories();
    writeTestGenesisBlockToFile(FederationParams().Paths().GenesisFile());
    // Before the manager, which refers to them, so they are destroyed after it.
    NotificationHub notifications;
    CBlockPolicyEstimator fee_estimator;
    CTxMemPool mempool;
    const MempoolFeeListener fee_listener(mempool, fee_estimator);
    SignalsManager signals_manager;
    ChainstateManager chainman(signals_manager.ValidationSignals());
    chainman.InitConsensusSettings(std::make_unique<const ConsensusSettings>(ReadGenesisBlock(FederationParams().Paths().GenesisFile()), TAPYRUS_OP_MODE::DEV, FederationParams().NetworkId()));
    chainman.InitXFieldHistory();
    // The default options start no script-check worker threads, so scripts are checked on the connecting thread.
    ChainstateManager::Options chainstate_options;
    chainstate_options.nCoinCacheUsage = size_t{5000} * 300;
    chainman.InitOptions(chainstate_options);
    chainman.SetNotifications(&notifications);
    BlockFileManager::Options block_file_options;
    block_file_options.nPruneAfterHeight = Params().PruneAfterHeight();
    block_file_options.blocksDir = FederationParams().Paths().BlocksDir();
    block_file_options.dataDir = FederationParams().Paths().NetDataDir();
    chainman.InitBlockFileManager(block_file_options);
    BlockIndexMap& blockIndex = chainman.BlockIndex();
    chainman.InitializeChainstate(mempool);

    const CKey privKey(DecodeSecret(SIGN_BLOCK_PRIVKEY));
    const CPubKey pubkey(privKey.GetPubKey());
    const CKeyID keyId(pubkey.GetID());
    const CScript SCRIPT_PUB { CScript() << OP_DUP << OP_HASH160 << ToByteVector(keyId) << OP_EQUALVERIFY << OP_CHECKSIG};
    CBasicKeyStore tempKeystore;
    tempKeystore.AddKey(privKey);

    {
        LOCK(cs_main);
        chainman.ValidationCaches().Resize(CacheSettings(BenchOptionsBuilder{}).nValidationCacheBytes);
    }

    signals_manager.Start();
    {
        {
            LOCK(cs_main);
            blockIndex.OpenDB(1 << 20, true, false, chainman.GetOptions().db_options);
            Chainstate& chainstate = chainman.ActiveChainstate();
            chainstate.InitCoinsDB(1 << 23, true, false);
            chainstate.InitCoinsCache();
        }

        signals_manager.ValidationSignals().RegisterWithMempoolSignals(mempool);

        chainman.ActiveChainstate().LoadGenesisBlock();
        CValidationState state;
        chainman.ActiveChainstate().ActivateBestChain(state, nullptr);
        assert(chainman.ActiveChain().Tip() != nullptr);
    }

    // Collect some loose transactions that spend the coinbases of our mined blocks
    constexpr size_t NUM_BLOCKS{200};
    std::array<CTransactionRef, NUM_BLOCKS> txs;
    for (size_t b{0}; b < NUM_BLOCKS; ++b) {
        CMutableTransaction tx;
        tx.vin.push_back(MineBlock(chainman, SCRIPT_PUB));
        tx.vout.emplace_back(1337, SCRIPT_PUB);

        SignatureData sigdata;
        bool ret{ProduceSignature(tempKeystore, MutableTransactionSignatureCreator(&tx, 0, 1337, SIGHASH_ALL), SCRIPT_PUB, sigdata)};
        assert(ret);
        tx.vin[0].scriptSig = sigdata.scriptSig;
        txs.at(b) = MakeTransactionRef(tx);

    }
    {
        LOCK(::cs_main); // Required for ::AcceptToMemoryPool.

        for (const auto& txr : txs) {
            MempoolAcceptOptions options;
            options.bypass_limits = true;
            MempoolAcceptResult result;
            bool ret{chainman.ActiveChainstate().AcceptToMemoryPool(txr, options, result)};
            assert(ret);
        }
    }

    while (state.KeepRunning()) {
        PrepareBlock(chainman, SCRIPT_PUB);
    }

    signals_manager.Stop();
    signals_manager.ValidationSignals().FlushBackgroundCallbacks();
    signals_manager.ValidationSignals().UnregisterWithMempoolSignals(mempool);
    signals_manager.ValidationSignals().UnregisterBackgroundSignalScheduler();
}

BENCHMARK(AssembleBlock, 700);
