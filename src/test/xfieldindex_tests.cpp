// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <blockindex.h>
#include <chainstatemanager.h>
#include <consensusconstants.h>
#include <consensussettings.h>
#include <key.h>
#include <primitives/block.h>
#include <primitives/xfield.h>
#include <test/test_tapyrus.h>
#include <univalue.h>
#include <xfieldindex.h>

#include <boost/test/unit_test.hpp>

#include <vector>

namespace {

/** A chain of block index entries without blocks, each with its own hash. */
class HeaderChain
{
public:
    explicit HeaderChain(int32_t length) : m_hashes(length), m_headers(length)
    {
        for (int32_t i = 0; i < length; ++i) {
            m_hashes[i] = InsecureRand256();
            m_headers[i].nHeight = i;
            m_headers[i].phashBlock = &m_hashes[i];
            m_headers[i].pprev = i ? &m_headers[i - 1] : nullptr;
        }
    }
    CBlockIndex& At(int32_t height) { return m_headers.at(height); }

private:
    std::vector<uint256> m_hashes;
    std::vector<CBlockIndex> m_headers;
};

CPubKey NewPubKey()
{
    CKey key;
    key.MakeNewKey(true);
    return key.GetPubKey();
}

CPubKey AggPubKeyAfter(const CXFieldIndex& index, const CBlockIndex* prev)
{
    return std::get<XFieldAggPubKey>(index.ValueAfter(TAPYRUS_XFIELDTYPES::AGGPUBKEY, prev)).getPubKey();
}

uint32_t MaxBlockSizeAfter(const CXFieldIndex& index, const CBlockIndex* prev)
{
    return std::get<XFieldMaxBlockSize>(index.ValueAfter(TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE, prev)).data;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(xfieldindex_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(genesis_values_apply_before_any_change)
{
    const CBlock& genesis = m_node.chainman->Settings().GenesisBlock();
    CXFieldIndex index;
    index.Init(genesis);

    HeaderChain chain(20);
    const CPubKey genesisKey = std::get<XFieldAggPubKey>(genesis.xfield.xfieldValue).getPubKey();
    BOOST_CHECK(AggPubKeyAfter(index, nullptr) == genesisKey);
    BOOST_CHECK(AggPubKeyAfter(index, &chain.At(19)) == genesisKey);
    BOOST_CHECK_EQUAL(MaxBlockSizeAfter(index, &chain.At(19)), ConsensusConstants::MAX_BLOCK_SIZE);
    BOOST_CHECK_EQUAL(index.GetCurrentMaxBlockSize(), ConsensusConstants::MAX_BLOCK_SIZE);
    BOOST_CHECK_EQUAL(index.GetReorgHeight(), 0);
}

BOOST_AUTO_TEST_CASE(change_applies_after_its_header_only)
{
    const CBlock& genesis = m_node.chainman->Settings().GenesisBlock();
    const CPubKey genesisKey = std::get<XFieldAggPubKey>(genesis.xfield.xfieldValue).getPubKey();
    CXFieldIndex index;
    index.Init(genesis);
    HeaderChain chain(20);

    const CPubKey key2 = NewPubKey();
    chain.At(11).xfield = CXField(XFieldAggPubKey(key2));
    BOOST_CHECK(index.Add(chain.At(11)));

    // The header at 11 carries the change; block 11 itself is still signed with the old key.
    BOOST_CHECK(AggPubKeyAfter(index, &chain.At(10)) == genesisKey);
    BOOST_CHECK(AggPubKeyAfter(index, &chain.At(11)) == key2);
    BOOST_CHECK(AggPubKeyAfter(index, &chain.At(19)) == key2);

    // A later change replaces it from its own height on.
    const CPubKey key3 = NewPubKey();
    chain.At(15).xfield = CXField(XFieldAggPubKey(key3));
    BOOST_CHECK(index.Add(chain.At(15)));
    BOOST_CHECK(AggPubKeyAfter(index, &chain.At(14)) == key2);
    BOOST_CHECK(AggPubKeyAfter(index, &chain.At(15)) == key3);

    // The max block size is indexed separately.
    chain.At(13).xfield = CXField(XFieldMaxBlockSize(2000));
    BOOST_CHECK(index.Add(chain.At(13)));
    BOOST_CHECK_EQUAL(MaxBlockSizeAfter(index, &chain.At(12)), ConsensusConstants::MAX_BLOCK_SIZE);
    BOOST_CHECK_EQUAL(MaxBlockSizeAfter(index, &chain.At(13)), 2000U);
    BOOST_CHECK(AggPubKeyAfter(index, &chain.At(13)) == key2);
}

BOOST_AUTO_TEST_CASE(headers_that_change_nothing_are_not_added)
{
    const CBlock& genesis = m_node.chainman->Settings().GenesisBlock();
    CXFieldIndex index;
    index.Init(genesis);
    HeaderChain chain(20);

    // No xfield.
    BOOST_CHECK(!index.Add(chain.At(5)));

    // The value that already applies, from genesis or from an earlier change.
    chain.At(6).xfield = genesis.xfield;
    BOOST_CHECK(!index.Add(chain.At(6)));
    const CPubKey key2 = NewPubKey();
    chain.At(7).xfield = CXField(XFieldAggPubKey(key2));
    BOOST_CHECK(index.Add(chain.At(7)));
    chain.At(9).xfield = CXField(XFieldAggPubKey(key2));
    BOOST_CHECK(!index.Add(chain.At(9)));

    // The genesis block itself, and an invalid value.
    chain.At(0).xfield = CXField(XFieldAggPubKey(NewPubKey()));
    BOOST_CHECK(!index.Add(chain.At(0)));
    chain.At(10).xfield = CXField(XFieldMaxBlockSize(1000));
    BOOST_CHECK(!chain.At(10).xfield.IsValid());
    BOOST_CHECK(!index.Add(chain.At(10)));
    BOOST_CHECK_EQUAL(MaxBlockSizeAfter(index, &chain.At(19)), ConsensusConstants::MAX_BLOCK_SIZE);
}

// Sibling headers that change the key at the same height each apply to their own branch.
BOOST_AUTO_TEST_CASE(changes_at_one_height_on_two_branches)
{
    CXFieldIndex index;
    index.Init(m_node.chainman->Settings().GenesisBlock());
    const CPubKey genesisKey = std::get<XFieldAggPubKey>(m_node.chainman->Settings().GenesisBlock().xfield.xfieldValue).getPubKey();
    HeaderChain first(12);
    HeaderChain second(12);

    const CPubKey key2 = NewPubKey();
    const CPubKey key3 = NewPubKey();
    first.At(11).xfield = CXField(XFieldAggPubKey(key2));
    second.At(11).xfield = CXField(XFieldAggPubKey(key3));
    BOOST_CHECK(index.Add(first.At(11)));
    BOOST_CHECK(index.Add(second.At(11)));
    // A header is indexed once.
    BOOST_CHECK(!index.Add(first.At(11)));
    BOOST_CHECK(AggPubKeyAfter(index, &first.At(11)) == key2);
    BOOST_CHECK(AggPubKeyAfter(index, &second.At(11)) == key3);

    // Removing one leaves the other in place.
    index.Remove(second.At(11));
    BOOST_CHECK(AggPubKeyAfter(index, &first.At(11)) == key2);
    BOOST_CHECK(AggPubKeyAfter(index, &second.At(11)) == genesisKey);
    index.Remove(first.At(11));
    BOOST_CHECK(AggPubKeyAfter(index, &first.At(11)) == genesisKey);
}

BOOST_AUTO_TEST_CASE(latest_values_follow_the_tip)
{
    const CBlock& genesis = m_node.chainman->Settings().GenesisBlock();
    const CPubKey genesisKey = std::get<XFieldAggPubKey>(genesis.xfield.xfieldValue).getPubKey();
    CXFieldIndex index;
    index.Init(genesis);
    HeaderChain chain(20);

    const CPubKey key2 = NewPubKey();
    chain.At(11).xfield = CXField(XFieldAggPubKey(key2));
    BOOST_CHECK(index.Add(chain.At(11)));
    chain.At(13).xfield = CXField(XFieldMaxBlockSize(2000));
    BOOST_CHECK(index.Add(chain.At(13)));

    // Changes above the tip are headers whose blocks are not connected yet.
    index.SetTip(&chain.At(10));
    XFieldAggPubKey latestKey;
    index.GetLatest(TAPYRUS_XFIELDTYPES::AGGPUBKEY, latestKey);
    BOOST_CHECK(latestKey.getPubKey() == genesisKey);
    BOOST_CHECK_EQUAL(index.ActiveChanges(TAPYRUS_XFIELDTYPES::AGGPUBKEY).size(), 1U);
    BOOST_CHECK_EQUAL(index.GetReorgHeight(), 0);

    index.SetTip(&chain.At(11));
    index.GetLatest(TAPYRUS_XFIELDTYPES::AGGPUBKEY, latestKey);
    BOOST_CHECK(latestKey.getPubKey() == key2);
    BOOST_CHECK_EQUAL(index.GetCurrentMaxBlockSize(), ConsensusConstants::MAX_BLOCK_SIZE);
    const std::vector<CXFieldIndex::Change> keyChanges = index.ActiveChanges(TAPYRUS_XFIELDTYPES::AGGPUBKEY);
    BOOST_REQUIRE_EQUAL(keyChanges.size(), 2U);
    BOOST_CHECK_EQUAL(keyChanges[0].height, 0);
    BOOST_CHECK(keyChanges[0].blockHash == genesis.GetHash());
    BOOST_CHECK_EQUAL(keyChanges[1].height, 12);
    BOOST_CHECK(keyChanges[1].blockHash == chain.At(11).GetBlockHash());
    BOOST_CHECK_EQUAL(index.GetReorgHeight(), 12);

    index.SetTip(&chain.At(19));
    BOOST_CHECK_EQUAL(index.GetCurrentMaxBlockSize(), 2000U);
    BOOST_CHECK_EQUAL(index.GetMaxBlockSigops(), 2000U / ConsensusConstants::BLOCK_SIZE_PER_SIGOP);
    BOOST_CHECK_EQUAL(index.GetReorgHeight(), 14);

    UniValue changes;
    index.ToUniValue(TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE, &changes);
    BOOST_REQUIRE_EQUAL(changes.size(), 2U);
    BOOST_CHECK_EQUAL(changes[1]["2000"].get_int(), 14);

    // Without a tip, as before the chain loads, only genesis applies.
    index.SetTip(nullptr);
    BOOST_CHECK_EQUAL(index.GetCurrentMaxBlockSize(), ConsensusConstants::MAX_BLOCK_SIZE);
}

BOOST_AUTO_TEST_CASE(clear_keeps_the_genesis_values)
{
    const CBlock& genesis = m_node.chainman->Settings().GenesisBlock();
    CXFieldIndex index;
    index.Init(genesis);
    HeaderChain chain(12);

    chain.At(11).xfield = CXField(XFieldAggPubKey(NewPubKey()));
    BOOST_CHECK(index.Add(chain.At(11)));
    index.SetTip(&chain.At(11));
    index.Clear();

    BOOST_CHECK(AggPubKeyAfter(index, &chain.At(11)) == std::get<XFieldAggPubKey>(genesis.xfield.xfieldValue).getPubKey());
    BOOST_CHECK_EQUAL(index.ActiveChanges(TAPYRUS_XFIELDTYPES::AGGPUBKEY).size(), 1U);
}

BOOST_AUTO_TEST_SUITE_END()
