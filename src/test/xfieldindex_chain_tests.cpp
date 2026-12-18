// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <blockindex.h>
#include <chain.h>
#include <chainstate.h>
#include <chainstatemanager.h>
#include <consensus/merkle.h>
#include <consensus/validation.h>
#include <consensusconstants.h>
#include <consensussettings.h>
#include <key.h>
#include <miner.h>
#include <primitives/block.h>
#include <primitives/xfield.h>
#include <script/script.h>
#include <streams.h>
#include <test/test_tapyrus.h>
#include <version.h>
#include <xfieldindex.h>

#include <boost/test/unit_test.hpp>

#include <memory>
#include <optional>
#include <vector>

namespace {

/** The fixture chain's aggregate key, which signs every block before the change. */
CKey OldKey()
{
    CKey key;
    key.Set(validAggPrivateKey, validAggPrivateKey + 32, true);
    return key;
}

/** Builds blocks on the fixture's chain across an aggregate key change, without connecting them. */
struct KeyChangeSetup : public TestChainSetup {
    CKey m_new_key;

    KeyChangeSetup() { m_new_key.MakeNewKey(true); }

    /** A block on the tip with this xfield, signed with the tip's key. */
    CBlock BlockOnTip(const CXField& xfield)
    {
        std::unique_ptr<CBlockTemplate> blockTemplate;
        {
            LOCK(cs_main);
            blockTemplate = BlockAssembler(*m_node.chainman, *m_node.policy).CreateNewBlock(CScript() << OP_TRUE);
        }
        CBlock block = blockTemplate->block;
        block.xfield = xfield;
        {
            LOCK(cs_main);
            unsigned int extraNonce{0};
            IncrementExtraNonce(&block, m_node.chainman->ActiveChain().Tip(), extraNonce);
        }
        std::vector<unsigned char> proof;
        createSignedBlockProof(block, proof);
        BOOST_REQUIRE(block.AbsorbBlockProof(proof, OldKey().GetPubKey()));
        return block;
    }

    /** A block on the tip that changes the aggregate key to m_new_key, signed with the current key. */
    CBlock KeyChangeBlock() { return BlockOnTip(CXField(XFieldAggPubKey(m_new_key.GetPubKey()))); }

    bool ProcessBlock(const CBlock& block)
    {
        return m_node.chainman->ProcessNewBlock(std::make_shared<const CBlock>(block), true, nullptr);
    }

    uint32_t Status(const CBlock& block)
    {
        LOCK(cs_main);
        return m_node.chainman->BlockIndex().LookupBlockIndex(block.GetHash())->nStatus;
    }

    /** A block on parent, whose header must already be known, signed with key. */
    CBlock ChildBlock(const CBlock& parent, const CKey& key, uint32_t timeOffset)
    {
        CBlock block = parent;
        block.hashPrevBlock = parent.GetHash();
        block.nTime = parent.nTime + timeOffset;
        block.xfield.clear();
        block.proof.clear();
        CMutableTransaction coinbase(*block.vtx[0]);
        {
            LOCK(cs_main);
            const CBlockIndex* pindexParent = m_node.chainman->BlockIndex().LookupBlockIndex(parent.GetHash());
            BOOST_REQUIRE(pindexParent);
            coinbase.vin[0].prevout.n = pindexParent->nHeight + 1;
            block.vtx[0] = MakeTransactionRef(std::move(coinbase));
            unsigned int extraNonce{0};
            IncrementExtraNonce(&block, pindexParent, extraNonce);
        }
        std::vector<unsigned char> proof;
        BOOST_REQUIRE(key.Sign_Schnorr(block.GetHashForSign(), proof));
        BOOST_REQUIRE(block.AbsorbBlockProof(proof, key.GetPubKey()));
        return block;
    }

    bool AcceptHeader(const CBlock& block, CValidationState& state)
    {
        return m_node.chainman->ProcessNewBlockHeaders({block.GetBlockHeader()}, state);
    }

    bool HaveHeader(const CBlock& block)
    {
        LOCK(cs_main);
        return m_node.chainman->BlockIndex().LookupBlockIndex(block.GetHash()) != nullptr;
    }

    /** The aggregate key a block on parent is verified with. */
    CPubKey KeyAfter(const CBlock& parent)
    {
        const std::optional<BlockVerificationRules> rules = m_node.chainman->RulesToVerifyBlock(parent.GetHash());
        BOOST_REQUIRE(rules);
        return rules->AggregatePubKey();
    }

    /** The block with this xfield, signed again with key. */
    CBlock WithXField(CBlock block, const CXField& xfield, const CKey& key)
    {
        block.xfield = xfield;
        block.proof.clear();
        std::vector<unsigned char> proof;
        BOOST_REQUIRE(key.Sign_Schnorr(block.GetHashForSign(), proof));
        BOOST_REQUIRE(block.AbsorbBlockProof(proof, key.GetPubKey()));
        return block;
    }

    /** The block with an OP_RETURN output of this many bytes added to its coinbase, signed again with key. */
    CBlock Padded(CBlock block, size_t bytes, const CKey& key)
    {
        CMutableTransaction coinbase(*block.vtx[0]);
        coinbase.vout.emplace_back(0, CScript() << OP_RETURN << std::vector<unsigned char>(bytes, 0x51));
        block.vtx[0] = MakeTransactionRef(std::move(coinbase));
        block.hashMerkleRoot = BlockMerkleRoot(block);
        block.hashImMerkleRoot = BlockMerkleRoot(block, nullptr, true);
        block.proof.clear();
        std::vector<unsigned char> proof;
        BOOST_REQUIRE(key.Sign_Schnorr(block.GetHashForSign(), proof));
        BOOST_REQUIRE(block.AbsorbBlockProof(proof, key.GetPubKey()));
        return block;
    }

    uint256 TipHash()
    {
        LOCK(cs_main);
        return m_node.chainman->ActiveChain().Tip()->GetBlockHash();
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(xfieldindex_chain_tests, KeyChangeSetup)

BOOST_AUTO_TEST_CASE(rules_to_verify_a_block_follow_its_parent)
{
    // Genesis has no parent.
    const std::optional<BlockVerificationRules> genesisRules = m_node.chainman->RulesToVerifyBlock(uint256());
    BOOST_REQUIRE(genesisRules);
    BOOST_CHECK_EQUAL(genesisRules->Height(), 0);
    BOOST_CHECK(genesisRules->AggregatePubKey() == OldKey().GetPubKey());
    BOOST_CHECK_EQUAL(genesisRules->MaxBlockSize(), ConsensusConstants::MAX_BLOCK_SIZE);

    // The next block on the tip.
    int32_t tipHeight;
    {
        LOCK(cs_main);
        tipHeight = m_node.chainman->ActiveChain().Height();
    }
    const std::optional<BlockVerificationRules> nextRules = m_node.chainman->RulesToVerifyBlock(TipHash());
    BOOST_REQUIRE(nextRules);
    BOOST_CHECK_EQUAL(nextRules->Height(), tipHeight + 1);
    BOOST_CHECK_EQUAL(nextRules->ScriptFlags(), m_node.chainman->Settings().ScriptFlagsAt(tipHeight + 1));

    // A block on a key change that is only a header uses the new key.
    const CBlock b11 = KeyChangeBlock();
    CValidationState state;
    BOOST_REQUIRE(AcceptHeader(b11, state));
    const std::optional<BlockVerificationRules> afterChange = m_node.chainman->RulesToVerifyBlock(b11.GetHash());
    BOOST_REQUIRE(afterChange);
    BOOST_CHECK_EQUAL(afterChange->Height(), tipHeight + 2);
    BOOST_CHECK(afterChange->AggregatePubKey() == m_new_key.GetPubKey());

    // An unknown parent gives no rules.
    BOOST_CHECK(!m_node.chainman->RulesToVerifyBlock(InsecureRand256()));
}

// #523: a header after a key change, sent in a later headers message before the
// changing block connects, is checked against the new key.
BOOST_AUTO_TEST_CASE(header_after_key_change_in_a_later_message)
{
    const CBlock b11 = KeyChangeBlock();
    CValidationState state;
    BOOST_REQUIRE(AcceptHeader(b11, state));

    const CBlock b12 = ChildBlock(b11, m_new_key, 1);
    BOOST_CHECK_MESSAGE(AcceptHeader(b12, state), FormatStateMessage(state));
    BOOST_CHECK(HaveHeader(b12));

    // A sibling signed with the new key is accepted too; one signed with the old key is not.
    const CBlock b12b = ChildBlock(b11, m_new_key, 2);
    BOOST_CHECK(AcceptHeader(b12b, state));
    const CBlock b12old = ChildBlock(b11, OldKey(), 3);
    CValidationState oldState;
    BOOST_CHECK(!AcceptHeader(b12old, oldState));
    BOOST_CHECK_EQUAL(oldState.GetRejectReason(), "bad-proof");
    BOOST_CHECK(!HaveHeader(b12old));

    // Nothing is connected yet.
    BOOST_CHECK(TipHash() != b11.GetHash());
}

// #523 for full blocks: B12 is stored before B11's block arrives, and both connect once it does.
BOOST_AUTO_TEST_CASE(block_after_key_change_before_its_parent_connects)
{
    const CBlock b11 = KeyChangeBlock();
    CValidationState state;
    BOOST_REQUIRE(AcceptHeader(b11, state));

    const CBlock b12 = ChildBlock(b11, m_new_key, 1);
    bool newBlock{false};
    BOOST_CHECK(m_node.chainman->ProcessNewBlock(std::make_shared<const CBlock>(b12), true, &newBlock));
    BOOST_CHECK(newBlock);
    BOOST_CHECK(TipHash() != b12.GetHash());

    BOOST_CHECK(m_node.chainman->ProcessNewBlock(std::make_shared<const CBlock>(b11), true, &newBlock));
    BOOST_CHECK(TipHash() == b12.GetHash());

    XFieldAggPubKey latestKey;
    m_node.chainman->XFieldIndex().GetLatest(TAPYRUS_XFIELDTYPES::AGGPUBKEY, latestKey);
    BOOST_CHECK(latestKey.getPubKey() == m_new_key.GetPubKey());
}

// A header with an unknown parent is checked against the tip's key: signed with it, it is
// reported for its parent; signed with a key from a change the node does not know yet, as bad-proof.
BOOST_AUTO_TEST_CASE(header_with_unknown_parent_is_checked_against_the_tip)
{
    CBlock orphan = KeyChangeBlock();
    orphan.hashPrevBlock = InsecureRand256();
    orphan.proof.clear();
    std::vector<unsigned char> proof;
    createSignedBlockProof(orphan, proof);
    BOOST_REQUIRE(orphan.AbsorbBlockProof(proof, OldKey().GetPubKey()));
    CValidationState state;
    BOOST_CHECK(!AcceptHeader(orphan, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "prev-blk-not-found");

    orphan.proof.clear();
    proof.clear();
    BOOST_REQUIRE(m_new_key.Sign_Schnorr(orphan.GetHashForSign(), proof));
    BOOST_REQUIRE(orphan.AbsorbBlockProof(proof, m_new_key.GetPubKey()));
    CValidationState newKeyState;
    BOOST_CHECK(!AcceptHeader(orphan, newKeyState));
    BOOST_CHECK_EQUAL(newKeyState.GetRejectReason(), "bad-proof");
}

// A key change whose block turns out invalid applies to nothing.
BOOST_AUTO_TEST_CASE(invalid_block_takes_its_change_out)
{
    CBlock b11 = KeyChangeBlock();
    // A coinbase paying more than the subsidy: the header is valid, the block is not.
    CMutableTransaction coinbase(*b11.vtx[0]);
    coinbase.vout[0].nValue += 1;
    b11.vtx[0] = MakeTransactionRef(std::move(coinbase));
    b11.hashMerkleRoot = BlockMerkleRoot(b11);
    b11.hashImMerkleRoot = BlockMerkleRoot(b11, nullptr, true);
    b11.proof.clear();
    std::vector<unsigned char> proof;
    createSignedBlockProof(b11, proof);
    BOOST_REQUIRE(b11.AbsorbBlockProof(proof, OldKey().GetPubKey()));

    CValidationState state;
    BOOST_REQUIRE(AcceptHeader(b11, state));
    BOOST_CHECK(KeyAfter(b11) == m_new_key.GetPubKey());

    m_node.chainman->ProcessNewBlock(std::make_shared<const CBlock>(b11), true, nullptr);
    BOOST_CHECK(TipHash() != b11.GetHash());
    BOOST_CHECK(KeyAfter(b11) == OldKey().GetPubKey());

    // Reconsidering the block puts its change back.
    {
        LOCK(cs_main);
        m_node.chainman->ActiveChainstate().ResetBlockFailureFlags(m_node.chainman->BlockIndex().LookupBlockIndex(b11.GetHash()));
    }
    BOOST_CHECK(KeyAfter(b11) == m_new_key.GetPubKey());
}

// The key changes at X and back to the genesis key at its child Y. Reconsidering Y restores Y
// before its ancestor X, and each change is judged against the value after its parent.
BOOST_AUTO_TEST_CASE(reconsidering_restores_changes_in_height_order)
{
    const CBlock x = KeyChangeBlock();
    CValidationState state;
    BOOST_REQUIRE(AcceptHeader(x, state));
    const CBlock y = WithXField(ChildBlock(x, m_new_key, 1), CXField(XFieldAggPubKey(OldKey().GetPubKey())), m_new_key);
    BOOST_REQUIRE(AcceptHeader(y, state));
    BOOST_CHECK(KeyAfter(x) == m_new_key.GetPubKey());
    BOOST_CHECK(KeyAfter(y) == OldKey().GetPubKey());

    // Both found invalid, as with invalidateblock on a branch above the reorg height.
    {
        LOCK(cs_main);
        BlockIndexMap& blockIndex = m_node.chainman->BlockIndex();
        for (const CBlock* block : {&x, &y}) {
            CBlockIndex* entry = blockIndex.LookupBlockIndex(block->GetHash());
            entry->nStatus |= BLOCK_FAILED_VALID;
            blockIndex.ForgetXFieldChange(*entry);
        }
    }
    BOOST_CHECK(KeyAfter(x) == OldKey().GetPubKey());

    {
        LOCK(cs_main);
        m_node.chainman->ActiveChainstate().ResetBlockFailureFlags(m_node.chainman->BlockIndex().LookupBlockIndex(y.GetHash()));
    }
    BOOST_CHECK(KeyAfter(x) == m_new_key.GetPubKey());
    BOOST_CHECK(KeyAfter(y) == OldKey().GetPubKey());
}

// The index is rebuilt from the headers when the block index loads.
BOOST_AUTO_TEST_CASE(index_is_rebuilt_when_the_block_index_loads)
{
    const CBlock b11 = KeyChangeBlock();
    CValidationState state;
    BOOST_REQUIRE(AcceptHeader(b11, state));
    {
        LOCK(cs_main);
        BOOST_REQUIRE(m_node.chainman->ActiveChainstate().FlushStateToDisk(state, FlushStateMode::ALWAYS));
    }

    m_node.chainman->UnloadBlockIndex();
    BOOST_CHECK(!m_node.chainman->RulesToVerifyBlock(b11.GetHash()));

    {
        LOCK(cs_main);
        BOOST_REQUIRE(m_node.chainman->LoadBlockIndex());
        BOOST_REQUIRE(m_node.chainman->ActiveChainstate().LoadChainTip());
    }
    BOOST_CHECK(KeyAfter(b11) == m_new_key.GetPubKey());

    // Still a header only, so the tip's key is unchanged.
    XFieldAggPubKey latestKey;
    m_node.chainman->XFieldIndex().GetLatest(TAPYRUS_XFIELDTYPES::AGGPUBKEY, latestKey);
    BOOST_CHECK(latestKey.getPubKey() == OldKey().GetPubKey());
}

// A block whose branch leaves the chain below a connected key change is kept, but invalid.
BOOST_AUTO_TEST_CASE(fork_past_a_connected_key_change_is_invalid)
{
    const CBlock b11 = KeyChangeBlock();
    const CBlock b11fork = BlockOnTip(CXField());
    BOOST_REQUIRE(ProcessBlock(b11));
    const CBlock b12 = ChildBlock(b11, m_new_key, 1);
    BOOST_REQUIRE(ProcessBlock(b12));
    BOOST_REQUIRE(TipHash() == b12.GetHash());

    // A sibling of the key change, correctly signed for its parent.
    BOOST_CHECK(!ProcessBlock(b11fork));
    BOOST_CHECK(Status(b11fork) & BLOCK_HAVE_DATA);
    BOOST_CHECK(Status(b11fork) & BLOCK_FAILED_VALID);
    BOOST_CHECK(TipHash() == b12.GetHash());

    // A fork above the change keeps it and is a valid side block.
    const CBlock b12fork = ChildBlock(b11, m_new_key, 2);
    BOOST_CHECK(ProcessBlock(b12fork));
    BOOST_CHECK(!(Status(b12fork) & BLOCK_FAILED_MASK));
    BOOST_CHECK(TipHash() == b12.GetHash());
}

// A peer on the other side of a connected key change is not penalised for the next headers of its branch.
BOOST_AUTO_TEST_CASE(headers_on_a_fork_past_a_key_change_are_not_penalised)
{
    const CBlock b11 = KeyChangeBlock();
    const CBlock b11fork = BlockOnTip(CXField());
    BOOST_REQUIRE(ProcessBlock(b11));
    const CBlock b12 = ChildBlock(b11, m_new_key, 1);
    BOOST_REQUIRE(ProcessBlock(b12));
    BOOST_REQUIRE(!ProcessBlock(b11fork));
    BOOST_REQUIRE(Status(b11fork) & BLOCK_FAILED_VALID);

    // The next header of the branch, signed with the key that applies after b11fork.
    const CBlock b12fork = ChildBlock(b11fork, OldKey(), 1);
    CValidationState state;
    BOOST_CHECK(!AcceptHeader(b12fork, state));
    int dos{-1};
    BOOST_CHECK(state.IsInvalid(dos));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-prevblk");
    BOOST_CHECK_EQUAL(dos, 0);
    BOOST_CHECK(!HaveHeader(b12fork));
}

// A branch stored before the key change connected is not penalised once it can no longer be taken.
BOOST_AUTO_TEST_CASE(headers_on_a_branch_refused_by_a_reorg_are_not_penalised)
{
    const CBlock b11 = KeyChangeBlock();
    const CBlock f1 = BlockOnTip(CXField());
    BOOST_REQUIRE(ProcessBlock(f1));
    const CBlock f2 = ChildBlock(f1, OldKey(), 1);
    BOOST_REQUIRE(ProcessBlock(f2));
    BOOST_REQUIRE(ProcessBlock(b11));
    const CBlock b12 = ChildBlock(b11, m_new_key, 1);
    BOOST_REQUIRE(ProcessBlock(b12));
    const CBlock b13 = ChildBlock(b12, m_new_key, 1);
    BOOST_REQUIRE(ProcessBlock(b13));
    CValidationState state;
    {
        LOCK(cs_main);
        BOOST_REQUIRE(m_node.chainman->ActiveChainstate().InvalidateBlock(state, m_node.chainman->BlockIndex().LookupBlockIndex(b12.GetHash())));
    }
    BOOST_REQUIRE(m_node.chainman->ActiveChainstate().ActivateBestChain(state, nullptr));
    BOOST_REQUIRE(Status(f1) & BLOCK_FAILED_VALID);

    // f2 is not stored as failed itself; its next header is still not held against the peer.
    const CBlock f3 = ChildBlock(f2, OldKey(), 1);
    CValidationState headerState;
    BOOST_CHECK(!AcceptHeader(f3, headerState));
    int dos{-1};
    BOOST_CHECK(headerState.IsInvalid(dos));
    BOOST_CHECK_EQUAL(dos, 0);
}

// A branch stored before the key change connected cannot later reorg past it.
BOOST_AUTO_TEST_CASE(reorg_past_a_connected_key_change_is_refused)
{
    const CBlock b11 = KeyChangeBlock();
    const CBlock f1 = BlockOnTip(CXField());
    BOOST_REQUIRE(ProcessBlock(f1));
    const CBlock f2 = ChildBlock(f1, OldKey(), 1);
    BOOST_REQUIRE(ProcessBlock(f2));
    BOOST_REQUIRE(TipHash() == f2.GetHash());

    // The key change's branch gets more work, so the node moves to it; f1 and f2 stay stored.
    BOOST_REQUIRE(ProcessBlock(b11));
    const CBlock b12 = ChildBlock(b11, m_new_key, 1);
    BOOST_REQUIRE(ProcessBlock(b12));
    const CBlock b13 = ChildBlock(b12, m_new_key, 1);
    BOOST_REQUIRE(ProcessBlock(b13));
    BOOST_REQUIRE(TipHash() == b13.GetHash());
    BOOST_CHECK(!(Status(f2) & BLOCK_FAILED_MASK));

    // Without b12 the stored branch has the most work, but taking it would disconnect b11.
    CValidationState state;
    {
        LOCK(cs_main);
        BOOST_REQUIRE(m_node.chainman->ActiveChainstate().InvalidateBlock(state, m_node.chainman->BlockIndex().LookupBlockIndex(b12.GetHash())));
    }
    BOOST_REQUIRE(m_node.chainman->ActiveChainstate().ActivateBestChain(state, nullptr));
    BOOST_CHECK(TipHash() == b11.GetHash());
    BOOST_CHECK(Status(f1) & BLOCK_FAILED_VALID);
}

// #523 for the max block size: a block over the old limit but within a raised one is
// stored while the block raising it is only a header, and connects once that block does.
BOOST_AUTO_TEST_CASE(block_within_a_raised_size_before_the_raise_connects)
{
    const CBlock lowered = BlockOnTip(CXField(XFieldMaxBlockSize(2000)));
    BOOST_REQUIRE(ProcessBlock(lowered));
    BOOST_REQUIRE(TipHash() == lowered.GetHash());

    const CBlock raised = BlockOnTip(CXField(XFieldMaxBlockSize(100000)));
    CValidationState state;
    BOOST_REQUIRE(AcceptHeader(raised, state));

    const CBlock big = Padded(ChildBlock(raised, OldKey(), 1), 3000, OldKey());
    BOOST_REQUIRE_GT(::GetSerializeSize(big, SER_NETWORK, PROTOCOL_VERSION), 2000U);
    BOOST_CHECK(ProcessBlock(big));
    BOOST_CHECK(Status(big) & BLOCK_HAVE_DATA);
    BOOST_CHECK(!(Status(big) & BLOCK_FAILED_MASK));
    BOOST_CHECK(TipHash() == lowered.GetHash());

    BOOST_CHECK(ProcessBlock(raised));
    BOOST_CHECK(TipHash() == big.GetHash());
    BOOST_CHECK_EQUAL(m_node.chainman->XFieldIndex().GetCurrentMaxBlockSize(), 100000U);
}

// A block over a limit lowered by a header that is not connected yet is rejected; one within it is not.
BOOST_AUTO_TEST_CASE(block_over_a_lowered_size_before_the_change_connects)
{
    const CBlock lowered = BlockOnTip(CXField(XFieldMaxBlockSize(2000)));
    CValidationState state;
    BOOST_REQUIRE(AcceptHeader(lowered, state));

    const CBlock big = Padded(ChildBlock(lowered, OldKey(), 1), 3000, OldKey());
    BOOST_CHECK(!ProcessBlock(big));
    BOOST_CHECK(!HaveHeader(big));

    const CBlock small = ChildBlock(lowered, OldKey(), 2);
    BOOST_CHECK(ProcessBlock(small));
    BOOST_CHECK(ProcessBlock(lowered));
    BOOST_CHECK(TipHash() == small.GetHash());
    BOOST_CHECK_EQUAL(m_node.chainman->XFieldIndex().GetCurrentMaxBlockSize(), 2000U);
}

// A block whose branch leaves the chain below a connected max block size change is kept, but invalid.
BOOST_AUTO_TEST_CASE(fork_past_a_connected_size_change_is_invalid)
{
    const CBlock sizeChange = BlockOnTip(CXField(XFieldMaxBlockSize(100000)));
    const CBlock fork = BlockOnTip(CXField());
    BOOST_REQUIRE(ProcessBlock(sizeChange));
    const CBlock next = ChildBlock(sizeChange, OldKey(), 1);
    BOOST_REQUIRE(ProcessBlock(next));

    BOOST_CHECK(!ProcessBlock(fork));
    BOOST_CHECK(Status(fork) & BLOCK_HAVE_DATA);
    BOOST_CHECK(Status(fork) & BLOCK_FAILED_VALID);
    BOOST_CHECK(TipHash() == next.GetHash());
}

// A branch stored before a max block size change connected cannot later reorg past it.
BOOST_AUTO_TEST_CASE(reorg_past_a_connected_size_change_is_refused)
{
    const CBlock sizeChange = BlockOnTip(CXField(XFieldMaxBlockSize(100000)));
    const CBlock f1 = BlockOnTip(CXField());
    BOOST_REQUIRE(ProcessBlock(f1));
    const CBlock f2 = ChildBlock(f1, OldKey(), 1);
    BOOST_REQUIRE(ProcessBlock(f2));

    BOOST_REQUIRE(ProcessBlock(sizeChange));
    const CBlock s2 = ChildBlock(sizeChange, OldKey(), 1);
    BOOST_REQUIRE(ProcessBlock(s2));
    const CBlock s3 = ChildBlock(s2, OldKey(), 1);
    BOOST_REQUIRE(ProcessBlock(s3));
    BOOST_REQUIRE(TipHash() == s3.GetHash());

    CValidationState state;
    {
        LOCK(cs_main);
        BOOST_REQUIRE(m_node.chainman->ActiveChainstate().InvalidateBlock(state, m_node.chainman->BlockIndex().LookupBlockIndex(s2.GetHash())));
    }
    BOOST_REQUIRE(m_node.chainman->ActiveChainstate().ActivateBestChain(state, nullptr));
    BOOST_CHECK(TipHash() == sizeChange.GetHash());
    BOOST_CHECK(Status(f1) & BLOCK_FAILED_VALID);
}

BOOST_AUTO_TEST_SUITE_END()
