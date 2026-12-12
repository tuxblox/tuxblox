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


#include "mac_client.h"
#include "versions_manifest.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

static void touch(const fs::path &p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << "x";
}

int main() {
    using namespace tuxblox;

    const fs::path install = fs::temp_directory_path() / "tuxblox_versions_change_source";
    fs::remove_all(install);

    const fs::path built = install / "runtime" / "player" / "version-abc123def456" /
                           "RobloxPlayer.app" / "Contents";
    touch(built / "MacOS" / "RobloxPlayer");
    std::ofstream(built / "Info.plist")
        << "<plist><dict>\n\t<key>CFBundleShortVersionString</key>\n"
        << "\t<string>0.749.0.7491426</string>\n</dict></plist>\n";

    const VersionsManifest manifest = loadInstalledVersions(install.string());
    assert(!manifest.player.activeHash.empty());

    if (macclient::servesTarget(LaunchTarget::Player)) {
        assert(scanPrefixVersions(install.string(), LaunchTarget::Player).empty());

        macclient::Build build;
        assert(macclient::installedBuild(install.string(), build, LaunchTarget::Player));
        assert(build.upload == manifest.player.activeHash);
    }

    fs::remove_all(install);
    std::printf("versions_change_source ok\n");
    return 0;
}
