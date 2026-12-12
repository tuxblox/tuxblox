// TuxBlox - Linux Compatibility Layer for the Roblox Engine
// Copyright (C) 2026 TuxBlox Developers
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program. If not, see <https://www.gnu.org/licenses/>.

#include "ui_payload.h"
#include "checksum.h"

namespace tuxblox {

namespace {
UiStackPayload& storage() {
    static UiStackPayload payload;
    return payload;
}
} // namespace

const UiStackPayload& uiStackPayload() {
    return storage();
}

void setUiStackPayload(const UiStackPayload& payload) {
    storage() = payload;
}

std::string uiPayloadDigest(const UiStackPayload& payload) {
    if (!payload.hasStack()) return std::string();
    if (!payload.hasUiBinary()) return payload.stackSha256;
    const std::string both = payload.stackSha256 + payload.uiBinarySha256;
    return sha256Bytes(reinterpret_cast<const unsigned char*>(both.data()), both.size());
}

bool uiStackPayloadMatches(const UiStackPayload& payload) {
    if (!payload.hasStack()) return false;
    if (sha256Bytes(payload.stack, payload.stackSize) != payload.stackSha256) return false;
    if (payload.hasUiBinary() && sha256Bytes(payload.uiBinary, payload.uiBinarySize) != payload.uiBinarySha256) return false;
    return true;
}

} // namespace tuxblox
