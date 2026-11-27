// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <consensus/validation.h>
#include <key.h>
#include <nodeargsmanager.h>
#include <policy/packages.h>
#include <policy/policy.h>
#include <policy/policysettings.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <script/standard.h>
#include <tapyrusmodes.h>
#include <test/test_tapyrus.h>
#include <util.h>

#include <stdexcept>
#include <string>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(policysettings_tests, BasicTestingSetup)

/** Builds settings from the given options alone and returns its error, or "" if it starts. */
static std::string StartupError(const std::vector<std::pair<std::string, std::string>>& options)
{
    ArgsManager args;
    for (const auto& option : options) {
        args.ForceSetArg(option.first, option.second);
    }
    PolicySettings::Options policy_options;
    std::string error;
    NodeArgsManager(args).BuildPolicyOptions(policy_options, error);
    return error;
}

/** A one-input, one-output transaction paying 1 TPC to the given script. */
static CMutableTransaction SpendTo(const CScript& scriptPubKey)
{
    CMutableTransaction tx;
    tx.vin.resize(1);
    tx.vin[0].prevout.hashMalFix = InsecureRand256();
    tx.vin[0].prevout.n = 0;
    tx.vin[0].scriptSig = CScript() << std::vector<unsigned char>(72, 0) << std::vector<unsigned char>(33, 2);
    tx.vout.resize(1);
    tx.vout[0].nValue = ConsensusConstants::COIN;
    tx.vout[0].scriptPubKey = scriptPubKey;
    return tx;
}

static CScript BareMultisig(int32_t keys)
{
    std::vector<CPubKey> pubkeys;
    for (int32_t i = 0; i < keys; ++i) {
        CKey key;
        key.MakeNewKey(true);
        pubkeys.push_back(key.GetPubKey());
    }
    return GetScriptForMultisig(1, pubkeys);
}

BOOST_AUTO_TEST_CASE(new_option_defaults)
{
    const PolicySettings settings(PolicySettings::Options{});
    BOOST_CHECK_EQUAL(settings.maxStandardTxSize, 100000U);
    BOOST_CHECK_EQUAL(settings.minStandardTxSize, 82U);
    BOOST_CHECK_EQUAL(settings.maxScriptSigSize, 1650U);
    BOOST_CHECK_EQUAL(settings.maxBareMultisigKeys, 3U);
    BOOST_CHECK_EQUAL(settings.maxP2shSigOps, 15U);
    BOOST_CHECK_EQUAL(settings.maxReplacementCandidates, 100U);
    BOOST_CHECK_EQUAL(settings.orphanExpiry, 20 * 60);
    BOOST_CHECK_EQUAL(settings.maxTxFee, DEFAULT_TRANSACTION_MAXFEE);
    BOOST_CHECK_EQUAL(settings.maxPackageCount, 25U);
    BOOST_CHECK_EQUAL(settings.maxOrphanTxSize, 100000U);
}

BOOST_AUTO_TEST_CASE(new_option_ranges)
{
    BOOST_CHECK_EQUAL(StartupError({}), "");
    BOOST_CHECK_EQUAL(StartupError({{"-maxbaremultisigkeys", "0"}}), "-maxbaremultisigkeys value 0 is out of range [1, 20]");
    BOOST_CHECK_EQUAL(StartupError({{"-maxbaremultisigkeys", "21"}}), "-maxbaremultisigkeys value 21 is out of range [1, 20]");
    BOOST_CHECK_EQUAL(StartupError({{"-maxstandardtxsize", "0"}}), "-maxstandardtxsize value 0 is out of range [1, 4294967295]");
    // Above the block size limit is accepted; MaxStandardTxSize() caps it at use.
    BOOST_CHECK_EQUAL(StartupError({{"-maxstandardtxsize", "4000000"}}), "");
    BOOST_CHECK_EQUAL(StartupError({{"-maxstandardtxsize", "1000"}, {"-minstandardtxsize", "1001"}}), "-minstandardtxsize value 1001 is out of range [0, 1000]");
    BOOST_CHECK_EQUAL(StartupError({{"-maxpackagecount", "0"}}), "-maxpackagecount value 0 is out of range [1, 4294967295]");
    BOOST_CHECK_EQUAL(StartupError({{"-maxtxfee", "abc"}}), "Invalid amount for -maxtxfee=<amount>: 'abc'");
    // Below the relay fee of 0.00001 TPC/kB a transaction could never pay enough to be relayed.
    BOOST_CHECK(StartupError({{"-maxtxfee", "0.000001"}}).find("must be at least the minrelay fee") != std::string::npos);
    BOOST_CHECK_EQUAL(StartupError({{"-maxtxfee", "0.5"}}), "");
    BOOST_CHECK_EQUAL(StartupError({{"-orphanexpiry", "299"}}), "-orphanexpiry value 299 is out of range [300, 4294967295]");
    BOOST_CHECK_EQUAL(StartupError({{"-orphanexpiry", "300"}}), "");
    BOOST_CHECK_EQUAL(StartupError({{"-maxp2shsigops", "-1"}}), "-maxp2shsigops value -1 is out of range [0, 4294967295]");
    BOOST_CHECK_EQUAL(StartupError({{"-maxorphantxsize", "-1"}}), "-maxorphantxsize value -1 is out of range [0, 4294967295]");
    BOOST_CHECK_EQUAL(StartupError({{"-maxorphantxsize", "0"}}), "");
    // The package count may exceed the chain limits; CheckPackage bounds chains inside a package.
    BOOST_CHECK_EQUAL(StartupError({{"-maxpackagecount", "30"}, {"-limitancestorcount", "10"}}), "");
}

BOOST_AUTO_TEST_CASE(max_standard_tx_size_capped_at_block_size)
{
    // The fixture's history has the genesis block size limit, 1,000,000 bytes.
    ArgsManager args;
    args.ForceSetArg("-maxstandardtxsize", "4000000");
    BOOST_CHECK_EQUAL(PolicySettings(TestOptionsBuilder::Policy(NodeArgsManager(args))).MaxStandardTxSize(MaxBlockSize()), ConsensusConstants::MAX_BLOCK_SIZE);
    args.ForceSetArg("-maxstandardtxsize", "500000");
    BOOST_CHECK_EQUAL(PolicySettings(TestOptionsBuilder::Policy(NodeArgsManager(args))).MaxStandardTxSize(MaxBlockSize()), 500000U);
}

BOOST_AUTO_TEST_CASE(min_standard_tx_size_checked_against_capped_max)
{
    // Within the uncapped -maxstandardtxsize, so accepted at start; above the 1,000,000-byte block size limit.
    ArgsManager args;
    args.ForceSetArg("-maxstandardtxsize", "4000000");
    args.ForceSetArg("-minstandardtxsize", "2000000");
    const PolicySettings tooLarge(TestOptionsBuilder::Policy(NodeArgsManager(args)));
    BOOST_CHECK_EQUAL(tooLarge.CheckMinStandardTxSize(MaxBlockSize()), "-minstandardtxsize value 2000000 is above the largest standard transaction size 1000000 (-maxstandardtxsize, capped at the block size limit)");
    BOOST_CHECK_EQUAL(tooLarge.MinStandardTxSize(MaxBlockSize()), ConsensusConstants::MAX_BLOCK_SIZE);

    args.ForceSetArg("-minstandardtxsize", "1000000");
    const PolicySettings atLimit(TestOptionsBuilder::Policy(NodeArgsManager(args)));
    BOOST_CHECK_EQUAL(atLimit.CheckMinStandardTxSize(MaxBlockSize()), "");
    BOOST_CHECK_EQUAL(atLimit.MinStandardTxSize(MaxBlockSize()), 1000000U);
}

BOOST_AUTO_TEST_CASE(max_orphan_tx_size_capped_at_max_standard_tx_size)
{
    ArgsManager args;
    args.ForceSetArg("-maxorphantxsize", "200000");
    BOOST_CHECK_EQUAL(PolicySettings(TestOptionsBuilder::Policy(NodeArgsManager(args))).MaxOrphanTxSize(MaxBlockSize()), DEFAULT_MAX_STANDARD_TX_SIZE);
    args.ForceSetArg("-maxorphantxsize", "50000");
    BOOST_CHECK_EQUAL(PolicySettings(TestOptionsBuilder::Policy(NodeArgsManager(args))).MaxOrphanTxSize(MaxBlockSize()), 50000U);
    // Independent of -maxstandardtxsize below it.
    args.ForceSetArg("-maxstandardtxsize", "1000000");
    BOOST_CHECK_EQUAL(PolicySettings(TestOptionsBuilder::Policy(NodeArgsManager(args))).MaxOrphanTxSize(MaxBlockSize()), 50000U);
}

BOOST_AUTO_TEST_CASE(bare_multisig_options)
{
    std::string reason;
    BOOST_CHECK(IsStandardTx(CTransaction(SpendTo(BareMultisig(3))), reason, MaxBlockSize()));
    BOOST_CHECK(!IsStandardTx(CTransaction(SpendTo(BareMultisig(4))), reason, MaxBlockSize()));
    BOOST_CHECK_EQUAL(reason, "scriptpubkey");
    {
        PolicySettingsOverride fourKeys({{"-maxbaremultisigkeys", "4"}});
        BOOST_CHECK(IsStandardTx(CTransaction(SpendTo(BareMultisig(4))), reason, MaxBlockSize()));
    }
}

BOOST_AUTO_TEST_CASE(size_options)
{
    CKey key;
    key.MakeNewKey(true);
    const CMutableTransaction tx = SpendTo(GetScriptForDestination(key.GetPubKey().GetID()));
    const uint32_t size = ::GetSerializeSize(tx, SER_NETWORK, PROTOCOL_VERSION);
    std::string reason;
    BOOST_CHECK(IsStandardTx(CTransaction(tx), reason, MaxBlockSize()));
    {
        PolicySettingsOverride smallTx({{"-maxstandardtxsize", std::to_string(size - 1)}});
        BOOST_CHECK(!IsStandardTx(CTransaction(tx), reason, MaxBlockSize()));
        BOOST_CHECK_EQUAL(reason, "tx-size");
    }
    {
        PolicySettingsOverride smallScriptSig({{"-maxscriptsigsize", std::to_string(tx.vin[0].scriptSig.size() - 1)}});
        BOOST_CHECK(!IsStandardTx(CTransaction(tx), reason, MaxBlockSize()));
        BOOST_CHECK_EQUAL(reason, "scriptsig-size");
    }
}

BOOST_AUTO_TEST_CASE(package_count_option)
{
    Package package;
    for (int32_t i = 0; i < 3; ++i) {
        CKey key;
        key.MakeNewKey(true);
        package.push_back(MakeTransactionRef(SpendTo(GetScriptForDestination(key.GetPubKey().GetID()))));
    }
    CValidationState state;
    BOOST_CHECK(CheckPackage(package, state));
    PolicySettingsOverride twoTransactions({{"-maxpackagecount", "2"}});
    BOOST_CHECK(!CheckPackage(package, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "package-too-many-transactions");
}

BOOST_AUTO_TEST_SUITE_END()
