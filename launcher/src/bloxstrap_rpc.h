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

// The message format this implements is BloxstrapRPC, as used by Corestrap, formerly Bloxstrap (MIT, Copyright (c) 2022 pizzaboxer, https://github.com/selvoxel/corestrap). 
// Its notice is in third_party_licenses/corestrap/. This implementation of BloxstrapRPC matches the behavior of Corestrap.

#pragma once
#include <string>

#include "presence.h"

namespace tuxblox {

bool isBloxstrapRpcLine(const std::string& line);

bool applyBloxstrapRpcLine(const std::string& line, RpcOverride& into);

const std::size_t MaxLaunchDataLength = 200;

std::string rpcAssetLookupUrl(const std::string& assetId);

} // namespace tuxblox
