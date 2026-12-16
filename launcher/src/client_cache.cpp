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

#include "client_cache.h"

#include "prefix_user.h"

#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

constexpr const char* kCacheFolder = "rbx-storage";
constexpr const char* kScratchFolder = "rbxcache";

} // namespace

std::string clientCachePath(const std::string& installDir) {
    // the layer relocates the data: ask the drive.
    return robloxDataDir(installDir) + "/" + kCacheFolder;
}

std::vector<std::string> clientCachePaths(const std::string& installDir) {
    return {clientCachePath(installDir),
            (fs::path(installDir) / "RobloxPlayer" / kCacheFolder).string()};
}

bool clientCacheExists(const std::string& path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
}

unsigned long long measureClientCache(const std::string& path) {
    std::error_code ec;
    if (!fs::is_directory(path, ec)) return 0;

    unsigned long long total = 0;
    fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code entryEc;
        if (!it->is_regular_file(entryEc) || entryEc) continue;
        const auto size = it->file_size(entryEc);
        if (!entryEc) total += static_cast<unsigned long long>(size);
    }
    // A vanished shard ends iteration: resume past it.
    while (ec && it != end) {
        ec.clear();
        it.increment(ec);
        for (; !ec && it != end; it.increment(ec)) {
            std::error_code entryEc;
            if (!it->is_regular_file(entryEc) || entryEc) continue;
            const auto size = it->file_size(entryEc);
            if (!entryEc) total += static_cast<unsigned long long>(size);
        }
    }
    return total;
}

bool clearClientCache(const std::string& path) {
    std::error_code ec;
    if (fs::path(path).filename() != kCacheFolder) return false;
    if (!fs::is_directory(path, ec)) return false;

    for (const auto& entry : fs::directory_iterator(path, ec)) {
        if (ec) return false;
        fs::remove_all(entry.path(), ec);
    }
    return fs::is_empty(path, ec) && !ec;
}

std::string robloxScratchPath() {
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') return std::string();
    return (fs::path(home) / ".cache" / "tuxblox" / kScratchFolder).string();
}

bool clearRobloxScratch(const std::string& path) {
    std::error_code ec;
    if (path.empty() || fs::path(path).filename() != kScratchFolder) return false;
    if (!fs::is_directory(path, ec)) return true;

    for (const auto& entry : fs::directory_iterator(path, ec)) {
        if (ec) return false;
        fs::remove_all(entry.path(), ec);
    }
    return fs::is_empty(path, ec) && !ec;
}

} // namespace tuxblox
