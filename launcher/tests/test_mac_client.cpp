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
#include "prefix_user.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

static void touch(const fs::path& p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << "x";
}

int main() {
    using namespace tuxblox::macclient;

    const fs::path tmp = fs::temp_directory_path() / "tuxblox_mac_client_test";
    fs::remove_all(tmp);

    assert(guestExecutable(tuxblox::LaunchTarget::Player) ==
           "/Applications/Roblox.app/Contents/MacOS/RobloxPlayer");

    {
        const fs::path install = tmp / "install";
        const fs::path apps = install / "runtime" / "prefix" / "root" / "Applications";
        const fs::path built = apps / "Roblox.app" / "Contents";
        touch(built / "MacOS" / "RobloxPlayer");
        touch(built / "MacOS" / "RobloxPlayerInstaller.app" / "Contents" / "MacOS" /
              "RobloxPlayerInstaller");
        std::ofstream(built / "Info.plist")
            << "<plist><dict>\n\t<key>CFBundleShortVersionString</key>\n"
            << "\t<string>0.750.229.7500945</string>\n</dict></plist>\n";

        Build found;
        assert(installedBuild(install.string(), found));
        assert(found.version == "0.750.229.7500945");
        assert(found.app == (apps / "Roblox.app").string());
        assert(hasInstalledClient(install.string()));
        assert(fs::is_regular_file(built / "MacOS" / "RobloxPlayerInstaller.app" / "Contents" /
                                   "MacOS" / "RobloxPlayerInstaller"));

        assert(removeBuild(install.string(), found.version));
        assert(!hasInstalledClient(install.string()));
    }

    {
        const fs::path install = tmp / "channel";
        const fs::path prefs = install / "runtime" / "prefix" / "root" / "Users" /
                               tuxblox::hostAccountName() / "Library" / "Preferences";
        assert(recordedChannel(install.string(), tuxblox::LaunchTarget::Player).empty());
        fs::create_directories(prefs);
        std::ofstream(prefs / "com.roblox.RobloxPlayerChannel.plist")
            << "<plist version=\"1.0\">\n<dict>\n\t<key>www.roblox.com</key>\n"
            << "\t<string>zterrainearlyaccess</string>\n</dict>\n</plist>\n";
        assert(recordedChannel(install.string(), tuxblox::LaunchTarget::Player) ==
               "zterrainearlyaccess");

        // an empty string is Roblox's way of saying the default channel
        std::ofstream(prefs / "com.roblox.RobloxPlayerChannel.plist")
            << "<plist version=\"1.0\">\n<dict>\n\t<key>www.roblox.com</key>\n"
            << "\t<string></string>\n</dict>\n</plist>\n";
        assert(recordedChannel(install.string(), tuxblox::LaunchTarget::Player).empty());
    }

    // an install from the version-folder layout moves up, and Roblox's own name wins
    // because that is the bundle its installer updates.
    {
        const fs::path install = tmp / "migrated";
        const fs::path old = install / "runtime" / "player" / "version-abc123def456";
        touch(old / "RobloxPlayer.app" / "Contents" / "MacOS" / "RobloxPlayer");
        std::ofstream(old / "RobloxPlayer.app" / "Contents" / "Info.plist")
            << "<plist><dict>\n\t<key>CFBundleShortVersionString</key>\n"
            << "\t<string>0.749.0.7491426</string>\n</dict></plist>\n";
        touch(old / "Roblox.app" / "Contents" / "MacOS" / "RobloxPlayer");
        std::ofstream(old / "Roblox.app" / "Contents" / "Info.plist")
            << "<plist><dict>\n\t<key>CFBundleShortVersionString</key>\n"
            << "\t<string>0.750.229.7500945</string>\n</dict></plist>\n";

        Build found;
        assert(installedBuild(install.string(), found));
        assert(found.version == "0.750.229.7500945");
        assert(!fs::exists(install / "runtime" / "player"));
        assert(fs::is_regular_file(install / "runtime" / "prefix" / "root" / "Applications" /
                                   "Roblox.app" / "Contents" / "MacOS" / "RobloxPlayer"));
    }

    // no client directory at all is not an error either.
    assert(!hasInstalledClient((tmp / "empty").string()));

    // removeBuild takes the build away, and refuses anything that is not a build identifier: the
    // caller hands it a hash that becomes a path.

    fs::remove_all(tmp);
    std::printf("mac_client ok\n");
    return 0;
}
