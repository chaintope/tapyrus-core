// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_POLICY_POLICYSETTINGS_H
#define TAPYRUS_POLICY_POLICYSETTINGS_H

#include <amount.h>
#include <consensusconstants.h>
#include <policy/feerate.h>
#include <policy/policyconstants.h>

#include <cstdint>
#include <string>

/** Default for -minrelaytxfee, minimum relay fee for transactions */
static const unsigned int DEFAULT_MIN_RELAY_TX_FEE = 1000;
/** Default for -incrementalrelayfee, which sets the minimum feerate increase for mempool limiting or BIP 125 replacement **/
static const unsigned int DEFAULT_INCREMENTAL_RELAY_FEE = 1000;
/** Min feerate for defining dust. Historically this has been based on the
 * minRelayTxFee, however changing the dust limit changes which transactions are
 * standard and should be done with care and ideally rarely. It makes sense to
 * only increase the dust limit after prior releases were already not creating
 * outputs below the new threshold */
static const unsigned int DUST_RELAY_TX_FEE = 3000;
/** Default for -blockmintxfee, which sets the minimum feerate for a transaction in blocks created by mining code **/
static const unsigned int DEFAULT_BLOCK_MIN_TX_FEE = 1000;
/** Default blockmax size, which controls the range of block size the mining code will create **/
static const unsigned int DEFAULT_BLOCK_MAX_SIZE = ConsensusConstants::MAX_BLOCK_SIZE - 1000;
/** Default for -bytespersigop */
static const unsigned int DEFAULT_BYTES_PER_SIGOP = 20;
static const bool DEFAULT_ACCEPT_DATACARRIER = true;
static const bool DEFAULT_ACCEPT_MULTIPLE_DATACARRIER = false;
/**
 * Default for -datacarriersize. 80 bytes of data, +1 for OP_RETURN,
 * +2 for the pushdata opcodes.
 */
static const unsigned int MAX_OP_RETURN_RELAY = 83;
/** Default for -mempoolreplacement */
static const bool DEFAULT_ENABLE_REPLACEMENT = true;
/** Default for -maxmempool, maximum megabytes of mempool memory usage */
static const unsigned int DEFAULT_MAX_MEMPOOL_SIZE = 300;
/** Default for -mempoolexpiry, expiration time for mempool transactions in hours */
static const unsigned int DEFAULT_MEMPOOL_EXPIRY = 336;
/** Default for -persistmempool */
static const bool DEFAULT_PERSIST_MEMPOOL = true;
/** Default for -limitancestorcount, max number of in-mempool ancestors */
static const unsigned int DEFAULT_ANCESTOR_LIMIT = 25;
/** Default for -limitancestorsize, maximum kilobytes of tx + all in-mempool ancestors */
static const unsigned int DEFAULT_ANCESTOR_SIZE_LIMIT = 101;
/** Default for -limitdescendantcount, max number of in-mempool descendants */
static const unsigned int DEFAULT_DESCENDANT_LIMIT = 25;
/** Default for -limitdescendantsize, maximum kilobytes of in-mempool descendants */
static const unsigned int DEFAULT_DESCENDANT_SIZE_LIMIT = 101;
/** Default for -maxorphantx, maximum number of orphan transactions kept in memory */
static const unsigned int DEFAULT_MAX_ORPHAN_TRANSACTIONS = 100;
/** Default for -maxorphantxsize, the largest orphan transaction kept in memory */
static const uint32_t DEFAULT_MAX_ORPHAN_TX_SIZE = 100000;
/** Default number of orphan+recently-replaced txn to keep around for block reconstruction */
static const unsigned int DEFAULT_BLOCK_RECONSTRUCTION_EXTRA_TXN = 100;
/** Default for using fee filter */
static const bool DEFAULT_FEEFILTER = true;
/** Default for -whitelistrelay. */
static const bool DEFAULT_WHITELISTRELAY = true;
/** Default for -whitelistforcerelay. */
static const bool DEFAULT_WHITELISTFORCERELAY = true;
/** Default for -maxstandardtxsize, the largest transaction we relay and mine, capped at the block size limit */
static const unsigned int DEFAULT_MAX_STANDARD_TX_SIZE = 100000;
/** Default for -minstandardtxsize, the smallest transaction we relay and mine */
static const unsigned int DEFAULT_MIN_STANDARD_TX_SIZE = 82;
/**
 * Default for -maxscriptsigsize. The biggest standard txin is a 15-of-15 P2SH
 * multisig with compressed keys (remember the 520 byte limit on redeemScript
 * size). That works out to a (15*(33+1))+3=513 byte redeemScript,
 * 513+1+15*(73+1)+3=1627 bytes of scriptSig, which we round off to 1650 bytes
 * for some minor future-proofing. That's also enough to spend a 20-of-20
 * CHECKMULTISIG scriptPubKey, though such a scriptPubKey is not standard.
 */
static const unsigned int DEFAULT_MAX_SCRIPTSIG_SIZE = 1650;
/** Default for -maxbaremultisigkeys: up to x-of-3 bare multisig is standard */
static const unsigned int DEFAULT_MAX_BAREMULTISIG_KEYS = 3;
/** Default for -maxp2shsigops, the most signature check operations in a standard P2SH script */
static const unsigned int DEFAULT_MAX_P2SH_SIGOPS = 15;
/** Default for -maxreplacementcandidates, the most mempool transactions one replacement may evict */
static const unsigned int DEFAULT_MAX_REPLACEMENT_CANDIDATES = 100;
/** Default for -maxtxfee, the most fees a single transaction may pay */
static const CAmount DEFAULT_TRANSACTION_MAXFEE = 0.1 * ConsensusConstants::COIN;
/** Default for -orphanexpiry, expiration time for orphan transactions in seconds */
static const int64_t DEFAULT_ORPHAN_TX_EXPIRE_TIME = 20 * 60;
/** Seconds between sweeps of expired orphans, so also the shortest -orphanexpiry that can be honoured */
static constexpr int64_t ORPHAN_TX_EXPIRE_INTERVAL = 5 * 60;
/** Default for -printpriority, whether block creation logs each transaction's fee rate */
static const bool DEFAULT_PRINTPRIORITY = false;
/** Default for -maxpackagecount, the most transactions in a package */
static const unsigned int DEFAULT_MAX_PACKAGE_COUNT = 25;
// A package's transactions may form a single chain, which must fit the mempool's ancestor and
// descendant limits. Ensure that, at their defaults, those limits admit a full-size chain package.
static_assert(DEFAULT_DESCENDANT_LIMIT >= DEFAULT_MAX_PACKAGE_COUNT);
static_assert(DEFAULT_ANCESTOR_LIMIT >= DEFAULT_MAX_PACKAGE_COUNT);

/**
 * What this node relays, keeps in its mempool and mines: read once from
 * tapyrus.conf and the command line at start-up and never reloaded.
 */
struct PolicySettings : PolicyConstants
{
    /** The policy options; each field is the PolicySettings field of the same name. */
    struct Options {
        CFeeRate incrementalRelayFee{DEFAULT_INCREMENTAL_RELAY_FEE};
        CFeeRate minRelayTxFee{DEFAULT_MIN_RELAY_TX_FEE};
        CFeeRate dustRelayFee{DUST_RELAY_TX_FEE};
        CFeeRate blockMinTxFee{DEFAULT_BLOCK_MIN_TX_FEE};
        CAmount maxTxFee{DEFAULT_TRANSACTION_MAXFEE};
        uint32_t bytesPerSigOp{DEFAULT_BYTES_PER_SIGOP};
        bool acceptDatacarrier{DEFAULT_ACCEPT_DATACARRIER};
        uint32_t maxDatacarrierBytes{MAX_OP_RETURN_RELAY};
        bool acceptMultipleDatacarrier{DEFAULT_ACCEPT_MULTIPLE_DATACARRIER};
        bool acceptNonStdTxn{false};
        bool enableReplacement{DEFAULT_ENABLE_REPLACEMENT};
        bool persistMempool{DEFAULT_PERSIST_MEMPOOL};
        int64_t ancestorLimit{DEFAULT_ANCESTOR_LIMIT};
        int64_t ancestorSizeLimit{int64_t{DEFAULT_ANCESTOR_SIZE_LIMIT} * 1000};
        int64_t descendantLimit{DEFAULT_DESCENDANT_LIMIT};
        int64_t descendantSizeLimit{int64_t{DEFAULT_DESCENDANT_SIZE_LIMIT} * 1000};
        uint32_t maxOrphanTx{DEFAULT_MAX_ORPHAN_TRANSACTIONS};
        uint32_t maxOrphanTxSize{DEFAULT_MAX_ORPHAN_TX_SIZE};
        int64_t blockReconstructionExtraTxn{DEFAULT_BLOCK_RECONSTRUCTION_EXTRA_TXN};
        bool feeFilter{DEFAULT_FEEFILTER};
        bool whitelistRelay{DEFAULT_WHITELISTRELAY};
        bool whitelistForceRelay{DEFAULT_WHITELISTFORCERELAY};
        uint32_t maxStandardTxSize{DEFAULT_MAX_STANDARD_TX_SIZE};
        uint32_t minStandardTxSize{DEFAULT_MIN_STANDARD_TX_SIZE};
        uint32_t maxScriptSigSize{DEFAULT_MAX_SCRIPTSIG_SIZE};
        uint32_t maxBareMultisigKeys{DEFAULT_MAX_BAREMULTISIG_KEYS};
        uint32_t maxP2shSigOps{DEFAULT_MAX_P2SH_SIGOPS};
        uint32_t maxReplacementCandidates{DEFAULT_MAX_REPLACEMENT_CANDIDATES};
        int64_t orphanExpiry{DEFAULT_ORPHAN_TX_EXPIRE_TIME};
        uint32_t maxPackageCount{DEFAULT_MAX_PACKAGE_COUNT};
        uint32_t blockMaxSize{DEFAULT_BLOCK_MAX_SIZE};
        int32_t blockFeatures{ConsensusConstants::TAPYRUS_BLOCK_FEATURES};
        bool printPriority{DEFAULT_PRINTPRIORITY};
    };

    /** Builds the options from the arguments; implemented by NodeArgsManager, which keeps the argument names. */
    class OptionsBuilder
    {
    public:
        //! @throws OptionsError for an invalid policy option.
        virtual Options BuildPolicyOptions() const = 0;

    protected:
        ~OptionsBuilder() = default;
    };

    //! @throws OptionsError for an invalid policy option.
    explicit PolicySettings(const OptionsBuilder& builder);

    /** The minimum feerate increase for mempool limiting and BIP 125 replacement. */
    const CFeeRate incrementalRelayFee;
    /** Fees smaller than this are considered zero fee for relaying, mining and transaction creation. */
    const CFeeRate minRelayTxFee;
    /** Outputs worth less than they cost to spend at this feerate are dust. */
    const CFeeRate dustRelayFee;
    /** The lowest feerate of a transaction in blocks this node creates. */
    const CFeeRate blockMinTxFee;
    /** The most fees a single transaction may pay: the wallet's own, and the raw-transaction RPCs' unless allowhighfees is set. */
    const CAmount maxTxFee;
    /** Equivalent bytes per sigop in transactions for relay and mining. */
    const uint32_t bytesPerSigOp;
    const bool acceptDatacarrier;
    /** Maximum size of TX_NULL_DATA scripts that this node considers standard. */
    const uint32_t maxDatacarrierBytes;
    const bool acceptMultipleDatacarrier;
    /** Relay and mine non-standard transactions (dev mode, DEBUG builds only). */
    const bool acceptNonStdTxn;
    const bool enableReplacement;

    const bool persistMempool;
    const int64_t ancestorLimit;
    /** In bytes. */
    const int64_t ancestorSizeLimit;
    const int64_t descendantLimit;
    /** In bytes. */
    const int64_t descendantSizeLimit;

    const uint32_t maxOrphanTx;
    /** The -maxorphantxsize option; use MaxOrphanTxSize(), which caps it at MaxStandardTxSize(). */
    const uint32_t maxOrphanTxSize;
    const int64_t blockReconstructionExtraTxn;
    const bool feeFilter;
    const bool whitelistRelay;
    const bool whitelistForceRelay;

    /** The -maxstandardtxsize option; use MaxStandardTxSize(), which caps it at the block size limit. */
    const uint32_t maxStandardTxSize;
    /** The -minstandardtxsize option; use MinStandardTxSize(), which caps it at MaxStandardTxSize(). */
    const uint32_t minStandardTxSize;
    const uint32_t maxScriptSigSize;
    const uint32_t maxBareMultisigKeys;
    const uint32_t maxP2shSigOps;
    const uint32_t maxReplacementCandidates;
    /** Orphan transaction expiry, in seconds. */
    const int64_t orphanExpiry;
    /** The most transactions in a package; CheckPackage bounds the chains inside it by the ancestor and descendant limits. */
    const uint32_t maxPackageCount;

    /** Size of the blocks this node creates, before clamping to the block size limit. */
    const uint32_t blockMaxSize;
    /** nFeatures of the blocks this node creates in dev mode. */
    const int32_t blockFeatures;
    /** Block creation logs each transaction's fee rate. */
    const bool printPriority;

    /** The largest transaction we relay and mine: -maxstandardtxsize, capped at the latest block size limit. */
    uint32_t MaxStandardTxSize(uint32_t max_block_size) const;
    /** The smallest transaction we relay and mine: -minstandardtxsize, capped at MaxStandardTxSize(). */
    uint32_t MinStandardTxSize(uint32_t max_block_size) const;
    /** The largest orphan transaction kept: -maxorphantxsize, capped at MaxStandardTxSize(). */
    uint32_t MaxOrphanTxSize(uint32_t max_block_size) const;
    /**
     * The start-up error when -minstandardtxsize exceeds MaxStandardTxSize(), or "".
     * Checked once the chainstate has loaded, as the block size limit comes from it.
     */
    std::string CheckMinStandardTxSize(uint32_t max_block_size) const;

private:
    //! Each setting is the options' field of the same name.
    explicit PolicySettings(const Options& options);
};

/**
 * Points at NodeContext's PolicySettings for code that has no context yet.
 * It goes once every user is passed the context.
 */
extern const PolicySettings* g_policy_settings;

#endif // TAPYRUS_POLICY_POLICYSETTINGS_H
