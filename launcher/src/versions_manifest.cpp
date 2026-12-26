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

#include "versions_manifest.h"
#include "pe_version.h"
#include "mac_client.h"
#include "roblox_registry.h"
#include "prefix_user.h"
#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

bool scanPrefixVersionsInto(const std::string& installDir, LaunchTarget target,
                            std::vector<std::string>& out) {
    const std::string versionsDir = prefixVersionsDir(installDir);
    std::error_code ec;
    if (!fs::exists(versionsDir, ec) || ec) return true;

    for (const auto& entry : fs::directory_iterator(versionsDir, ec)) {
        if (ec) return false;
        std::error_code entryEc;
        if (!entry.is_directory(entryEc) || entryEc) continue;
        if (!fs::exists(entry.path() / targetExeName(target), entryEc) || entryEc) continue;
        out.push_back(entry.path().filename().string());
    }
    return !ec;
}

std::string newestVersion(const std::string& installDir, const std::vector<std::string>& hashes) {
    std::string best;
    fs::file_time_type bestTime{};
    for (const auto& hash : hashes) {
        std::error_code ec;
        auto t = fs::last_write_time(fs::path(prefixVersionsDir(installDir)) / hash, ec);
        if (ec) continue;
        if (best.empty() || t > bestTime) {
            best = hash;
            bestTime = t;
        }
    }
    return best.empty() ? hashes.front() : best;
}

#ifndef TUXBLOX_NO_MAC_CLIENT
void scanMacClient(const std::string& installDir, AppVersions& av, LaunchTarget target) {
    macclient::Build build;
    if (!macclient::installedBuild(installDir, build, target)) return;
    av.installed.push_back(
        {build.version, build.version, macclient::recordedChannel(installDir, target)});
    av.activeHash = build.version;
}
#endif

void scanTarget(const std::string& installDir, VersionsManifest& manifest, LaunchTarget target) {
#ifndef TUXBLOX_NO_MAC_CLIENT
    // Studio runs on Wine, so a Studio-only consumer compiles this out
    if (macclient::servesTarget(target)) {
        scanMacClient(installDir, appVersionsFor(manifest, target), target);
        return;
    }
#endif

    std::vector<std::string> hashes;
    const std::string recorded = robloxRecordedVersion(installDir, target);
    if (!scanPrefixVersionsInto(installDir, target, hashes) && hashes.empty() && !recorded.empty()) {
        hashes.push_back(recorded);
    }

    AppVersions& av = appVersionsFor(manifest, target);
    const std::string channel = robloxRecordedChannel(installDir, target);
    for (const std::string& hash : hashes) {
        const std::string exe =
            (fs::path(prefixVersionsDir(installDir)) / hash / targetExeName(target)).string();
        av.installed.push_back({hash, peFileVersion(exe), channel});
    }

    const bool onDisk = std::find(hashes.begin(), hashes.end(), recorded) != hashes.end();
    if (onDisk) {
        av.activeHash = recorded;
    } else if (!hashes.empty()) {
        av.activeHash = newestVersion(installDir, hashes);
    }
}

} // namespace

std::string newestAddedVersion(const std::string& installDir,
                               const std::vector<std::string>& before,
                               const std::vector<std::string>& after) {
    std::vector<std::string> added;
    for (const std::string& hash : after) {
        if (std::find(before.begin(), before.end(), hash) == before.end()) added.push_back(hash);
    }
    if (added.empty()) return "";
    return newestVersion(installDir, added);
}


std::string prefixVersionsDir(const std::string& installDir) {
    // The layer links Roblox's data to this fixed folder, so reading it there needs no guess at
    // which account folder the drive ended up with. Inside the drive is where the layer leaves it
    // when it could not make that link.
    const std::string outside = installDir + "/RobloxStudio";
    std::error_code ec;
    if (fs::is_directory(outside, ec) && !ec) return outside + "/Versions";
    return robloxDataDir(installDir) + "/Versions";
}

std::vector<std::string> scanPrefixVersions(const std::string& installDir, LaunchTarget target) {
    std::vector<std::string> hashes;
    scanPrefixVersionsInto(installDir, target, hashes);
    return hashes;
}

VersionsManifest loadInstalledVersions(const std::string& installDir) {
    VersionsManifest m;
    scanTarget(installDir, m, LaunchTarget::Player);
    scanTarget(installDir, m, LaunchTarget::Studio);
    return m;
}

AppVersions& appVersionsFor(VersionsManifest& manifest, LaunchTarget target) {
    return target == LaunchTarget::Player ? manifest.player : manifest.studio;
}

const AppVersions& appVersionsFor(const VersionsManifest& manifest, LaunchTarget target) {
    return target == LaunchTarget::Player ? manifest.player : manifest.studio;
}

} // namespace tuxblox
