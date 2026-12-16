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
#include <vector>

namespace tuxblox {

// Roblox's content store, sharded into hex folders.
std::string clientCachePath(const std::string& installDir);

// both halves: Studio's inside the drive, the Player's beside it
std::vector<std::string> clientCachePaths(const std::string& installDir);

// true when the store is there at all.
bool clientCacheExists(const std::string& path);

// zero when absent. Never throws: files vanish mid-walk.
unsigned long long measureClientCache(const std::string& path);

// empties it, keeping the folder. Refuses a non-cache path.
bool clearClientCache(const std::string& path);

std::string robloxScratchPath();

bool clearRobloxScratch(const std::string& path);

} // namespace tuxblox
