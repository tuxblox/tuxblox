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
#include <set>
#include <string>

namespace fs = std::filesystem;

int main() {
    using tuxblox::LaunchTarget;

    const std::string root = "/tmp/tuxblox_uninstall_roblox_test";
    const std::string apps = tuxblox::macclient::clientRoot(root, LaunchTarget::Player);
    const std::string drive = tuxblox::prefixVersionsDir(root);

    const std::set<std::string> targets{apps, drive};
    assert(targets.size() == 2);

    const fs::path rootPath(root);
    const auto rootDepth = std::distance(rootPath.begin(), rootPath.end());

    for (const std::string &dir : targets) {
        assert(dir != root);
        assert(dir != root + "/");
        assert(dir != root + "/runtime");

        const fs::path dirPath = fs::path(dir).lexically_normal();
        assert(dirPath.string().rfind(root + "/", 0) == 0);
        assert(std::distance(dirPath.begin(), dirPath.end()) > rootDepth);
    }

    assert(drive.rfind(root + "/runtime/", 0) == 0);

    std::printf("uninstall_roblox ok\n");
    return 0;
}
