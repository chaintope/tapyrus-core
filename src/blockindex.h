// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2020 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_BLOCKINDEX_H
#define TAPYRUS_BLOCKINDEX_H

#include <consensusconstants.h>
#include <arith_uint256.h>
#include <diskblockpos.h>
#include <primitives/block.h>
#include <tinyformat.h>
#include <uint256.h>
#include <utilstrencodings.h>

#include <atomic>
#include <stdint.h>
#include <string>

enum BlockStatus: uint32_t {
    //! Unused.
    BLOCK_VALID_UNKNOWN      =    0,

    //! Parsed, version ok, hash satisfies claimed PoW, 1 <= vtx count <= max, timestamp not in future
    BLOCK_VALID_HEADER       =    1,

    //! All parent headers found, difficulty matches, timestamp >= median previous, checkpoint. Implies all parents
    //! are also at least TREE.
    BLOCK_VALID_TREE         =    2,

    /**
     * Only first tx is coinbase, 2 <= coinbase input script length <= 100, transactions valid, no duplicate txids,
     * sigops, size, merkle root. Implies all parents are at least TREE but not necessarily TRANSACTIONS. When all
     * parent blocks also have TRANSACTIONS, CBlockIndex::nChainTx will be set.
     */
    BLOCK_VALID_TRANSACTIONS =    3,

    //! Outputs do not overspend inputs, no double spends, coinbase output ok, no immature coinbase spends, BIP30.
    //! Implies all parents are also at least CHAIN.
    BLOCK_VALID_CHAIN        =    4,

    //! Scripts & signatures ok. Implies all parents are also at least SCRIPTS.
    BLOCK_VALID_SCRIPTS      =    5,

    //! All validity bits.
    BLOCK_VALID_MASK         =   BLOCK_VALID_HEADER | BLOCK_VALID_TREE | BLOCK_VALID_TRANSACTIONS |
                                 BLOCK_VALID_CHAIN | BLOCK_VALID_SCRIPTS,

    BLOCK_HAVE_DATA          =    8, //!< full block available in blk*.dat
    BLOCK_HAVE_UNDO          =   16, //!< undo data available in rev*.dat
    BLOCK_HAVE_MASK          =   BLOCK_HAVE_DATA | BLOCK_HAVE_UNDO,

    BLOCK_FAILED_VALID       =   32, //!< stage after last reached validness failed
    BLOCK_FAILED_CHILD       =   64, //!< descends from failed block
    BLOCK_FAILED_MASK        =   BLOCK_FAILED_VALID | BLOCK_FAILED_CHILD,
};

/** The block chain is a tree shaped structure starting with the
 * genesis block at the root, with each block potentially having multiple
 * candidates to be the next block. A blockindex may have multiple pprev pointing
 * to it, but at most one of them can be part of the currently active branch.
 */
class CBlockIndex;

/**
 * Where a block's data and its undo data are stored. BlockFileManager writes them
 * when it stores or prunes the block; anyone may read them without cs_main. A
 * position of 0 means "not stored", as a stored one always follows a record header.
 */
class BlockStoragePositions
{
public:
    BlockStoragePositions() = default;
    //! Copies the values, so CBlockIndex stays copyable.
    BlockStoragePositions(const BlockStoragePositions& other);
    BlockStoragePositions& operator=(const BlockStoragePositions& other);

    //! Null when the block's data is not stored.
    CDiskBlockPos BlockPos() const;
    //! Null when the block's undo data is not stored.
    CDiskBlockPos UndoPos() const;

private:
    friend class BlockFileManager;
    friend class CDiskBlockIndex;
    //! Test only, defined by the tests that use it.
    friend void SetBlockStorageForTest(CBlockIndex& index, int32_t file, uint64_t data_pos, uint64_t undo_pos);

    int32_t File() const { return m_file.load(); }
    //! Stores the file before the position, so a reader that sees the position sees its file. No undo data yet.
    void SetBlockPos(const CDiskBlockPos& pos);
    void SetUndoPos(uint64_t pos) { m_undo_pos.store(pos); }
    //! Prune: the positions only. The file is kept, so a reader racing the prune never pairs a position with another file.
    void Clear();
    //! As the block tree database holds them.
    void Load(int32_t file, uint64_t data_pos, uint64_t undo_pos);

    std::atomic<int32_t> m_file{0};
    std::atomic<uint64_t> m_data_pos{0};
    std::atomic<uint64_t> m_undo_pos{0};
};

class CBlockIndex
{
public:
    //! pointer to the hash of the block, if any. Memory is owned by this CBlockIndex
    const uint256* phashBlock;

    //! pointer to the index of the predecessor of this block
    CBlockIndex* pprev;

    //! pointer to the index of some further predecessor of this block
    CBlockIndex* pskip;

    //! height of the entry in the chain. The genesis block has height 0
    int nHeight;

    //! Where the block and its undo data are stored, in blk?????.dat and rev?????.dat; read without cs_main.
    BlockStoragePositions m_storage;

    //! Number of transactions in this block.
    //! Note: in a potential headers-first mode, this number cannot be relied upon
    unsigned int nTx;

    //! (memory only) Number of transactions in the chain up to and including this block.
    //! This value will be non-zero only if and only if transactions for this block and all its parents are available.
    //! Change to 64-bit type when necessary; won't happen before 2030
    unsigned int nChainTx;

    //! Verification status of this block. See enum BlockStatus
    uint32_t nStatus;

    //! block header
    int32_t nFeatures;
    uint256 hashMerkleRoot;
    uint256 hashImMerkleRoot;
    uint32_t nTime;
    CXField xfield;
    std::vector<unsigned char> proof;

    //! (memory only) Sequential id assigned to distinguish order in which blocks are received.
    int32_t nSequenceId;

    //! (memory only) Maximum nTime in the chain up to and including this block.
    unsigned int nTimeMax;

    void SetNull()
    {
        phashBlock = nullptr;
        pprev = nullptr;
        pskip = nullptr;
        nHeight = 0;
        m_storage = BlockStoragePositions();
        nTx = 0;
        nChainTx = 0;
        nStatus = 0;
        nSequenceId = 0;
        nTimeMax = 0;

        nFeatures       = 0;
        hashMerkleRoot = uint256();
        nTime          = 0;
        xfield.clear();
        proof.clear();
    }

    CBlockIndex()
    {
        SetNull();
    }

    explicit CBlockIndex(const CBlockHeader& block)
    {
        SetNull();

        nFeatures       = block.nFeatures;
        hashMerkleRoot = block.hashMerkleRoot;
        hashImMerkleRoot = block.hashImMerkleRoot;
        nTime          = block.nTime;
        proof          = block.proof;
        xfield.operator=(block.xfield);
    }

    //! Null when the block's data is not stored. Needs no cs_main.
    CDiskBlockPos GetBlockPos() const { return m_storage.BlockPos(); }

    //! Null when the block's undo data is not stored. Needs no cs_main.
    CDiskBlockPos GetUndoPos() const { return m_storage.UndoPos(); }

    CBlockHeader GetBlockHeader() const
    {
        CBlockHeader block;
        block.nFeatures       = nFeatures;
        if (pprev)
            block.hashPrevBlock = pprev->GetBlockHash();
        block.hashMerkleRoot = hashMerkleRoot;
        block.hashImMerkleRoot = hashImMerkleRoot;
        block.nTime          = nTime;
        block.proof          = proof;

        block.xfield.operator=(xfield);
        return block;
    }

    uint256 GetBlockHash() const
    {
        return *phashBlock;
    }

    int64_t GetBlockTime() const
    {
        return (int64_t)nTime;
    }

    int64_t GetBlockTimeMax() const
    {
        return (int64_t)nTimeMax;
    }

    int64_t GetMedianTimePast() const
    {
        int64_t pmedian[ConsensusConstants::nMedianTimeSpan];
        int64_t* pbegin = &pmedian[ConsensusConstants::nMedianTimeSpan];
        int64_t* pend = &pmedian[ConsensusConstants::nMedianTimeSpan];

        const CBlockIndex* pindex = this;
        for (int i = 0; i < ConsensusConstants::nMedianTimeSpan && pindex; i++, pindex = pindex->pprev)
            *(--pbegin) = pindex->GetBlockTime();

        std::sort(pbegin, pend);
        return pbegin[(pend - pbegin)/2];
    }

    std::string ToString() const
    {
        return strprintf("CBlockIndex(pprev=%p, nHeight=%d, merkle=%s, Immerkle=%s, nTime=%u, xfield=%s, proof={%s})hashBlock=%s",
            pprev, nHeight,
            hashMerkleRoot.ToString(),
            hashImMerkleRoot.ToString(),
            nTime,
            xfield.ToString(),
            HexStr(proof),
            GetBlockHash().ToString());
    }

    //! Check whether this block index entry is valid up to the passed validity level.
    bool IsValid(enum BlockStatus nUpTo = BLOCK_VALID_TRANSACTIONS) const
    {
        assert(!(nUpTo & ~BLOCK_VALID_MASK)); // Only validity flags allowed.
        if (nStatus & BLOCK_FAILED_MASK)
            return false;
        return ((nStatus & BLOCK_VALID_MASK) >= nUpTo);
    }

    //! Raise the validity level of this block index entry.
    //! Returns true if the validity was changed.
    bool RaiseValidity(enum BlockStatus nUpTo)
    {
        assert(!(nUpTo & ~BLOCK_VALID_MASK)); // Only validity flags allowed.
        if (nStatus & BLOCK_FAILED_MASK)
            return false;
        if ((nStatus & BLOCK_VALID_MASK) < nUpTo) {
            nStatus = (nStatus & ~BLOCK_VALID_MASK) | nUpTo;
            return true;
        }
        return false;
    }

    //! Build the skiplist pointer for this entry.
    void BuildSkip();

    //! Efficiently find an ancestor of this block.
    CBlockIndex* GetAncestor(int height);
    const CBlockIndex* GetAncestor(int height) const;
};

/** Find the forking point between two chain tips. */
const CBlockIndex* LastCommonAncestor(const CBlockIndex* pa, const CBlockIndex* pb);

/** Used to marshal pointers into hashes for db storage. */
class CDiskBlockIndex : public CBlockIndex
{
public:
    uint256 hashPrev;

    CDiskBlockIndex() {
        hashPrev = uint256();
    }

    explicit CDiskBlockIndex(const CBlockIndex* pindex) : CBlockIndex(*pindex) {
        hashPrev = (pprev ? pprev->GetBlockHash() : uint256());
    }

    ADD_SERIALIZE_METHODS;

    template <typename Stream, typename Operation>
    inline void SerializationOp(Stream& s, Operation ser_action) {
        int _nVersion = s.GetVersion();
        if (!(s.GetType() & SER_GETHASH))
            READWRITE(VARINT_MODE(_nVersion, VarIntMode::NONNEGATIVE_SIGNED));

        READWRITE(VARINT_MODE(nHeight, VarIntMode::NONNEGATIVE_SIGNED));
        READWRITE(VARINT(nStatus));
        READWRITE(VARINT(nTx));
        // The positions are atomic, so they go through plain values; the format is unchanged.
        int32_t file{m_storage.m_file.load()};
        uint64_t data_pos{m_storage.m_data_pos.load()};
        uint64_t undo_pos{m_storage.m_undo_pos.load()};
        if (nStatus & (BLOCK_HAVE_DATA | BLOCK_HAVE_UNDO))
            READWRITE(VARINT_MODE(file, VarIntMode::NONNEGATIVE_SIGNED));
        if (nStatus & BLOCK_HAVE_DATA)
            READWRITE(VARINT(data_pos));
        if (nStatus & BLOCK_HAVE_UNDO)
            READWRITE(VARINT(undo_pos));
        if (ser_action.ForRead()) m_storage.Load(file, data_pos, undo_pos);

        // block header
        READWRITE(this->nFeatures);
        READWRITE(hashPrev);
        READWRITE(hashMerkleRoot);
        READWRITE(hashImMerkleRoot);
        READWRITE(nTime);
        READWRITE(xfield);
        READWRITE(proof);
    }

    uint256 GetBlockHash() const
    {
        CBlockHeader block;
        block.nFeatures       = nFeatures;
        block.hashPrevBlock   = hashPrev;
        block.hashMerkleRoot  = hashMerkleRoot;
        block.hashImMerkleRoot  = hashImMerkleRoot;
        block.nTime           = nTime;
        block.xfield          = xfield;
        block.proof           = proof;
        return block.GetHash();
    }


    std::string ToString() const
    {
        std::string str = "CDiskBlockIndex(";
        str += CBlockIndex::ToString();
        str += strprintf("\n                hashBlock=%s, hashPrev=%s)",
            GetBlockHash().ToString(),
            hashPrev.ToString());
        return str;
    }
};

#endif // TAPYRUS_BLOCKINDEX_H
