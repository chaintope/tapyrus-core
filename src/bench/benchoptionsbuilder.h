// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_BENCH_BENCHOPTIONSBUILDER_H
#define TAPYRUS_BENCH_BENCHOPTIONSBUILDER_H

#include <cachesettings.h>
#include <policy/policysettings.h>
#include <wallet/walletoptions.h>

/** The components' default options, for benchmarks, which run without NodeArgsManager. */
class BenchOptionsBuilder : public PolicySettings::OptionsBuilder,
                            public CacheSettings::OptionsBuilder,
                            public WalletOptionsBuilder
{
public:
    PolicySettings::Options BuildPolicyOptions() const override { return {}; }
    CacheSettings::Options BuildCacheOptions() const override { return {}; }
    bool IsWalletDisabled() const override { return false; }
    WalletOptions BuildWalletOptions() const override { return {}; }
};

#endif // TAPYRUS_BENCH_BENCHOPTIONSBUILDER_H
