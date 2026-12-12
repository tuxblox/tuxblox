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
#include <ctime>
#include <string>
#include <vector>

#include "lnk_resolver.h"

namespace tuxblox {

constexpr std::size_t kSessionHistoryLimit = 100;

struct HistoryEntry {
    LaunchTarget target = LaunchTarget::Player;
    std::time_t startedAt = 0;
    std::time_t endedAt = 0;
    std::string endedReason;
};

// Newest first. An unreadable file reads as empty.
std::vector<HistoryEntry> readSessionHistory(const std::string& installDir);

// Never throws: the session that just ended matters more.
void appendSessionHistory(const std::string& installDir, const HistoryEntry& entry);

} // namespace tuxblox
