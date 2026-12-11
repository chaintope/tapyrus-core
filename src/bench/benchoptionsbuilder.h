// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_BENCH_BENCHOPTIONSBUILDER_H
#define TAPYRUS_BENCH_BENCHOPTIONSBUILDER_H

#include <blockfilemanager.h>
#include <cachesettings.h>
#include <chainparams.h>
#include <chainstatemanager.h>
#include <federationparams.h>
#include <policy/policysettings.h>
#include <wallet/walletoptions.h>
#include <txmempool.h>

/** The components' default options, for benchmarks, which run without NodeArgsManager. */
class BenchOptionsBuilder : public PolicySettings::OptionsBuilder,
                            public CacheSettings::OptionsBuilder,
                            public WalletOptionsBuilder,
                            public ChainstateManager::OptionsBuilder,
                            public BlockFileManager::OptionsBuilder,
                            public CTxMemPool::OptionsBuilder
{
public:
    PolicySettings::Options BuildPolicyOptions() const override { return {}; }
    CacheSettings::Options BuildCacheOptions() const override { return {}; }
    bool IsWalletDisabled() const override { return false; }
    WalletOptions BuildWalletOptions() const override { return {}; }
    //! No script-check worker threads, so scripts are checked on the connecting thread.
    ChainstateManager::Options BuildChainstateOptions() const override
    {
        ChainstateManager::Options options;
        options.nCoinCacheUsage = uint64_t{5000} * 300;
        options.validation_cache_bytes = CacheSettings(*this).nValidationCacheBytes;
        return options;
    }
    //! No pruning, in the selected federation's directories.
    BlockFileManager::Options BuildBlockFileOptions() const override
    {
        BlockFileManager::Options options;
        options.nPruneAfterHeight = Params().PruneAfterHeight();
        options.blocksDir = FederationParams().Paths().BlocksDir();
        options.dataDir = FederationParams().Paths().NetDataDir();
        return options;
    }
    CTxMemPool::Options BuildMempoolOptions() const override { return {}; }
};

#endif // TAPYRUS_BENCH_BENCHOPTIONSBUILDER_H
