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

#include "roblox_registry.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace tuxblox;

namespace {

const char *const kUserReg = R"(WINE REGISTRY Version 2

[Software\\Classes\\roblox] 1794702027
#time=1dd74971d7201b6
@="URL: Roblox Protocol"

[Software\\ROBLOX Corporation\\Environments\\roblox-player] 1794745963
#time=1dd74fd697a5192
@="C:\\Users\\cherry\\AppData\\Local\\Roblox\\Versions\\version-4ea8e85\\RobloxPlayerInstaller.exe"
"baseHost"="www.gametest2.robloxlabs.com"
"clientExe"="C:\\Users\\cherry\\AppData\\Local\\Roblox\\Versions\\version-4ea8e85\\RobloxPlayerBeta.exe"
"version"="version-4ea8e85"

[Software\\ROBLOX Corporation\\Environments\\roblox-studio] 1794819568
#time=1dd75a8c9ac7b3e
"baseHost"="www.roblox.com"
"version"="version-63eb605"

[Software\\ROBLOX Corporation\\Environments\\RobloxPlayer\\Channel] 1794836230
#time=1dd75cf94d33cc8
"www.gametest2.robloxlabs.com"="zcanary"

[Software\\ROBLOX Corporation\\Environments\\RobloxStudio\\Channel] 1794836230
#time=1dd75cf94d33cc9
"www.roblox.com"=""
)";

std::string writeFixture(const fs::path &root) {
    fs::create_directories(root / "runtime" / "pfx");
    std::ofstream file(root / "runtime" / "pfx" / "user.reg");
    file << kUserReg;
    return root.string();
}

fs::path scratch(const char *name) {
    const fs::path root = fs::temp_directory_path() / name;
    fs::remove_all(root);
    fs::create_directories(root);
    return root;
}

void a_value_is_read_out_of_its_own_key() {
    const fs::path root = scratch("tbx-reg-value");
    const std::string reg = (root / "runtime" / "pfx" / "user.reg").string();
    writeFixture(root);
    assert(registryValue(reg, "Software\\ROBLOX Corporation\\Environments\\roblox-player", "version") ==
           "version-4ea8e85");
    assert(registryValue(reg, "Software\\ROBLOX Corporation\\Environments\\roblox-studio", "version") ==
           "version-63eb605");
    fs::remove_all(root);
}

void an_escaped_path_comes_back_unescaped() {
    const fs::path root = scratch("tbx-reg-escape");
    const std::string reg = (root / "runtime" / "pfx" / "user.reg").string();
    writeFixture(root);
    assert(registryValue(reg, "Software\\ROBLOX Corporation\\Environments\\roblox-player", "clientExe") ==
           "C:\\Users\\cherry\\AppData\\Local\\Roblox\\Versions\\version-4ea8e85\\RobloxPlayerBeta.exe");
    fs::remove_all(root);
}

void a_name_in_another_key_is_not_found() {
    const fs::path root = scratch("tbx-reg-scope");
    const std::string reg = (root / "runtime" / "pfx" / "user.reg").string();
    writeFixture(root);
    assert(registryValue(reg, "Software\\ROBLOX Corporation\\Environments\\roblox-studio", "clientExe").empty());
    assert(registryValue(reg, "Software\\Nothing\\Here", "version").empty());
    fs::remove_all(root);
}

void a_missing_file_is_empty_rather_than_a_throw() {
    assert(registryValue("/nonexistent/user.reg", "Software\\Anything", "version").empty());
}

void the_recorded_version_and_channel_come_off_the_prefix() {
    const fs::path root = scratch("tbx-reg-roblox");
    const std::string installDir = writeFixture(root);
    assert(robloxRecordedVersion(installDir, LaunchTarget::Player) == "version-4ea8e85");
    assert(robloxRecordedVersion(installDir, LaunchTarget::Studio) == "version-63eb605");
    assert(robloxRecordedChannel(installDir, LaunchTarget::Player) == "zcanary");
    fs::remove_all(root);
}

void the_default_channel_reads_empty() {
    const fs::path root = scratch("tbx-reg-default");
    const std::string installDir = writeFixture(root);
    assert(robloxRecordedChannel(installDir, LaunchTarget::Studio).empty());
    fs::remove_all(root);
}

void a_prefix_roblox_never_installed_into_records_nothing() {
    const fs::path root = scratch("tbx-reg-empty");
    fs::create_directories(root / "runtime" / "pfx");
    std::ofstream(root / "runtime" / "pfx" / "user.reg") << "WINE REGISTRY Version 2\n";
    assert(robloxRecordedVersion(root.string(), LaunchTarget::Player).empty());
    assert(robloxRecordedChannel(root.string(), LaunchTarget::Player).empty());
    fs::remove_all(root);
}

} // namespace

int main() {
    a_value_is_read_out_of_its_own_key();
    an_escaped_path_comes_back_unescaped();
    a_name_in_another_key_is_not_found();
    a_missing_file_is_empty_rather_than_a_throw();
    the_recorded_version_and_channel_come_off_the_prefix();
    the_default_channel_reads_empty();
    a_prefix_roblox_never_installed_into_records_nothing();
    std::printf("test_roblox_registry: all passed\n");
    return 0;
}
