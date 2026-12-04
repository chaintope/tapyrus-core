// Copyright (c) 2021 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_CACHESETTINGS_H
#define TAPYRUS_CACHESETTINGS_H

#include <cstddef>
#include <cstdint>

//! -dbcache default (MiB)
static const int64_t nDefaultDbCache = 450;
//! max. -dbcache (MiB)
static const int64_t nMaxDbCache = sizeof(void*) > 4 ? 16384 : 1024;
//! min. -dbcache (MiB)
static const int64_t nMinDbCache = 4;
//! Max memory allocated to block tree DB specific cache, if no -txindex (MiB)
static const int64_t nMaxBlockDBCache = 2;
//! Max memory allocated to block tree DB specific cache, if -txindex (MiB)
// Unlike for the UTXO database, for the txindex scenario the leveldb cache make
// a meaningful difference: https://github.com/bitcoin/bitcoin/pull/8273#issuecomment-229601991
static const int64_t nMaxTxIndexCache = 1024;
//! Max memory allocated to coin DB specific cache (MiB)
static const int64_t nMaxCoinsDBCache = 8;
//! -txindex default
static const bool DEFAULT_TXINDEX = false;

/** How -dbcache is split between the databases' own caches and the in-memory coins cache, as Core's CacheSizes,
 *  and how much each of the two validation caches may use under -maxsigcachesize. */
class CacheSettings
{
public:
    /** The options the cache sizes come from. */
    struct Options {
        //! -dbcache, in MiB.
        int64_t dbCacheMiB;
        //! -txindex: part of the cache goes to the transaction index.
        bool txIndex;
        //! -maxsigcachesize, in MiB.
        int64_t maxSigCacheMiB;

        //! The defaults of -dbcache, -txindex and -maxsigcachesize.
        Options();
    };

    /** Builds the options from the arguments; implemented by NodeArgsManager, which keeps the argument names. */
    class OptionsBuilder
    {
    public:
        virtual Options BuildCacheOptions() const = 0;

    protected:
        ~OptionsBuilder() = default;
    };

    explicit CacheSettings(const OptionsBuilder& builder);

    int64_t nBlockTreeDBCache;
    int64_t nTxIndexCache;
    int64_t nCoinDBCache;
    //! What is left after the databases: the in-memory coins cache.
    int64_t nCoinCacheUsage;
    //! Bytes for each of the signature and script execution caches: half of -maxsigcachesize.
    size_t nValidationCacheBytes;
};

#endif // TAPYRUS_CACHESETTINGS_H
