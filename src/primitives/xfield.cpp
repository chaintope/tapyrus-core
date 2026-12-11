// Copyright (c) 2019-2022 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <primitives/xfield.h>
#include <primitives/xfieldvalues.h>
#include <tinyformat.h>
#include <utilstrencodings.h>
#include <variant>

inline std::string XFieldAggPubKey::ToString() const {
    return HexStr(data);
}

inline std::string XFieldMaxBlockSize::ToString() const {
    return std::to_string(data);
}

std::string CXField::ToString() const {
    std::stringstream s;
    s << strprintf("CXField(xfieldType=%d, xfieldValue={%s})\n",
        (uint8_t)xfieldType, XFieldDataToString(xfieldValue).c_str());
    return s.str();
}

bool CXField::IsValid() const {
    return ::IsValid(this->xfieldType)
        && std::visit(XFieldValidityVisitor(), this->xfieldValue)
        && GetXFieldTypeFrom(this->xfieldValue) == this->xfieldType;
}

char GetXFieldDBKey(const XFieldData& xfieldValue) {
    switch(GetXFieldTypeFrom(xfieldValue))
    {
        case TAPYRUS_XFIELDTYPES::AGGPUBKEY:
            return XFieldAggPubKey::BLOCKTREE_DB_KEY;
        case TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE:
            return XFieldMaxBlockSize::BLOCKTREE_DB_KEY;
        case TAPYRUS_XFIELDTYPES::NONE:
        default:
            return '\0';
    }
}

std::string XFieldDataToString(const XFieldData &xfieldValue) {
    switch(GetXFieldTypeFrom(xfieldValue))
    {
        case TAPYRUS_XFIELDTYPES::AGGPUBKEY:
            return std::get<XFieldAggPubKey>(xfieldValue).ToString();
        case TAPYRUS_XFIELDTYPES::MAXBLOCKSIZE:
            return std::get<XFieldMaxBlockSize>(xfieldValue).ToString();
        case TAPYRUS_XFIELDTYPES::NONE:
        default:
            return "";
    }
}


void BadXFieldException::constructMessage(TAPYRUS_XFIELDTYPES type, const XFieldData& xfieldValue) {
    // The types as numbers; a uint8_t would be written as a character.
    const std::string typeNumber = std::to_string(static_cast<int>(type));
    if (unknown) {
        message = "Upgrade node. Unknown xfield found in block. Node cannot sync to the blockchain with xfieldType=" + typeNumber;
    } else {
        message = "Type and data mismatch in CXField. xfieldType=" + typeNumber
                + " expected=" + std::to_string(static_cast<int>(GetXFieldTypeFrom(xfieldValue)));
    }
}