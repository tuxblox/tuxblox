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
#include <string>

#include "ui_payload.h"

namespace tuxblox {

const char* const kPayloadMarkerName = ".payload";

// Empty on success or when the tree already matches, otherwise why not. Never throws.
std::string placeUiStack(const UiStackPayload& payload, const std::string& stackRoot);

// The cache directory for this digest, or empty when there is no usable cache.
std::string uiStackCacheDir(const std::string& digest);

// The install's own folder when its parent is writable, else the cache, else empty.
std::string uiStackDestination(const std::string& beside, const std::string& digest);

// Empty on success, otherwise why not.
std::string placeEmbeddedUiStack();

// Beside the binary, unless only the cache holds the module.
std::string uiStackRoot(const std::string& selfExePath);

std::string uiModulePath(const std::string& selfExePath);

std::string interfaceStackRoot();

} // namespace tuxblox
