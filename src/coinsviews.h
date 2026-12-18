// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_COINSVIEWS_H
#define TAPYRUS_COINSVIEWS_H

#include <coinsview.h>
#include <coinsviewcache.h>
#include <sync.h>

#include <cstddef>
#include <memory>

class CCoinsViewDB;
class ChainNotifications;
class CIssuedColorIds;
struct CoinsViewOptions;
struct DBOptions;

/**
 * Shuts the node down on LevelDB read errors from the chainstate, reporting
 * them through the chain's notifications.
*/
class CCoinsViewErrorCatcher final : public CCoinsViewBacked
{
public:
    CCoinsViewErrorCatcher(CCoinsView* view, ChainNotifications& notifications) : CCoinsViewBacked(view), m_notifications(notifications) {}
    bool GetCoin(const COutPoint &outpoint, Coin &coin) const override;
    // Writes do not need similar protection, as failure to write is handled by the caller.

private:
    ChainNotifications& m_notifications;
};

/**
 * The coins database of a chainstate, the read-error catcher over it and the
 * in-memory cache on top, as Core's CoinsViews. The cache is created later than
 * the database, once ReplayBlocks has made the database consistent.
 */
class CoinsViews
{
public:
    CoinsViews(CIssuedColorIds& issuedColorIds, size_t cache_size_bytes, bool in_memory, bool should_wipe, const DBOptions& db_options, const CoinsViewOptions& options, ChainNotifications& notifications);
    //! Defined in the .cpp, so this header needs only a forward declaration of CCoinsViewDB.
    ~CoinsViews();

    //! The members below are guarded by the owning Chainstate's m_cs_utxo, which this class cannot name.
    void InitCache();

    std::unique_ptr<CCoinsViewDB> m_dbview;
    CCoinsViewErrorCatcher m_catcherview;
    std::unique_ptr<CCoinsViewCache> m_cacheview;
};

#endif // TAPYRUS_COINSVIEWS_H
