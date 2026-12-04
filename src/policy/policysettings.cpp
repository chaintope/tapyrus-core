// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <policy/policysettings.h>

#include <tinyformat.h>

#include <algorithm>

const PolicySettings* g_policy_settings = nullptr;

PolicySettings::PolicySettings(const OptionsBuilder& builder)
    : PolicySettings(builder.BuildPolicyOptions())
{
}

PolicySettings::PolicySettings(const Options& options)
    : incrementalRelayFee(options.incrementalRelayFee),
      minRelayTxFee(options.minRelayTxFee),
      dustRelayFee(options.dustRelayFee),
      blockMinTxFee(options.blockMinTxFee),
      maxTxFee(options.maxTxFee),
      bytesPerSigOp(options.bytesPerSigOp),
      acceptDatacarrier(options.acceptDatacarrier),
      maxDatacarrierBytes(options.maxDatacarrierBytes),
      acceptMultipleDatacarrier(options.acceptMultipleDatacarrier),
      acceptNonStdTxn(options.acceptNonStdTxn),
      enableReplacement(options.enableReplacement),
      persistMempool(options.persistMempool),
      ancestorLimit(options.ancestorLimit),
      ancestorSizeLimit(options.ancestorSizeLimit),
      descendantLimit(options.descendantLimit),
      descendantSizeLimit(options.descendantSizeLimit),
      maxOrphanTx(options.maxOrphanTx),
      maxOrphanTxSize(options.maxOrphanTxSize),
      blockReconstructionExtraTxn(options.blockReconstructionExtraTxn),
      feeFilter(options.feeFilter),
      whitelistRelay(options.whitelistRelay),
      whitelistForceRelay(options.whitelistForceRelay),
      maxStandardTxSize(options.maxStandardTxSize),
      minStandardTxSize(options.minStandardTxSize),
      maxScriptSigSize(options.maxScriptSigSize),
      maxBareMultisigKeys(options.maxBareMultisigKeys),
      maxP2shSigOps(options.maxP2shSigOps),
      maxReplacementCandidates(options.maxReplacementCandidates),
      orphanExpiry(options.orphanExpiry),
      maxPackageCount(options.maxPackageCount),
      blockMaxSize(options.blockMaxSize),
      blockFeatures(options.blockFeatures),
      printPriority(options.printPriority)
{
}

uint32_t PolicySettings::MaxStandardTxSize(uint32_t max_block_size) const
{
    return std::min(maxStandardTxSize, max_block_size);
}

uint32_t PolicySettings::MinStandardTxSize(uint32_t max_block_size) const
{
    return std::min(minStandardTxSize, MaxStandardTxSize(max_block_size));
}

uint32_t PolicySettings::MaxOrphanTxSize(uint32_t max_block_size) const
{
    return std::min(maxOrphanTxSize, MaxStandardTxSize(max_block_size));
}

std::string PolicySettings::CheckMinStandardTxSize(uint32_t max_block_size) const
{
    const uint32_t maxSize = MaxStandardTxSize(max_block_size);
    if (minStandardTxSize > maxSize) {
        return strprintf("-minstandardtxsize value %u is above the largest standard transaction size %u (-maxstandardtxsize, capped at the block size limit)", minStandardTxSize, maxSize);
    }
    return "";
}

