// Copyright (c) 2019-2021 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
#include <tapyrus-config.h>

#include <checkblock.h>
#include <clientversion.h>
#include <eccverifyhandle.h>
#include <util.h>
#include <utilargs.h>
#include <federationparams.h>
#include <networkselection.h>
#include <genesisblock.h>
#include <chainparams.h>
#include <utilstrencodings.h>
#include <key_io.h>
#include <streams.h>
#include <consensus/validation.h>
#include <validation.h>
#include <tinyformat.h>
#include <script/standard.h>
#include <stdio.h>
#include <blockverificationrules.h>

static const int CONTINUE_EXECUTION=-1;

static void SetupTapyrusGenesisArgs(ArgsManager& argsman)
{
    argsman.AddArg("-?", "This help message", false, OptionsCategory::OPTIONS);
    SetupFederationParamsOptions(argsman);

    // Signed Blocks options
    argsman.AddArg("-signblockpubkey=<pubkey>", "Sets the aggregate public key for Signed Blocks", false, OptionsCategory::GENESIS);
    argsman.AddArg("-signblockprivatekey=<privatekey-WIF>", "Optional. Sets the aggregate private key in WIF to be used to sign genesis block. If it is not set, this command creates no proof in genesis block.", false, OptionsCategory::GENESIS);

    // Genesis Block options
    argsman.AddArg("-time=<time>", "Specify genesis block time as UNIX Time. If this don't set, use current time.", false, OptionsCategory::GENESIS);
    argsman.AddArg("-address=<pay_to_address>", "Optional. Specify coinbase script pay to address.", false, OptionsCategory::GENESIS);

    // Dev mode option
    argsman.AddArg("-dev", "Specify dev environment.", false, OptionsCategory::GENESIS);
    argsman.AddArg("-generatekey", "Generate a public key, private key pair in dev mode.", false, OptionsCategory::GENESIS);

    // Hidden
    argsman.AddArg("-h", "", false, OptionsCategory::HIDDEN);
    argsman.AddArg("-help", "", false, OptionsCategory::HIDDEN);
}

//
// This function returns either one of EXIT_ codes when it's expected to stop the process or
// CONTINUE_EXECUTION when it's expected to continue further.
//
static int AppInit(ArgsManager& argsman, int argc, char* argv[])
{
    //
    // Parameters
    //
    SetupTapyrusGenesisArgs(argsman);
    std::string error;
    if (!argsman.ParseParameters(argc, argv, error)) {
        fprintf(stderr, "Error parsing command line arguments: %s\n", error.c_str());
        return EXIT_FAILURE;
    }

    if (argc < 2 || HelpRequested(argsman)) {
        // First part of help message is specific to this utility
        std::string strUsage = PACKAGE_NAME " tapyrus-genesis utility version " + FormatFullVersion() + "\n\n" +
                               "Usage:   tapyrus-genesis [options]\n" +
                               "         Create hex-encoded tapyrus genesis block\n" +
                               "\n";
        strUsage += argsman.GetHelpMessage();

        fprintf(stdout, "%s", strUsage.c_str());

        if (argc < 2) {
            fprintf(stderr, "Error: too few parameters\n");
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    }

    // Check for -dev parameter (Params() calls are only valid after this clause)
    if (!NetworkSelection::Select(argsman, error)) {
        fprintf(stderr, "Error: %s\n", error.c_str());
        return EXIT_FAILURE;
    }

    return CONTINUE_EXECUTION;
}

static int generateNewKeyPair()
{
    //generate a secret key
    CKey secret;
    secret.MakeNewKey(true);//compressed

    //generate its public key
    CPubKey pubkey = secret.GetPubKey();
    assert(pubkey.IsFullyValid());
    assert(secret.VerifyPubKey(pubkey));

    fprintf(stdout, "private key: %s\n", EncodeSecret(secret).c_str());
    fprintf(stdout, "public key: %s\n", HexStr(pubkey.begin(), pubkey.end()).c_str());

    return EXIT_SUCCESS;
}

static int generateGenesis(CPubKey aggpubkey, CKey& privatekey, long long blockTime, std::string& payToAddress)
{
    CBlock genesis { createGenesisBlock(aggpubkey, privatekey, blockTime, payToAddress) };

    // check validity against the genesis block's own rules
    const BlockVerificationRules consensusAtHeight(0, ConsensusConstants::MAX_BLOCK_SIZE, aggpubkey, SCRIPT_VERIFY_NONE);
    CValidationState state;
    bool fCheckProof = privatekey.IsValid();
    if(!CheckBlock(genesis, state, consensusAtHeight, fCheckProof)) {
        fprintf(stderr, "error: Consensus::CheckBlock: %s", FormatStateMessage(state).c_str());
        return EXIT_FAILURE;
    }

    // serialize
    CDataStream ss(SER_NETWORK, PROTOCOL_VERSION);
    ss << genesis;
    std::string genesis_hex = HexStr(ss.begin(), ss.end());

    // print
    fprintf(stdout, "%s\n", genesis_hex.c_str());
    return EXIT_SUCCESS;
}

static int CommandLine(const ArgsManager& argsman)
{
    // This is for using CKey.sign().
    ECC_Start();

    // This is for using CPubKey.verify(), and IsFullyValid() below.
    ECCVerifyHandle globalVerifyHandle;

    auto generateKey = argsman.GetBoolArg("-generatekey", false);
    if(generateKey && argsman.GetChainMode() != TAPYRUS_OP_MODE::DEV)
    {
        fprintf(stderr, "Error: generateKey is supported only in DEV mode.\n");
        return EXIT_FAILURE;
    }

    CPubKey aggpubkey;
    try {
        const std::string pubkey = argsman.GetArg("-signblockpubkey", "");
        if(pubkey.size())
        {
            std::vector<unsigned char> key( ParseHex(pubkey) );
            aggpubkey = CPubKey(key.begin(), key.end());
            if(!aggpubkey.IsFullyValid())
            {
                fprintf(stderr, "Error: Aggregate Public Key was invalid.\n");
                return EXIT_FAILURE;
            }
            if(!aggpubkey.IsCompressed())
            {
                fprintf(stderr, "Error: Uncompressed Aggregate Public Key is not supported.\n");
                return EXIT_FAILURE;
            }
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "Error: %s\n", e.what());
        return EXIT_FAILURE;
    }

    const std::string wif = argsman.GetArg("-signblockprivatekey", "");
    CKey privatekey(DecodeSecret(wif));
    if(wif.size() && !privatekey.IsValid())
    {
        fprintf(stderr, "Error: Aggregate private key was invalid.\n");
        return EXIT_FAILURE;
    }

    if(privatekey.IsValid() && aggpubkey != privatekey.GetPubKey())
    {
        fprintf(stderr, "Error: Aggregate private key does not correspond to given Aggregate public key.\n");
        return EXIT_FAILURE;
    }

    auto blockTime = argsman.GetArg("-time", 0);
    if(!blockTime) {
        blockTime = time(0);
    }

    auto payToAddress = argsman.GetArg("-address", "");
     if(payToAddress.size() && !IsValidDestinationString(payToAddress)) {
         fprintf(stderr, "Error: Invalid address specified in -address option.\n");
         return EXIT_FAILURE;
     }

    //generate after ECC initialization
    if(generateKey)
        return generateNewKeyPair();
    else
        return generateGenesis(aggpubkey, privatekey, blockTime, payToAddress);
}

int main(int argc, char* argv[])
{
    SetupEnvironment();

    ArgsManager argsman;
    try {
        const int ret = AppInit(argsman, argc, argv);
        if (ret != CONTINUE_EXECUTION)
            return ret;
    }
    catch (const std::exception& e) {
        PrintExceptionContinue(&e, "AppInit()");
        return EXIT_FAILURE;
    } catch (...) {
        PrintExceptionContinue(nullptr, "AppInit()");
        return EXIT_FAILURE;
    }

    int ret = EXIT_FAILURE;
    try {
        ret = CommandLine(argsman);
    }
    catch (const std::exception& e) {
        PrintExceptionContinue(&e, "CommandLine()");
    } catch (...) {
        PrintExceptionContinue(nullptr, "CommandLine()");
    }
    return ret;
}