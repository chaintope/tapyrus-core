// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_XFIELDINDEX_H
#define TAPYRUS_XFIELDINDEX_H

#include <primitives/xfieldvalues.h>
#include <sync.h>
#include <uint256.h>

#include <cstdint>
#include <map>
#include <variant>
#include <vector>

class CBlock;
class CBlockIndex;
class UniValue;

/**
 * The headers in the block index that change an xfield, by xfield type and
 * height. It points into BlockIndexMap's entries and reads each value from the
 * header, so a change is known as soon as its header is accepted, whether or
 * not its block is connected yet.
 *
 * The value after a block is the latest change among its ancestors; the
 * genesis values apply before any change. The map finds the latest changes at
 * or below the block's height, and the block's ancestor at that height picks the
 * one on the block's branch. The latest values are those after the active tip.
 *
 * It has its own lock, so the tip values can be read without cs_main.
 */
class CXFieldIndex
{
public:
    /** A change as the active chain applies it: the value, the height it applies from and the header that made it. */
    struct Change {
        XFieldData value;
        int32_t height{0};
        uint256 blockHash;
    };

    /** Sets the values that apply before any change: genesis's aggregate key and the default max block size. */
    void Init(const CBlock& genesis);

    /** Adds the header if its xfield changes the value after its parent. Returns whether it was added. */
    bool Add(const CBlockIndex& index);
    /** Removes the header's change, as when its block is found invalid. */
    void Remove(const CBlockIndex& index);
    /** Sets the active tip, which decides the latest values; null before the chain is loaded. Must stay in the block index while set. */
    void SetTip(const CBlockIndex* tip);
    /** Forgets every change and the tip; the genesis values are kept. */
    void Clear();

    /** The value of this type for a block on prev; the genesis value when prev is null. */
    XFieldData ValueAfter(TAPYRUS_XFIELDTYPES type, const CBlockIndex* prev) const;

    /** The value of this type after the active tip. */
    template <typename T>
    void GetLatest(TAPYRUS_XFIELDTYPES type, T& xfieldval) const
    {
        READ_LOCK(m_mutex);
        xfieldval = std::get<T>(ValueAfterLocked(type, m_tip));
    }

    /** The maximum block size after the active tip. */
    uint32_t GetCurrentMaxBlockSize() const;
    /** The maximum number of signature check operations in a block after the active tip (network rule). */
    uint32_t GetMaxBlockSigops() const;
    /** The height the last change on the active chain applies from; the chain may not be rewound below it. */
    int32_t GetReorgHeight() const;

    /** The changes on the active chain, genesis first. */
    std::vector<Change> ActiveChanges(TAPYRUS_XFIELDTYPES type) const;
    /** The active chain's changes as [{value: height}, ...] for getblockchaininfo. */
    void ToUniValue(TAPYRUS_XFIELDTYPES type, UniValue* xfieldChanges) const;

private:
    XFieldData ValueAfterLocked(TAPYRUS_XFIELDTYPES type, const CBlockIndex* prev) const SHARED_LOCKS_REQUIRED(m_mutex);
    XFieldData GenesisValue(TAPYRUS_XFIELDTYPES type) const SHARED_LOCKS_REQUIRED(m_mutex);
    std::vector<Change> ActiveChangesLocked(TAPYRUS_XFIELDTYPES type) const SHARED_LOCKS_REQUIRED(m_mutex);
    //! Recomputes m_reorg_height after the tip or the changes moved.
    void UpdateReorgHeightLocked() EXCLUSIVE_LOCKS_REQUIRED(m_mutex);

    mutable SharedMutex m_mutex;
    //! Per type, the headers that change it, by their height; sibling headers can share a height.
    std::map<TAPYRUS_XFIELDTYPES, std::multimap<int32_t, const CBlockIndex*>> m_changes GUARDED_BY(m_mutex);
    XFieldAggPubKey m_genesis_aggpubkey GUARDED_BY(m_mutex);
    XFieldMaxBlockSize m_genesis_max_block_size GUARDED_BY(m_mutex);
    uint256 m_genesis_hash GUARDED_BY(m_mutex);
    const CBlockIndex* m_tip GUARDED_BY(m_mutex){nullptr};
    //! GetReorgHeight(), kept current as the tip and the changes move.
    int32_t m_reorg_height GUARDED_BY(m_mutex){0};
};

#endif // TAPYRUS_XFIELDINDEX_H
