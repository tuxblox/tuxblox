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

#include "roblox_autoupdate.h"
#include "versions_manifest.h"
#include <cassert>
#include <vector>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <optional>
#include <string>

namespace fs = std::filesystem;

int main() {
    using namespace tuxblox;

    {
        const fs::path base = fs::temp_directory_path() / "tuxblox_test_autoupdate_account";
        fs::remove_all(base);
        fs::create_directories(base / "runtime/pfx/drive_c/users/cherry");
        assert(robloxVersionsDir(base.string()) ==
               (base / "runtime/pfx/drive_c/users/cherry/AppData/Local/Roblox/Versions").string());
        fs::remove_all(base);
    }

    assert(robloxVersionsDir("/home/a/.tuxblox") ==
           "/home/a/.tuxblox/runtime/pfx/drive_c/users/user/AppData/Local/Roblox/Versions");


    {
        const fs::path base = fs::temp_directory_path() / "tuxblox_test_autoupdate_macplayer";
        fs::remove_all(base);
        const fs::path versions = fs::path(robloxVersionsDir(base.string()));
        fs::create_directories(versions / "version-leftover");
        FILE* f = fopen((versions / "version-leftover" / "RobloxPlayerBeta.exe").string().c_str(), "w");
        assert(f);
        fclose(f);

        ensureRobloxCanSelfUpdate(base.string(), LaunchTarget::Player);
        assert(fs::exists(versions / "version-leftover"));
        fs::remove_all(base);
    }

    printf("roblox_autoupdate: all tests passed\n");
    return 0;
}
