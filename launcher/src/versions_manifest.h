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
#include "lnk_resolver.h"

namespace tuxblox {

struct InstalledVersion {
    std::string hash;
    std::string versionString;
    std::string channel;
};

struct AppVersions {
    std::vector<InstalledVersion> installed;
    std::string activeHash;
    bool bootstrapped = false;
};

struct VersionsManifest {
    AppVersions player;
    AppVersions studio;
};

std::string prefixVersionsDir(const std::string& installDir);

std::vector<std::string> scanPrefixVersions(const std::string& installDir, LaunchTarget target);

std::string newestAddedVersion(const std::string& installDir,
                               const std::vector<std::string>& before,
                               const std::vector<std::string>& after);

VersionsManifest loadInstalledVersions(const std::string& installDir);

AppVersions& appVersionsFor(VersionsManifest& manifest, LaunchTarget target);
const AppVersions& appVersionsFor(const VersionsManifest& manifest, LaunchTarget target);

} // namespace tuxblox
