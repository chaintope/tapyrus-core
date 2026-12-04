// Copyright (c) 2021 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <cachesettings.h>

#include <script/sigcache.h>

#include <algorithm>

CacheSettings::Options::Options()
    : dbCacheMiB(nDefaultDbCache), txIndex(DEFAULT_TXINDEX), maxSigCacheMiB(DEFAULT_MAX_SIG_CACHE_SIZE)
{
}

CacheSettings::CacheSettings(const OptionsBuilder& builder)
{
    const Options options = builder.BuildCacheOptions();
    int64_t nTotalCache = (options.dbCacheMiB << 20);
    nTotalCache = std::max(nTotalCache, nMinDbCache << 20); // total cache cannot be less than nMinDbCache
    nTotalCache = std::min(nTotalCache, nMaxDbCache << 20); // total cache cannot be greater than nMaxDbcache
    nBlockTreeDBCache = std::min(nTotalCache / 8, nMaxBlockDBCache << 20);
    nTotalCache -= nBlockTreeDBCache;
    nTxIndexCache = std::min(nTotalCache / 8, options.txIndex ? nMaxTxIndexCache << 20 : 0);
    nTotalCache -= nTxIndexCache;
    nCoinDBCache = std::min(nTotalCache / 2, (nTotalCache / 4) + (1 << 23)); // use 25%-50% of the remainder for disk cache
    nCoinDBCache = std::min(nCoinDBCache, nMaxCoinsDBCache << 20); // cap total coins db cache
    nTotalCache -= nCoinDBCache;
    nCoinCacheUsage = nTotalCache; // the rest goes to in-memory cache
    // If -maxsigcachesize is zero, each cache still gets the minimum of 2 elements.
    nValidationCacheBytes = std::min(std::max(int64_t{0}, options.maxSigCacheMiB / 2), MAX_MAX_SIG_CACHE_SIZE) * (size_t{1} << 20);
}
