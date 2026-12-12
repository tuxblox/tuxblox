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

#pragma once
#include <cstddef>
#include <string>

namespace tuxblox {

struct UiStackPayload {
    const unsigned char* stack = nullptr;
    size_t stackSize = 0;
    std::string stackSha256;
    const unsigned char* uiBinary = nullptr;
    size_t uiBinarySize = 0;
    std::string uiBinarySha256;

    bool hasStack() const { return stack != nullptr && stackSize != 0 && stackSha256.size() == 64; }
    bool hasUiBinary() const { return uiBinary != nullptr && uiBinarySize != 0 && uiBinarySha256.size() == 64; }
};

const UiStackPayload& uiStackPayload();

void setUiStackPayload(const UiStackPayload& payload);

UiStackPayload embeddedUiStackPayload();

std::string uiPayloadDigest(const UiStackPayload& payload);

bool uiStackPayloadMatches(const UiStackPayload& payload);

} // namespace tuxblox
