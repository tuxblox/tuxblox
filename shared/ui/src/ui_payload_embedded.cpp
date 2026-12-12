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
#include "ui_payload_digests.h"

extern "C" {
extern const unsigned char _binary_ui_stack_start[];
extern const unsigned char _binary_ui_stack_end[];
#ifdef TUXBLOX_HAS_UI_BINARY
extern const unsigned char _binary_ui_binary_start[];
extern const unsigned char _binary_ui_binary_end[];
#endif
}

namespace tuxblox {

UiStackPayload embeddedUiStackPayload() {
    UiStackPayload payload;
    payload.stack = _binary_ui_stack_start;
    payload.stackSize = static_cast<size_t>(_binary_ui_stack_end - _binary_ui_stack_start);
    payload.stackSha256 = TUXBLOX_UI_STACK_SHA256;
#ifdef TUXBLOX_HAS_UI_BINARY
    payload.uiBinary = _binary_ui_binary_start;
    payload.uiBinarySize = static_cast<size_t>(_binary_ui_binary_end - _binary_ui_binary_start);
    payload.uiBinarySha256 = TUXBLOX_UI_BINARY_SHA256;
#endif
    return payload;
}

} // namespace tuxblox
