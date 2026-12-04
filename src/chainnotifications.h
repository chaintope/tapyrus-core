// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_CHAINNOTIFICATIONS_H
#define TAPYRUS_CHAINNOTIFICATIONS_H

#include <notificationsinterface.h>
#include <uint256.h>

class CBlockIndex;

/** What the chain classes and the indexes publish. */
class ChainNotifications : public virtual NotificationsInterface
{
public:
    /** A valid fork with large work branches off our chain after fork_base. */
    virtual void ReportLargeWorkFork(const uint256& fork_base) = 0;
    /** An invalid chain at least 6 blocks longer than ours exists. */
    virtual void ReportInvalidChainAhead() = 0;
    /** There is neither a large-work fork nor a longer invalid chain. */
    virtual void ReportForkResolved() = 0;
    /** The tip reached height, the height -stopatheight asks the node to stop at. */
    virtual void ReportStopHeightReached(int height) = 0;
    /** The chain is loaded at start-up; tip is null when a reindex starts from nothing. */
    virtual void ReportChainLoaded(const CBlockIndex* tip) = 0;
    /** The active chain's tip is now tip. */
    virtual void ReportBlockTip(const CBlockIndex& tip) = 0;
    /** Moving the txindex out of the block tree database is percent done; 100 when finished. */
    virtual void ReportUpgradeProgress(int percent) = 0;
};

#endif // TAPYRUS_CHAINNOTIFICATIONS_H
