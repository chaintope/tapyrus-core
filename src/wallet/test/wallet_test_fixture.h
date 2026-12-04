// Copyright (c) 2016-2018 The Bitcoin Core developers
// Copyright (c) 2019-2020 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_WALLET_TEST_WALLET_TEST_FIXTURE_H
#define BITCOIN_WALLET_TEST_WALLET_TEST_FIXTURE_H

#include <interfaces/chain.h>
#include <test/test_tapyrus.h>

#include <wallet/wallet.h>
#include <wallet/walleteventqueue.h>

#include <memory>

/** Testing setup and teardown for wallet.
 */
struct WalletTestingSetup: public TestingSetup {
    explicit WalletTestingSetup(const std::string& chainName = TAPYRUS_MODES::PROD);
    ~WalletTestingSetup();

    std::unique_ptr<interfaces::Chain> m_chain{interfaces::MakeChain(m_node)};
    const WalletOptions m_wallet_options = m_args.BuildWalletOptions();
    CWallet m_wallet;
    //! Delivers m_wallet's validation events on a wallet thread, as the node does.
    WalletEventQueue m_wallet_events;
};

#endif // BITCOIN_WALLET_TEST_WALLET_TEST_FIXTURE_H
