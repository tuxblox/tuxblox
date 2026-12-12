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

#include "lnk_resolver.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <utime.h>
#include <vector>

namespace fs = std::filesystem;

static std::vector<unsigned char> asciiBytes(const std::string& s) {
    return std::vector<unsigned char>(s.begin(), s.end());
}

static void writeUserReg(const fs::path& prefixRoot, const std::string& environment,
                         const std::string& clientExe) {
    fs::create_directories(prefixRoot);
    std::ofstream out(prefixRoot / "user.reg");
    out << "[Software\\\\ROBLOX Corporation\\\\Environments\\\\" << environment << "] 1\n";
    out << "\"clientExe\"=\"" << clientExe << "\"\n";
}

static std::vector<unsigned char> utf16LeBytes(const std::string& s) {
    std::vector<unsigned char> out;
    for (char c : s) {
        out.push_back(static_cast<unsigned char>(c));
        out.push_back(0x00);
    }
    return out;
}

int main() {
    using namespace tuxblox;

    assert(std::string(targetExeName(LaunchTarget::Player)) == "RobloxPlayerBeta.exe");
    assert(std::string(targetExeName(LaunchTarget::Studio)) == "RobloxStudioBeta.exe");
    assert(targetLnkRelPath(LaunchTarget::Player, "/nowhere/drive_c") ==
           "users/user/Desktop/Roblox Player.lnk");
    assert(targetLnkRelPath(LaunchTarget::Studio, "/nowhere/drive_c") ==
           "users/user/Desktop/Roblox Studio.lnk");

    {
        const fs::path driveC = fs::temp_directory_path() / "tuxblox_test_lnk_account/drive_c";
        fs::remove_all(driveC.parent_path());
        fs::create_directories(driveC / "users/cherry");
        assert(targetLnkRelPath(LaunchTarget::Studio, driveC.string()) ==
               "users/cherry/Desktop/Roblox Studio.lnk");
        fs::remove_all(driveC.parent_path());
    }

    // ASCII-encoded path inside otherwise-binary .lnk bytes.
    {
        std::vector<unsigned char> bytes = {0x01, 0x02, 0x00, 0x03};
        auto ascii = asciiBytes("C:\\Program Files (x86)\\Roblox\\Versions\\version-abc\\RobloxPlayerBeta.exe");
        bytes.insert(bytes.end(), ascii.begin(), ascii.end());
        bytes.push_back(0x00);

        std::string result = extractExeRelPathFromLnkBytes(bytes, "RobloxPlayerBeta.exe");
        assert(result == "/Program Files (x86)/Roblox/Versions/version-abc/RobloxPlayerBeta.exe");
    }

    // UTF-16LE-encoded path (the .lnk format's native encoding).
    {
        std::vector<unsigned char> bytes = {0x01, 0x02, 0x00, 0x03};
        auto wide = utf16LeBytes("D:\\Roblox\\Versions\\version-xyz\\RobloxStudioBeta.exe");
        bytes.insert(bytes.end(), wide.begin(), wide.end());

        std::string result = extractExeRelPathFromLnkBytes(bytes, "RobloxStudioBeta.exe");
        assert(result == "/Roblox/Versions/version-xyz/RobloxStudioBeta.exe");
    }

    // no match in either encoding.
    {
        std::vector<unsigned char> bytes = {0x01, 0x02, 0x03, 0x04};
        std::string result = extractExeRelPathFromLnkBytes(bytes, "RobloxPlayerBeta.exe");
        assert(result.empty());
    }

    // resolveExePath: the build Roblox recorded is the one that runs.
    {
        const fs::path root = fs::temp_directory_path() / "tuxblox_test_resolve_recorded";
        fs::remove_all(root);
        const fs::path driveC = root / "drive_c";
        const fs::path exeDir = driveC / "users" / "user" / "AppData" / "Local" / "Roblox" /
                                "Versions" / "version-abc";
        fs::create_directories(exeDir);
        { std::ofstream out(exeDir / "RobloxStudioBeta.exe"); out << "x"; }

        writeUserReg(root, "roblox-studio",
                     "C:\\\\Users\\\\user\\\\AppData\\\\Local\\\\Roblox\\\\Versions\\\\"
                     "version-abc\\\\RobloxStudioBeta.exe");

        assert(resolveExePath(LaunchTarget::Studio, driveC.string()) ==
               (exeDir / "RobloxStudioBeta.exe").string());

        fs::remove_all(root);
    }

    {
        const fs::path root = fs::temp_directory_path() / "tuxblox_test_resolve_stale";
        fs::remove_all(root);
        const fs::path driveC = root / "drive_c";
        const fs::path other = driveC / "users" / "user" / "AppData" / "Local" / "Roblox" /
                               "Versions" / "version-still-here";
        fs::create_directories(other);
        { std::ofstream out(other / "RobloxStudioBeta.exe"); out << "x"; }

        writeUserReg(root, "roblox-studio",
                     "C:\\\\Users\\\\user\\\\AppData\\\\Local\\\\Roblox\\\\Versions\\\\"
                     "version-deleted\\\\RobloxStudioBeta.exe");

        assert(resolveExePath(LaunchTarget::Studio, driveC.string()).empty());

        fs::remove_all(root);
    }

    {
        const fs::path root = fs::temp_directory_path() / "tuxblox_test_resolve_empty";
        fs::remove_all(root);
        fs::create_directories(root / "drive_c");
        assert(resolveExePath(LaunchTarget::Player, (root / "drive_c").string()).empty());
        fs::remove_all(root);
    }

    printf("lnk_resolver: all tests passed\n");
    return 0;
}
