// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_BLOCKINDEXMAP_H
#define TAPYRUS_BLOCKINDEXMAP_H

#include <cs_main.h>
#include <hasher.h>
#include <sync.h>
#include <uint256.h>
#include <xfieldindex.h>

#include <cassert>
#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

class CBlock;
class CBlockFileInfo;
class CBlockHeader;
class CBlockIndex;
class CBlockTreeDB;
struct DBOptions;

typedef std::unordered_map<uint256, CBlockIndex*, BlockHasher> BlockMap;

/**
 * The block index: every block header we know of, in memory and in the block
 * tree database, as the index part of Bitcoin Core's BlockManager. It changes
 * with the chain, so it is guarded by cs_main.
 *
 * An entry's hash, height, times, and parent and skip pointers never change once
 * it is in the map, so they can be read after a lookup that takes only
 * m_cs_blockindexmap, without cs_main.
 */
class BlockIndexMap
{
public:
    BlockIndexMap();
    ~BlockIndexMap();

    /** Every block header we know of, by hash. */
    const BlockMap& Entries() const EXCLUSIVE_LOCKS_REQUIRED(cs_main) { return m_entries; }

    /** The headers in the index that change an xfield; readable without cs_main. */
    const CXFieldIndex& XFieldIndex() const { return m_xfield_index; }
    /** Sets the xfield values that apply before any change, from the genesis block. */
    void InitXFieldIndex(const CBlock& genesis);
    /** Follows the active tip, which decides the latest xfield values. */
    void SetXFieldTip(const CBlockIndex* tip);
    /** Takes out the xfield change of a block found invalid. */
    void ForgetXFieldChange(const CBlockIndex& index) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Puts back the xfield changes of blocks no longer marked invalid. They go back lowest first,
     *  as each change is judged against the value after its parent, which an ancestor's change decides. */
    void RestoreXFieldChanges(std::vector<const CBlockIndex*> indexes) EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    CBlockIndex* LookupBlockIndex(const uint256& hash) const EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Finds an entry without cs_main; only its hash, height, times, and parent and skip
     *  pointers may then be read without cs_main. Entries are deleted only by Unload(), during
     *  start-up before anything outside validation reads the index, so the entry stays valid. */
    const CBlockIndex* LookupBlockIndexShared(const uint256& hash) const;

    /** Adds a header unless it is known; returns its entry.
     *  A header with a known parent that changes an xfield is added to the xfield index. */
    CBlockIndex* AddToBlockIndex(const CBlockHeader& block) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Marks pindex to be written to the block tree database at the next flush. */
    void MarkDirty(CBlockIndex* pindex) EXCLUSIVE_LOCKS_REQUIRED(cs_main) { m_dirty.insert(pindex); }
    /** Writes the dirty entries, with the given block file info, in one synced batch; then forgets them. */
    bool WriteDirty(const std::vector<std::pair<int, const CBlockFileInfo*>>& files, int last_file) EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    /** Records that child has its transactions but waits for those of parent or an ancestor. */
    void AddUnlinked(CBlockIndex* parent, CBlockIndex* child) EXCLUSIVE_LOCKS_REQUIRED(cs_main) { m_unlinked.emplace(parent, child); }
    /** Removes and returns the children waiting for parent. */
    std::vector<CBlockIndex*> TakeUnlinkedChildren(CBlockIndex* parent) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Stops pindex waiting for its parent; pruning calls it once the block's data is gone. */
    void RemoveUnlinked(const CBlockIndex* pindex) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Whether pindex waits for its parent. */
    bool IsUnlinked(const CBlockIndex* pindex) const EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** How many blocks wait for a parent. */
    size_t UnlinkedCount() const EXCLUSIVE_LOCKS_REQUIRED(cs_main) { return m_unlinked.size(); }

    /** Opens the block tree database, replacing one already open; wipe empties it first. */
    void OpenDB(size_t cache_size, bool in_memory, bool wipe, const DBOptions& db_options) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** Closes the block tree database. */
    void CloseDB() EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    /** The block tree database; open between OpenDB and CloseDB. */
    CBlockTreeDB& DB() const EXCLUSIVE_LOCKS_REQUIRED(cs_main) { assert(m_db); return *m_db; }

    /**
     * Loads the index from the block tree database and links it: chain transaction counts,
     * unlinked blocks, failed children, skip pointers and the xfield changes
     * of headers not marked invalid.
     * @param[out] vSortedByHeight every entry, lowest height first
     */
    bool LoadBlockIndex(std::vector<CBlockIndex*>& vSortedByHeight) EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    /** Deletes every entry and forgets the unlinked and dirty ones and the xfield changes; the database stays open. */
    void Unload() EXCLUSIVE_LOCKS_REQUIRED(cs_main);

private:
    /** Create a new block index entry for a given block hash. The caller holds m_cs_blockindexmap exclusively. */
    CBlockIndex* InsertBlockIndex(const uint256& hash) EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    //! Test only, defined in the test library: adds an empty entry for hash, with no header.
    friend CBlockIndex* InsertBlockIndexForTest(BlockIndexMap& block_index, const uint256& hash) EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    //! Test only, defined in the test library: deletes the entry for hash.
    friend void EraseBlockIndexForTest(BlockIndexMap& block_index, const uint256& hash) EXCLUSIVE_LOCKS_REQUIRED(cs_main);

    /** Inserts, loading and Unload() also take m_cs_blockindexmap exclusively, for as long as a
     *  new entry's fixed fields are being set. */
    BlockMap m_entries GUARDED_BY(cs_main);
    /** Lets LookupBlockIndexShared() find entries without cs_main. Writers hold cs_main as well,
     *  so code under cs_main may read the map without it. A leaf lock. */
    mutable SharedMutex m_cs_blockindexmap;
    /** All pairs A->B, where A (or one of its ancestors) misses transactions, but B has transactions.
     * Pruned nodes may have entries where B is missing data.
     */
    std::multimap<CBlockIndex*, CBlockIndex*> m_unlinked GUARDED_BY(cs_main);
    /** Entries changed since the last write to the database. */
    std::set<CBlockIndex*> m_dirty GUARDED_BY(cs_main);
    std::unique_ptr<CBlockTreeDB> m_db GUARDED_BY(cs_main);

    //! Points into m_entries' entries, so it follows them as they are added, loaded and deleted.
    CXFieldIndex m_xfield_index;
};

#endif // TAPYRUS_BLOCKINDEXMAP_H
