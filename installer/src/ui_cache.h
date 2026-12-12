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

namespace tuxblox {

std::string uiCacheRoot();

std::string homeCacheRoot();

std::string uiCacheDir(const std::string& version, const std::string& sha256);

bool uiCacheIsComplete(const std::string& dir, const std::string& sha256);

void uiCacheMarkComplete(const std::string& dir, const std::string& sha256);

void uiCachePruneOthers(const std::string& keepDir);

} // namespace tuxblox
