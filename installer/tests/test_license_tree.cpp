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

#include "license_tree.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

std::string scratch(const char* name) {
    const fs::path dir = fs::temp_directory_path() / (std::string("tuxblox-lic-") + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir.string();
}

void write(const fs::path& path, const char* body) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path);
    file << body;
}

void a_fresh_root_gets_the_notices() {
    const std::string root = scratch("fresh");
    assert(tuxblox::writeLicenseTree(root));
    assert(fs::exists(fs::path(root) / "licenses" / "inter-font" / "LICENSE.txt"));
    fs::remove_all(root);
}

void an_existing_tree_is_replaced_not_merged() {
    const std::string root = scratch("replace");
    write(fs::path(root) / "licenses" / "gone-away" / "LICENSE", "stale");
    assert(tuxblox::writeLicenseTree(root));
    assert(!fs::exists(fs::path(root) / "licenses" / "gone-away"));
    assert(fs::exists(fs::path(root) / "licenses" / "inter-font" / "LICENSE.txt"));
    fs::remove_all(root);
}

void an_unwritable_root_is_reported_not_thrown() {
    assert(!tuxblox::writeLicenseTree("/proc/tuxblox-not-a-root"));
}

} // namespace

int main() {
    a_fresh_root_gets_the_notices();
    an_existing_tree_is_replaced_not_merged();
    an_unwritable_root_is_reported_not_thrown();
    return 0;
}
