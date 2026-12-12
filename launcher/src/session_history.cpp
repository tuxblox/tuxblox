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

#include "session_history.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

#include "json.hpp"

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

// Not under logs/: the installer empties that on every upgrade.
std::string historyPath(const std::string& installDir) {
    return installDir + "/sessions.json";
}

const char* targetKey(LaunchTarget target) {
    return target == LaunchTarget::Player ? "player" : "studio";
}

LaunchTarget targetFromKey(const std::string& key) {
    return key == "studio" ? LaunchTarget::Studio : LaunchTarget::Player;
}

} // namespace

std::vector<HistoryEntry> readSessionHistory(const std::string& installDir) {
    std::vector<HistoryEntry> entries;
    try {
        std::ifstream file(historyPath(installDir));
        if (!file) return entries;
        const nlohmann::json parsed = nlohmann::json::parse(file, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_array()) return {};
        for (const auto& item : parsed) {
            if (!item.is_object()) continue;
            HistoryEntry entry;
            entry.target = targetFromKey(item.value("target", std::string("player")));
            entry.startedAt = item.value("started", std::time_t(0));
            entry.endedAt = item.value("ended", std::time_t(0));
            entry.endedReason = item.value("reason", std::string());
            entries.push_back(entry);
        }
    } catch (...) {
        return {};
    }
    std::sort(entries.begin(), entries.end(), [](const HistoryEntry& a, const HistoryEntry& b) {
        return a.startedAt > b.startedAt;
    });
    return entries;
}

void appendSessionHistory(const std::string& installDir, const HistoryEntry& entry) {
    try {
        std::vector<HistoryEntry> entries = readSessionHistory(installDir);
        entries.insert(entries.begin(), entry);
        std::sort(entries.begin(), entries.end(), [](const HistoryEntry& a, const HistoryEntry& b) {
            return a.startedAt > b.startedAt;
        });
        if (entries.size() > kSessionHistoryLimit) entries.resize(kSessionHistoryLimit);

        nlohmann::json out = nlohmann::json::array();
        for (const HistoryEntry& item : entries) {
            out.push_back({{"target", targetKey(item.target)},
                           {"started", item.startedAt},
                           {"ended", item.endedAt},
                           {"reason", item.endedReason}});
        }

        const std::string path = historyPath(installDir);
        const std::string temporary = path + ".incoming";
        {
            std::ofstream file(temporary, std::ios::trunc);
            if (!file) return;
            file << out.dump(2) << "\n";
            if (!file) return;
        }
        std::error_code ec;
        fs::rename(temporary, path, ec);
    } catch (...) {
    }
}

} // namespace tuxblox
