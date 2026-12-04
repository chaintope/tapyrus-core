// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <xfieldindex.h>

#include <blockindex.h>
#include <consensusconstants.h>
#include <primitives/block.h>
#include <primitives/xfield.h>
#include <univalue.h>

#include <algorithm>
#include <mutex>

void CXFieldIndex::Init(const CBlock& genesis)
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    m_genesis_aggpubkey = std::get<XFieldAggPubKey>(genesis.xfield.xfieldValue);
    m_genesis_max_block_size = XFieldMaxBlockSize(ConsensusConstants::MAX_BLOCK_SIZE);
    m_genesis_hash = genesis.GetHash();
}

bool CXFieldIndex::Add(const CBlockIndex& index)
{
    const TAPYRUS_XFIELDTYPES type = index.xfield.xfieldType;
    if (index.nHeight <= 0 || type == TAPYRUS_XFIELDTYPES::NONE || !index.xfield.IsValid())
        return false;

    std::unique_lock<std::shared_mutex> lock(m_mutex);
    // A header repeating the value it already has changes nothing.
    if (ValueAfterLocked(type, index.pprev) == index.xfield.xfieldValue)
        return false;

    // Sibling headers can each change it at the same height; each is kept once.
    auto& changes = m_changes[type];
    const auto [first, last] = changes.equal_range(index.nHeight);
    for (auto it = first; it != last; ++it) {
        if (it->second == &index)
            return false;
    }
    changes.emplace(index.nHeight, &index);
    UpdateReorgHeightLocked();
    return true;
}

void CXFieldIndex::Remove(const CBlockIndex& index)
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    const auto changes = m_changes.find(index.xfield.xfieldType);
    if (changes == m_changes.end())
        return;
    const auto [first, last] = changes->second.equal_range(index.nHeight);
    for (auto it = first; it != last; ++it) {
        if (it->second == &index) {
            changes->second.erase(it);
            UpdateReorgHeightLocked();
            return;
        }
    }
}

void CXFieldIndex::SetTip(const CBlockIndex* tip)
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    m_tip = tip;
    UpdateReorgHeightLocked();
}

void CXFieldIndex::Clear()
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    m_changes.clear();
    m_tip = nullptr;
    m_reorg_height = 0;
}

XFieldData CXFieldIndex::ValueAfter(TAPYRUS_XFIELDTYPES type, const CBlockIndex* prev) const
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);
    return ValueAfterLocked(type, prev);
}

XFieldData CXFieldIndex::ValueAfterLocked(TAPYRUS_XFIELDTYPES type, const CBlockIndex* prev) const
{
    const auto changes = m_changes.find(type);
    if (!prev || changes == m_changes.end())
        return GenesisValue(type);
    // The latest change at or below prev's height that is on prev's branch;
    // normally the first one tried is.
    for (auto it = changes->second.upper_bound(prev->nHeight); it != changes->second.begin();) {
        --it;
        if (prev->GetAncestor(it->first) == it->second)
            return it->second->xfield.xfieldValue;
    }
    return GenesisValue(type);
}

XFieldData CXFieldIndex::GenesisValue(TAPYRUS_XFIELDTYPES type) const
{
    switch (type) {
    case TAPYRUS_XFIELDTYPES::AGGPUBKEY:
        return m_genesis_aggpubkey;
    case TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE:
        return m_genesis_max_block_size;
    case TAPYRUS_XFIELDTYPES::NONE:
        break;
    }
    return XFieldEmpty();
}

uint32_t CXFieldIndex::GetCurrentMaxBlockSize() const
{
    XFieldMaxBlockSize maxBlockSize;
    GetLatest(TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE, maxBlockSize);
    return maxBlockSize.data;
}

uint32_t CXFieldIndex::GetMaxBlockSigops() const
{
    XFieldMaxBlockSize maxBlockSize;
    GetLatest(TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE, maxBlockSize);
    return maxBlockSize.GetMaxBlockSigops();
}

int32_t CXFieldIndex::GetReorgHeight() const
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);
    return m_reorg_height;
}

void CXFieldIndex::UpdateReorgHeightLocked()
{
    m_reorg_height = 0;
    for (const TAPYRUS_XFIELDTYPES type : XFIELDTYPES_INIT_LIST) {
        m_reorg_height = std::max(m_reorg_height, ActiveChangesLocked(type).back().height);
    }
}

std::vector<CXFieldIndex::Change> CXFieldIndex::ActiveChanges(TAPYRUS_XFIELDTYPES type) const
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);
    return ActiveChangesLocked(type);
}

std::vector<CXFieldIndex::Change> CXFieldIndex::ActiveChangesLocked(TAPYRUS_XFIELDTYPES type) const
{
    std::vector<Change> active{{GenesisValue(type), 0, m_genesis_hash}};
    const auto changes = m_changes.find(type);
    if (changes == m_changes.end())
        return active;
    if (!m_tip)
        return active;
    // Headers above the tip or on another branch are not connected.
    for (auto it = changes->second.begin(); it != changes->second.end() && it->first <= m_tip->nHeight; ++it) {
        if (m_tip->GetAncestor(it->first) == it->second)
            active.push_back({it->second->xfield.xfieldValue, it->first + 1, it->second->GetBlockHash()});
    }
    return active;
}

void CXFieldIndex::ToUniValue(TAPYRUS_XFIELDTYPES type, UniValue* xfieldChanges) const
{
    *xfieldChanges = UniValue(UniValue::VARR);
    for (const Change& change : ActiveChanges(type)) {
        UniValue changeObj(UniValue::VOBJ);
        changeObj.pushKV(XFieldDataToString(change.value), change.height);
        xfieldChanges->push_back(changeObj);
    }
}
