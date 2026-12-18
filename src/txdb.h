// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_TXDB_H
#define BITCOIN_TXDB_H

#include <coins.h>
#include <coin.h>
#include <coinsview.h>
#include <coloridentifier.h>
#include <dbwrapper.h>
#include <blockindex.h>
#include <diskblockpos.h>
#include <primitives/block.h>
#include <cs_main.h>
#include <sync.h>
#include <primitives/xfield.h>
#include <primitives/xfieldvalues.h>
#include <serialize.h>
#include <uint256.h>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

class CBlockIndex;
class ShutdownStatus;
class CCoinsViewDB;
class CCoinsViewDBCursor;
class uint256;

/*
 * The xfield change records earlier versions kept in the block tree database,
 * one list per xfield type under its BLOCKTREE_DB_KEY. This version neither
 * reads nor writes them; the format stays until the next release removes them.
 */
/*
 * struct to store xfieldValue, block hash and height for every xfield update in the blockchain.
 */

struct XFieldChange {
    XFieldData xfieldValue;
    uint32_t height;
    uint256 blockHash;

    XFieldChange():xfieldValue(), height(0), blockHash(){}
    explicit XFieldChange(const XFieldData& in_data, uint32_t in_height, uint256 in_blockHash):xfieldValue(in_data), height(in_height), blockHash(in_blockHash){}
    explicit XFieldChange(const XFieldData&& in_data, uint32_t in_height, uint256 in_blockHash):xfieldValue(in_data), height(in_height), blockHash(in_blockHash){}
    XFieldChange(const XFieldChange& copy):xfieldValue(copy.xfieldValue),height(copy.height),blockHash(copy.blockHash){}
    ~XFieldChange() = default;

    bool operator==(const XFieldChange& copy) const {
        return xfieldValue == copy.xfieldValue
            && height == copy.height
            && blockHash == copy.blockHash;
    }

    template<typename Stream>
    void Serialize(Stream& s) const {
        switch(GetXFieldTypeFrom(xfieldValue))
        {
            case TAPYRUS_XFIELDTYPES::AGGPUBKEY:
                ::Serialize(s, std::get<XFieldAggPubKey>(xfieldValue)); break;
            case TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE:
                ::Serialize(s, std::get<XFieldMaxBlockSize>(xfieldValue)); break;
            case TAPYRUS_XFIELDTYPES::NONE:
            default:
                break;
        }
        ::Serialize(s, height);
        ::Serialize(s, blockHash);
    }
    //no unserialize method in this class.
    //it is implemented in XFieldChangeListWrapper
};

typedef std::vector<XFieldChange> XFieldChangeList;

/*
 * helper class to unserialize vector of XFieldChange from blocktree db
 * entry containing only XFieldData, height and block hash (no XFieldType).
 * It is not possible to know the type and therefore the size of data to read from the stream.
 * We store the key in this class to help in unserialization of XFieldData.
 */
struct XFieldChangeListWrapper
{
    char key;
    XFieldChangeList xfieldChanges;

    explicit XFieldChangeListWrapper(char keyIn):key(keyIn),xfieldChanges(){}

    //methods to simulate vector
    inline size_t size() const { return xfieldChanges.size();}
    inline XFieldChangeList::iterator begin() {return xfieldChanges.begin();}
    inline XFieldChangeList::iterator end() {return xfieldChanges.end();}
    inline const XFieldChange& back() const {return xfieldChanges.back();}
    inline const XFieldChange& at(size_t i) const {return xfieldChanges.at(i);}
    inline const XFieldChange& operator[](size_t i) const { return xfieldChanges.operator[](i);}

    inline void push_back(const XFieldChange& item) { return xfieldChanges.push_back(item); }

    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, xfieldChanges);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        uint32_t len = 0;
        s >> VARINT(len);
        while(s.size())
        {
            XFieldChange xfieldChange;
            switch(key)
            {
                case XFieldAggPubKey::BLOCKTREE_DB_KEY: {
                    XFieldAggPubKey value;
                    ::Unserialize(s, value);
                    xfieldChange.xfieldValue = value; break;
                }
                case XFieldMaxBlockSize::BLOCKTREE_DB_KEY: {
                    XFieldMaxBlockSize value;
                    ::Unserialize(s, value);
                    xfieldChange.xfieldValue = value; break;
                }
                default:
                    throw std::runtime_error("unknown xfield found. restart node with -reindex to correct the db.");
            }
            ::Unserialize(s, xfieldChange.height);
            ::Unserialize(s, xfieldChange.blockHash);
            xfieldChanges.push_back(xfieldChange);
        }
        assert(len == xfieldChanges.size());
    }
};


//! No need to periodic flush if at least this much space still available.
static constexpr int MAX_BLOCK_COINSDB_USAGE = 10;

/** Tracks NON_REISSUABLE and NFT colorIds issued on-chain; see issuedcolorids.h. */
class CIssuedColorIds;

/** CCoinsView backed by the coin database (chainstate/) */
class CCoinsViewDB final : public CCoinsView
{
protected:
    CDBWrapper db;
    /** Its staged changes are written in the same batch as the coins and the best block. */
    CIssuedColorIds& m_issued_colorids;
    const CoinsViewOptions m_options;
public:
    CCoinsViewDB(CIssuedColorIds& issuedColorIds, size_t nCacheSize, bool fMemory, bool fWipe, const DBOptions& db_options, const CoinsViewOptions& options);

    bool GetCoin(const COutPoint &outpoint, Coin &coin) const override;
    bool HaveCoin(const COutPoint &outpoint) const override;
    uint256 GetBestBlock() const override;
    std::vector<uint256> GetHeadBlocks() const override;
    bool BatchWrite(CoinsViewCacheCursor& cursor, const uint256 &hashBlock) override EXCLUSIVE_LOCKS_REQUIRED(cs_main);
    CCoinsViewCursor *Cursor() const override;

    //! Attempt to update from an older database format. Returns whether an error occurred.
    //! Stops early, leaving the rest for the next start, once shutdown is requested.
    bool Upgrade(const ShutdownStatus& shutdown_status);
    size_t EstimateSize() const override;


    bool LoadIssuedColorIds(std::set<ColorIdentifier>& colorIds);
};

/** Specialization of CCoinsViewCursor to iterate over a CCoinsViewDB */
class CCoinsViewDBCursor: public CCoinsViewCursor
{
public:
    ~CCoinsViewDBCursor() {}

    bool GetKey(COutPoint &key) const override;
    bool GetValue(Coin &coin) const override;
    unsigned int GetValueSize() const override;

    bool Valid() const override;
    void Next() override;

    /** Once the coin entries are exhausted, move to the issued-colorId entries
     *  of the same database snapshot, so both are read from one consistent view. */
    void SeekIssuedColorIds();
    /** Read the issued-colorId key at the current position, as stored. */
    bool GetIssuedColorId(std::vector<unsigned char>& colorId) const;
    void NextIssuedColorId();

private:
    CCoinsViewDBCursor(CDBIterator* pcursorIn, const uint256 &hashBlockIn):
        CCoinsViewCursor(hashBlockIn), pcursor(pcursorIn) {}
    std::unique_ptr<CDBIterator> pcursor;
    std::pair<char, COutPoint> keyTmp;

    friend class CCoinsViewDB;
};

/** Access to the block database (blocks/index/) */
class CBlockTreeDB : public CDBWrapper
{
public:
    CBlockTreeDB(size_t nCacheSize, bool fMemory, bool fWipe, const DBOptions& db_options);

    bool WriteBatchSync(const std::vector<std::pair<int, const CBlockFileInfo*> >& fileInfo, int nLastFile, const std::vector<const CBlockIndex*>& blockinfo);
    bool ReadBlockFileInfo(int nFile, CBlockFileInfo &info);
    bool ReadLastBlockFile(int &nFile);
    bool WriteReindexing(bool fReindexing);
    void ReadReindexing(bool &fReindexing);
    bool WriteFlag(const std::string &name, bool fValue);
    bool ReadFlag(const std::string &name, bool &fValue);
    bool LoadBlockIndexGuts(std::function<CBlockIndex*(const uint256&)> insertBlockIndex);

    // The xfield change records of earlier versions; unused until the next release removes them.
    bool ReadXField(const char key, XFieldChangeListWrapper& xFieldList);
    bool WriteXField(const XFieldChange & xFieldChange);
    bool RewriteXField(std::vector<XFieldChange> & xFieldChanges);
    bool EraseXField(const XFieldChange & xFieldChange);
};

#endif // BITCOIN_TXDB_H
