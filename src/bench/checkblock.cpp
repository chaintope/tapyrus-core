// Copyright (c) 2016-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <bench/benchoptionsbuilder.h>

#include <chainparams.h>
#include <chainstatemanager.h>
#include <validationinterface.h>
#include <shutdownstatus.h>
#include <checkblock.h>
#include <consensussettings.h>
#include <notificationhub.h>
#include <federationparams.h>
#include <genesisfile.h>
#include <validation.h>
#include <streams.h>
#include <txmempool.h>
#include <consensus/validation.h>

namespace block_bench {
#include <bench/data/block413567.raw.h>
} // namespace block_bench

// These are the two major time-sinks which happen after we have fully received
// a block off the wire, but before we can relay the block on to peers using
// compact block relay.

static void DeserializeBlockTest(benchmark::State& state)
{
    CDataStream stream((const char*)block_bench::block413567,
            (const char*)&block_bench::block413567[sizeof(block_bench::block413567)],
            SER_NETWORK, PROTOCOL_VERSION);
    char a = '\0';
    stream.write(&a, 1); // Prevent compaction

    while (state.KeepRunning()) {
        CBlock block;
        stream >> block;
        assert(stream.Rewind(sizeof(block_bench::block413567)));
    }
}

static void DeserializeAndCheckBlockTest(benchmark::State& state)
{
    CDataStream stream((const char*)block_bench::block413567,
            (const char*)&block_bench::block413567[sizeof(block_bench::block413567)],
            SER_NETWORK, PROTOCOL_VERSION);
    char a = '\0';
    stream.write(&a, 1); // Prevent compaction

    const auto chainParams = CreateChainParams(TAPYRUS_OP_MODE::PROD);
    const BenchOptionsBuilder builder;
    // Before the manager, which refers to them, so they are destroyed after it.
    NotificationHub notifications;
    CTxMemPool mempool{builder};
    const ShutdownStatus shutdown_status;
    CMainSignals signals;
    ChainstateManager chainman(builder, FederationParams(), ReadGenesisBlock(FederationParams().Paths().GenesisFile()), mempool,
                               notifications, shutdown_status, signals);

    while (state.KeepRunning()) {
        CBlock block; // Note that CBlock caches its checked state, so we need to recreate it here
        stream >> block;
        assert(stream.Rewind(sizeof(block_bench::block413567)));

        CValidationState validationState;
        // The block's parent is not indexed: it is checked with the genesis values.
        assert(CheckBlock(block, validationState, *chainman.RulesToVerifyBlock(uint256())));
    }
}

BENCHMARK(DeserializeBlockTest, 130);
BENCHMARK(DeserializeAndCheckBlockTest, 160);
