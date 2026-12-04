// Copyright (c) 2016-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <wallet/test/wallet_test_fixture.h>

#include <chain.h>
#include <chainstatemanager.h>

#include <rpc/rpctable.h>
#include <validationinterface.h>
#include <wallet/db.h>
#include <wallet/rpcwallet.h>

WalletTestingSetup::WalletTestingSetup(const std::string& chainName):
    TestingSetup(chainName), m_wallet(m_chain.get(), m_wallet_options, "mock", WalletDatabase::CreateMock())
{
    bool fFirstRun;
    m_wallet.LoadWallet(fFirstRun);
    {
        LOCK(m_wallet.cs_wallet);
        m_wallet.SetLastBlockProcessed(m_node.chainman->ActiveChain().Height(), m_node.chainman->ActiveChain().Tip()->GetBlockHash());
    }
    m_wallet_events.Start(*m_chain);
    m_wallet_events.Register(m_wallet);

    RegisterWalletRPCCommands(tableRPC);
}

WalletTestingSetup::~WalletTestingSetup()
{
    m_wallet_events.Unregister(m_wallet);
    // Stop does not wait for a node callback already inside the queue, so let those finish first.
    m_node.signals->ValidationSignals().SyncWithValidationInterfaceQueue();
    m_wallet_events.Stop();
}
