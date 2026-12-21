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

#include "launch/client_process.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include <unistd.h>

namespace fs = std::filesystem;

static void writeFile(const fs::path& path, const std::string& contents) {
    std::ofstream out(path, std::ios::binary);
    out << contents;
}

int main() {
    using namespace tuxblox;

    const fs::path tmp = fs::temp_directory_path() / "tuxblox_client_process_test";
    fs::remove_all(tmp);
    const fs::path layer = tmp / "compat";
    fs::create_directories(layer);
    const fs::path runtime = layer / "rosemary";
    writeFile(runtime, "runtime");

    // nothing names the client, the runtime keeps its own name
    assert(clientProcessPath(runtime, "") == runtime);
    assert(clientProcessPath(runtime, "/Applications/") == runtime);

    // a process list shows the client bundle, not the runtime
    const fs::path named = clientProcessPath(runtime, "/Applications/Roblox.app");
    assert(named == layer / "Roblox.app");
    assert(fs::equivalent(named, runtime));

    // a second session finds the link already there
    assert(clientProcessPath(runtime, "/Applications/Roblox.app") == named);
    assert(fs::equivalent(named, runtime));

    // an update leaves a link to the replaced runtime
    fs::remove(runtime);
    writeFile(runtime, "newer runtime");
    assert(!fs::equivalent(named, runtime));
    assert(clientProcessPath(runtime, "/Applications/Roblox.app") == named);
    assert(fs::equivalent(named, runtime));

    // a Studio session must not be listed as the Player
    assert(clientProcessPath(runtime, "/Applications/RobloxStudio.app") ==
           layer / "RobloxStudio.app");

    if (::geteuid() != 0) {
        const fs::path packaged = tmp / "readonly";
        fs::create_directories(packaged);
        const fs::path bundled = packaged / "rosemary";
        writeFile(bundled, "runtime");
        fs::permissions(packaged, fs::perms::owner_read | fs::perms::owner_exec);
        assert(clientProcessPath(bundled, "/Applications/Roblox.app") == bundled);
        fs::permissions(packaged, fs::perms::owner_all);
    }

    fs::remove_all(tmp);
    std::printf("test_client_process: all passed\n");
    return 0;
}
