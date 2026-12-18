// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <precomputedcolordata.h>

#include <chainstatemanager.h>
#include <coinsviewcache.h>
#include <consensus/validation.h>
#include <issuedcolorids.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>


PrecomputedColorData::PrecomputedColorData(const CTransaction& tx, const CCoinsViewCache& inputs, const ConsensusSettings& settings, int32_t blockHeight, const CIssuedColorIds& issued)
    : m_coinbase(tx.IsCoinBase()),
      m_cp2sh_colored_active(settings.IsActive(SCRIPT_VERIFY_CP2SH_COLORED, blockHeight))
{
    // Outputs first, so the inputs hash only the colorids some output can issue.
    bool needScriptColorId{false};
    bool needOutpointColorId{false};
    m_outputs.reserve(tx.vout.size());
    for (const CTxOut& txout : tx.vout) {
        Output out;
        out.value = txout.nValue;
        out.colorId = GetColorIdFromScript(txout.scriptPubKey);
        out.colored = txout.scriptPubKey.IsColoredScript();
        if (out.colorId.type == TokenTypes::REISSUABLE)
            needScriptColorId = true;
        else if (out.colorId.type != TokenTypes::NONE)
            needOutpointColorId = true;
        if (out.colorId.type == TokenTypes::NON_REISSUABLE || out.colorId.type == TokenTypes::NFT)
            out.issued = issued.IsIssued(out.colorId);
        m_output_balances[out.colorId] += out.value;
        m_outputs.push_back(std::move(out));
    }

    m_inputs.reserve(tx.vin.size());
    for (const CTxIn& txin : tx.vin) {
        const Coin& coin = inputs.AccessCoin(txin.prevout);
        Input in;
        in.colorId = GetColorIdFromScript(coin.out.scriptPubKey);
        in.nonstandardColored = in.colorId.type == TokenTypes::NONE && coin.out.scriptPubKey.IsColoredScript();
        in.spent = coin.IsSpent();
        // Hash once per input instead of once per (output, input) pair, and
        // only when an output carries a colorid of that kind.
        if (in.colorId.type == TokenTypes::NONE) {
            if (needOutpointColorId)
                in.outpointColorId = ColorIdentifier(txin.prevout, TokenTypes::NON_REISSUABLE);
            if (needScriptColorId && !in.nonstandardColored)
                in.scriptColorId = ColorIdentifier(coin.out.scriptPubKey);
        }
        // A reissuable token has no supply cap, so bound each value and the
        // running sum per colorid to keep the sum from overflowing.
        if (!m_first_out_of_range_input) {
            CAmount& sum = m_input_balances[in.colorId];
            const CAmount value{coin.out.nValue};
            if (MoneyRange(value) && MoneyRange(sum + value))
                sum += value;
            else
                m_first_out_of_range_input = m_inputs.size();
        }
        m_inputs.push_back(std::move(in));
    }

}

CAmount PrecomputedColorData::TpcIn() const
{
    const auto it = m_input_balances.find(ColorIdentifier());
    return it == m_input_balances.end() ? CAmount{0} : it->second;
}

CAmount PrecomputedColorData::TpcOut() const
{
    const auto it = m_output_balances.find(ColorIdentifier());
    return it == m_output_balances.end() ? CAmount{0} : it->second;
}

bool PrecomputedColorData::CheckOutputColorIds(CValidationState& state) const
{
    // Each NFT colorid must appear on exactly one output.
    std::map<ColorIdentifier, uint32_t> nftOutputCount;

    for (const PrecomputedColorData::Output& out : m_outputs) {
        if (!out.colored)
            continue;

        if (out.colorId.type == TokenTypes::NONE) {
            if (m_cp2sh_colored_active)
                return state.DoS(100, false, REJECT_INVALID, "bad-txns-nonstandard-opcolor");
            continue;
        }

        if (out.value <= 0)
            return state.DoS(100, false, REJECT_INVALID, "bad-txns-token-value");

        if (out.colorId.type == TokenTypes::NFT)
            nftOutputCount[out.colorId]++;

        // The first unspent input the colorid derives from: issued from a TPC
        // input, or transferred from an input of the same colorid.
        bool matchFound = false;
        bool isIssuance = false;
        for (const PrecomputedColorData::Input& in : m_inputs) {
            if (in.nonstandardColored) {
                if (m_cp2sh_colored_active)
                    return state.DoS(100, false, REJECT_INVALID, "bad-txns-nonstandard-opcolor");
                continue;
            }

            ColorIdentifier inColorId;
            switch (in.colorId.type) {
                case TokenTypes::NONE:
                    if (out.colorId.type == TokenTypes::REISSUABLE) {
                        inColorId = in.scriptColorId;
                    } else {
                        inColorId = in.outpointColorId;
                        inColorId.type = out.colorId.type;
                    }
                    break;
                case TokenTypes::REISSUABLE:
                case TokenTypes::NON_REISSUABLE:
                case TokenTypes::NFT:
                    inColorId = in.colorId;
                    break;
                default:
                    continue;
            }

            if (inColorId == out.colorId && !in.spent) {
                matchFound = true;
                isIssuance = in.colorId.type == TokenTypes::NONE;
                break;
            }
        }

        if (!matchFound)
            return state.DoS(100, false, REJECT_INVALID, "bad-txns-token-noinput");

        if (out.colorId.type == TokenTypes::NFT && out.value != 1)
            return state.DoS(100, false, REJECT_INVALID, "bad-txns-nft-amount");

        // A non-reissuable or NFT colorid is issued once; several outputs of one
        // non-reissuable issuance split its supply.
        if (isIssuance && out.issued)
            return state.DoS(100, false, REJECT_INVALID, "bad-txns-colorid-already-issued");
    }

    for (const auto& entry : nftOutputCount) {
        if (entry.second != 1)
            return state.DoS(100, false, REJECT_INVALID, "bad-txns-nft-output-count");
    }
    return true;
}

bool PrecomputedColorData::CheckTokenBalances(CValidationState& state, CAmount minFee) const
{
    const std::vector<PrecomputedColorData::Input>& inputs = m_inputs;
    const std::optional<size_t> outOfRange = m_first_out_of_range_input;
    for (size_t i = 0; i < inputs.size(); ++i) {
        // Before the softfork a non-standard OP_COLOR input counts as TPC.
        if (inputs[i].nonstandardColored && m_cp2sh_colored_active)
            return state.DoS(100, false, REJECT_INVALID, "bad-txns-nonstandard-opcolor");
        if (outOfRange == i)
            return state.DoS(100, false, REJECT_INVALID, "bad-txns-inputvalues-outofrange");
    }

    const CAmount tpcIn = TpcIn();
    const CAmount tpcOut = TpcOut();
    if (tpcIn <= 0)
        return state.Invalid(false, REJECT_INSUFFICIENTFEE, "bad-txns-token-without-fee");

    const TxColoredCoinBalancesMap& inBalances = m_input_balances;
    for (const auto& out : m_output_balances) {
        const auto in = inBalances.find(out.first);
        if (in == inBalances.end()) {
            // A colorid with no input is an issuance, paid for in TPC.
            if (tpcIn < 0 || tpcIn - tpcOut - minFee < 0)
                return state.Invalid(false, REJECT_INSUFFICIENTFEE, "bad-txns-token-insufficient");
        } else if (out.second > in->second) {
            return state.Invalid(false, REJECT_INVALID, "bad-txns-token-balance");
        }
    }
    return true;
}

void PrecomputedColorData::GetNewIssuances(std::set<ColorIdentifier>& issuances) const
{
    for (const PrecomputedColorData::Output& out : m_outputs) {
        if (out.colorId.type != TokenTypes::NON_REISSUABLE && out.colorId.type != TokenTypes::NFT)
            continue;
        for (const PrecomputedColorData::Input& in : m_inputs) {
            if (in.colorId.type != TokenTypes::NONE)
                continue;
            ColorIdentifier inColorId = in.outpointColorId;
            inColorId.type = out.colorId.type;
            if (inColorId == out.colorId) {
                issuances.insert(out.colorId);
                break;
            }
        }
    }
}
