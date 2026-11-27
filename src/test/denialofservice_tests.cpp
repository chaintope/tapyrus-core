// Copyright (c) 2011-2018 The Bitcoin Core developers
// Copyright (c) 2019 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Unit tests for denial-of-service detection/prevention code

#include <chainparams.h>
#include <keystore.h>
#include <net.h>
#include <connman.h>
#include <netnode.h>
#include <net_processing.h>
#include <orphantxpool.h>
#include <script/sign.h>
#include <serialize.h>
#include <util.h>
#include <validation.h>

#include <test/test_tapyrus.h>

#include <stdint.h>

#include <boost/test/unit_test.hpp>

/** An orphan pool that also exposes a random orphan to the test. */
class OrphanTxPoolTest : public OrphanTxPool
{
public:
    CTransactionRef RandomOrphan()
    {
        std::map<uint256, COrphanTx>::iterator it = mapOrphanTransactions.lower_bound(InsecureRand256());
        if (it == mapOrphanTransactions.end())
            it = mapOrphanTransactions.begin();
        return it->second.tx;
    }
};

static CService ip(uint32_t i)
{
    struct in_addr s;
    s.s_addr = i;
    return CService(CNetAddr(s), Params().GetDefaultPort());
}

static NodeId id = 0;


BOOST_FIXTURE_TEST_SUITE(denialofservice_tests, TestingSetup)

// Test eviction of an outbound peer whose chain never advances
// Mock a node connection, and use mocktime to simulate a peer
// which never sends any headers messages.  PeerLogic should
// decide to evict that outbound peer, after the appropriate timeouts.
// Note that we protect 4 outbound nodes from being subject to
// this logic; this test takes advantage of that protection only
// being applied to nodes which send headers with sufficient
// work.
BOOST_AUTO_TEST_CASE(outbound_slow_chain_eviction)
{
    // Mock an outbound peer
    CAddress addr1(ip(0xa0b0c001), NODE_NONE);
    CNode dummyNode1(id++, ServiceFlags(NODE_NETWORK), INVALID_SOCKET, addr1, 0, 0, CAddress(), "", /*fInboundIn=*/ false);
    dummyNode1.SetSendVersion(PROTOCOL_VERSION);

    m_node.peerman->InitializeNode(&dummyNode1);
    dummyNode1.nVersion = 1;
    dummyNode1.fSuccessfullyConnected = true;

    {
        LOCK(cs_main);
        BOOST_CHECK(m_node.chainman->ActiveChain().Tip() != nullptr);
    }

    // Test starts here
    {
        LOCK2(cs_main, dummyNode1.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode1); // should result in getheaders
    }
    {
        LOCK(cs_main);
        LOCK(dummyNode1.cs_vSend);
        BOOST_CHECK(dummyNode1.vSendMsg.size() > 0);
        dummyNode1.vSendMsg.clear();
    }

    int64_t nStartTime = GetTime();
    // Wait 21 minutes
    SetMockTime(nStartTime+21*60);
    {
        LOCK2(cs_main, dummyNode1.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode1); // should result in getheaders
    }
    {
        LOCK(cs_main);
        LOCK(dummyNode1.cs_vSend);
        BOOST_CHECK(dummyNode1.vSendMsg.size() > 0);
    }
    // Wait 3 more minutes
    SetMockTime(nStartTime+24*60);
    {
        LOCK2(cs_main, dummyNode1.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode1); // should result in disconnect
    }
    BOOST_CHECK(dummyNode1.fDisconnect == true);
    SetMockTime(0);

    bool dummy;
    m_node.peerman->FinalizeNode(dummyNode1.GetId(), dummy);
}

static void AddRandomOutboundPeer(std::vector<CNode *> &vNodes, PeerManager &peerman, CConnman& connman)
{
    CAddress addr(ip(GetRandInt(0xffffffff)), NODE_NONE);
    vNodes.emplace_back(new CNode(id++, ServiceFlags(NODE_NETWORK), INVALID_SOCKET, addr, 0, 0, CAddress(), "", /*fInboundIn=*/ false));
    CNode &node = *vNodes.back();
    node.SetSendVersion(PROTOCOL_VERSION);

    peerman.InitializeNode(&node);
    node.nVersion = 1;
    node.fSuccessfullyConnected = true;

    CConnmanTest::AddNode(connman, node);
}

BOOST_AUTO_TEST_CASE(stale_tip_peer_management)
{
    // The default -maxconnections, of which MAX_OUTBOUND_CONNECTIONS outbound and one feeler.
    constexpr int32_t nMaxOutbound{MAX_OUTBOUND_CONNECTIONS};

    const auto time_init{GetTime()};
    SetMockTime(time_init);
    const auto time_later{time_init + 10 * 60 * 60 + 1}; //STALE_CHECK_INTERVAL

    // A connection manager with these limits; the peer manager refers to it, so it is replaced first.
    m_node.peerman.reset();
    m_node.connman = std::make_unique<CConnman>(m_args, 0x1337, 0x1337);
    m_node.peerman.reset(new PeerManager(m_args, *m_node.connman, *m_node.chainman, *m_node.mempool, m_node.signals->Scheduler(), m_node.notifications));
    std::vector<CNode *> vNodes;

    // Mock some outbound peers
    for (int i=0; i<nMaxOutbound; ++i) {
        AddRandomOutboundPeer(vNodes, *m_node.peerman, *m_node.connman);
    }

    m_node.peerman->CheckForStaleTipAndEvictPeers();

    // No nodes should be marked for disconnection while we have no extra peers
    for (const CNode *node : vNodes) {
        BOOST_CHECK(node->fDisconnect == false);
    }

    SetMockTime(time_later);

    // Now tip should definitely be stale, and we should look for an extra
    // outbound peer
    m_node.peerman->CheckForStaleTipAndEvictPeers();
    BOOST_CHECK(m_node.connman->GetTryNewOutboundPeer());

    // Still no peers should be marked for disconnection
    for (const CNode *node : vNodes) {
        BOOST_CHECK(node->fDisconnect == false);
    }

    // If we add one more peer, something should get marked for eviction
    // on the next check (since we're mocking the time to be in the future, the
    // required time connected check should be satisfied).
    SetMockTime(time_init);
    AddRandomOutboundPeer(vNodes, *m_node.peerman, *m_node.connman);
    SetMockTime(time_later);

    m_node.peerman->CheckForStaleTipAndEvictPeers();
    for (int i=0; i<nMaxOutbound; ++i) {
        BOOST_CHECK(vNodes[i]->fDisconnect == false);
    }
    // Last added node should get marked for eviction
    BOOST_CHECK(vNodes.back()->fDisconnect == true);

    vNodes.back()->fDisconnect = false;

    // Update the last announced block time for the last
    // peer, and check that the next newest node gets evicted.
    m_node.peerman->UpdateLastBlockAnnounceTime(vNodes.back()->GetId(), GetTime());

    m_node.peerman->CheckForStaleTipAndEvictPeers();
    for (int i=0; i<nMaxOutbound-1; ++i) {
        BOOST_CHECK(vNodes[i]->fDisconnect == false);
    }
    BOOST_CHECK(vNodes[nMaxOutbound-1]->fDisconnect == true);
    BOOST_CHECK(vNodes.back()->fDisconnect == false);

    bool dummy;
    for (const CNode *node : vNodes) {
        m_node.peerman->FinalizeNode(node->GetId(), dummy);
    }

    CConnmanTest::ClearNodes(*m_node.connman);
}

BOOST_AUTO_TEST_CASE(DoS_banning)
{

    m_node.connman->ClearBanned();
    CAddress addr1(ip(0xa0b0c001), NODE_NONE);
    CNode dummyNode1(id++, NODE_NETWORK, INVALID_SOCKET, addr1, 0, 0, CAddress(), "", true);
    dummyNode1.SetSendVersion(PROTOCOL_VERSION);
    m_node.peerman->InitializeNode(&dummyNode1);
    dummyNode1.nVersion = 1;
    dummyNode1.fSuccessfullyConnected = true;
    {
        LOCK(cs_main);
        m_node.peerman->Misbehaving(dummyNode1.GetId(), 100); // Should get discouraged
    }
    {
        LOCK2(cs_main, dummyNode1.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode1);
    }
    BOOST_CHECK(m_node.connman->IsDiscouraged(addr1));
    BOOST_CHECK(!m_node.connman->IsBanned(addr1)); // Discouraged, not added to the ban list
    BOOST_CHECK(!m_node.connman->IsDiscouraged(ip(0xa0b0c001|0x0000ff00))); // Different IP, not discouraged

    CAddress addr2(ip(0xa0b0c002), NODE_NONE);
    CNode dummyNode2(id++, NODE_NETWORK, INVALID_SOCKET, addr2, 1, 1, CAddress(), "", true);
    dummyNode2.SetSendVersion(PROTOCOL_VERSION);
    m_node.peerman->InitializeNode(&dummyNode2);
    dummyNode2.nVersion = 1;
    dummyNode2.fSuccessfullyConnected = true;
    {
        LOCK(cs_main);
        m_node.peerman->Misbehaving(dummyNode2.GetId(), 50);
    }
    {
        LOCK2(cs_main, dummyNode2.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode2);
    }
    BOOST_CHECK(!m_node.connman->IsDiscouraged(addr2)); // 2 not discouraged yet...
    BOOST_CHECK(m_node.connman->IsDiscouraged(addr1));  // ... but 1 still should be
    {
        LOCK(cs_main);
        m_node.peerman->Misbehaving(dummyNode2.GetId(), 50);
    }
    {
        LOCK2(cs_main, dummyNode2.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode2);
    }
    BOOST_CHECK(m_node.connman->IsDiscouraged(addr2));

    bool dummy;
    m_node.peerman->FinalizeNode(dummyNode1.GetId(), dummy);
    m_node.peerman->FinalizeNode(dummyNode2.GetId(), dummy);
}

BOOST_AUTO_TEST_CASE(DoS_banscore)
{

    m_node.connman->ClearBanned();
    NodeArgsManager args;
    args.ForceSetArg("-banscore", "111"); // because 11 is my favorite number
    m_node.peerman.reset(new PeerManager(args, *m_node.connman, *m_node.chainman, *m_node.mempool, m_node.signals->Scheduler(), m_node.notifications));
    CAddress addr1(ip(0xa0b0c001), NODE_NONE);
    CNode dummyNode1(id++, NODE_NETWORK, INVALID_SOCKET, addr1, 3, 1, CAddress(), "", true);
    dummyNode1.SetSendVersion(PROTOCOL_VERSION);
    m_node.peerman->InitializeNode(&dummyNode1);
    dummyNode1.nVersion = 1;
    dummyNode1.fSuccessfullyConnected = true;
    {
        LOCK(cs_main);
        m_node.peerman->Misbehaving(dummyNode1.GetId(), 100);
    }
    {
        LOCK2(cs_main, dummyNode1.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode1);
    }
    BOOST_CHECK(!m_node.connman->IsDiscouraged(addr1));
    {
        LOCK(cs_main);
        m_node.peerman->Misbehaving(dummyNode1.GetId(), 10);
    }
    {
        LOCK2(cs_main, dummyNode1.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode1);
    }
    BOOST_CHECK(!m_node.connman->IsDiscouraged(addr1));
    {
        LOCK(cs_main);
        m_node.peerman->Misbehaving(dummyNode1.GetId(), 1);
    }
    {
        LOCK2(cs_main, dummyNode1.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode1);
    }
    BOOST_CHECK(m_node.connman->IsDiscouraged(addr1));

    bool dummy;
    m_node.peerman->FinalizeNode(dummyNode1.GetId(), dummy);
}

BOOST_AUTO_TEST_CASE(DoS_discourage_lasts)
{
    m_node.connman->ClearBanned();
    int64_t nStartTime = GetTime();
    SetMockTime(nStartTime); // Overrides future calls to GetTime()

    CAddress addr(ip(0xa0b0c001), NODE_NONE);
    CNode dummyNode(id++, NODE_NETWORK, INVALID_SOCKET, addr, 4, 4, CAddress(), "", true);
    dummyNode.SetSendVersion(PROTOCOL_VERSION);
    m_node.peerman->InitializeNode(&dummyNode);
    dummyNode.nVersion = 1;
    dummyNode.fSuccessfullyConnected = true;

    {
        LOCK(cs_main);
        m_node.peerman->Misbehaving(dummyNode.GetId(), 100);
    }
    {
        LOCK2(cs_main, dummyNode.cs_sendProcessing);
        m_node.peerman->SendMessages(&dummyNode);
    }
    BOOST_CHECK(m_node.connman->IsDiscouraged(addr));
    BOOST_CHECK(!m_node.connman->IsBanned(addr));

    // Discouragement does not expire with -bantime; only the rolling filter
    // ages it out, as later addresses are discouraged.
    SetMockTime(nStartTime+60*60*24+1);
    BOOST_CHECK(m_node.connman->IsDiscouraged(addr));
    SetMockTime(0);

    bool dummy;
    m_node.peerman->FinalizeNode(dummyNode.GetId(), dummy);
}

BOOST_AUTO_TEST_CASE(DoS_mapOrphans)
{
    CKey key;
    key.MakeNewKey(true);
    CBasicKeyStore keystore;
    keystore.AddKey(key);
    OrphanTxPoolTest orphans;

    // 50 orphan transactions:
    for (int i = 0; i < 50; i++)
    {
        CMutableTransaction tx;
        tx.vin.resize(1);
        tx.vin[0].prevout.n = 0;
        tx.vin[0].prevout.hashMalFix = InsecureRand256();
        tx.vin[0].scriptSig << OP_1;
        tx.vout.resize(1);
        tx.vout[0].nValue = 1*CENT;
        tx.vout[0].scriptPubKey = GetScriptForDestination(key.GetPubKey().GetID());

        orphans.AddOrphanTx(MakeTransactionRef(tx), i, MaxBlockSize());
    }

    // ... and 50 that depend on other orphans:
    for (int i = 0; i < 50; i++)
    {
        CTransactionRef txPrev = orphans.RandomOrphan();

        CMutableTransaction tx;
        tx.vin.resize(1);
        tx.vin[0].prevout.n = 0;
        tx.vin[0].prevout.hashMalFix = txPrev->GetHashMalFix();
        tx.vout.resize(1);
        tx.vout[0].nValue = 1*CENT;
        tx.vout[0].scriptPubKey = GetScriptForDestination(key.GetPubKey().GetID());
        SignSignature(keystore, *txPrev, tx, 0, SIGHASH_ALL);

        orphans.AddOrphanTx(MakeTransactionRef(tx), i, MaxBlockSize());
    }

    // This really-big orphan should be ignored:
    for (int i = 0; i < 10; i++)
    {
        CTransactionRef txPrev = orphans.RandomOrphan();

        CMutableTransaction tx;
        tx.vout.resize(1);
        tx.vout[0].nValue = 1*CENT;
        tx.vout[0].scriptPubKey = GetScriptForDestination(key.GetPubKey().GetID());
        tx.vin.resize(2777);
        for (unsigned int j = 0; j < tx.vin.size(); j++)
        {
            tx.vin[j].prevout.n = j;
            tx.vin[j].prevout.hashMalFix = txPrev->GetHashMalFix();
        }
        SignSignature(keystore, *txPrev, tx, 0, SIGHASH_ALL);
        // Re-use same signature for other inputs
        // (they don't have to be valid for this test)
        for (unsigned int j = 1; j < tx.vin.size(); j++)
            tx.vin[j].scriptSig = tx.vin[0].scriptSig;

        BOOST_CHECK(!orphans.AddOrphanTx(MakeTransactionRef(tx), i, MaxBlockSize()));
    }

    // Test EraseOrphansFor:
    for (NodeId i = 0; i < 3; i++)
    {
        size_t sizeBefore = orphans.Size();
        orphans.EraseOrphansFor(i);
        BOOST_CHECK(orphans.Size() < sizeBefore);
    }

    // Test LimitOrphanTxSize() function:
    orphans.LimitOrphanTxSize(40);
    BOOST_CHECK(orphans.Size() <= 40);
    orphans.LimitOrphanTxSize(10);
    BOOST_CHECK(orphans.Size() <= 10);
    orphans.LimitOrphanTxSize(0);
    BOOST_CHECK(orphans.Size() == 0);
}

BOOST_AUTO_TEST_CASE(DoS_orphan_size_limit)
{
    CMutableTransaction mtx;
    mtx.vin.resize(1);
    mtx.vin[0].prevout.n = 0;
    mtx.vin[0].prevout.hashMalFix = InsecureRand256();
    mtx.vin[0].scriptSig << OP_1;
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 1*CENT;
    const CTransactionRef tx = MakeTransactionRef(mtx);
    const uint32_t size = GetSerializeSize(*tx, SER_NETWORK, PROTOCOL_VERSION);

    // -maxorphantxsize, not -maxstandardtxsize, decides which orphans are kept.
    OrphanTxPoolTest orphans;
    {
        PolicySettingsOverride smallOrphans({{"-maxorphantxsize", std::to_string(size - 1)}});
        BOOST_CHECK(!orphans.AddOrphanTx(tx, 0, MaxBlockSize()));
    }
    {
        PolicySettingsOverride exactOrphans({{"-maxorphantxsize", std::to_string(size)}});
        BOOST_CHECK(orphans.AddOrphanTx(tx, 0, MaxBlockSize()));
    }
}

BOOST_AUTO_TEST_SUITE_END()
