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

#include "client_cache.h"

#include "prefix_user.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace tuxblox;

namespace {

struct TempDir {
    fs::path dir;
    explicit TempDir(const std::string& name)
        : dir(fs::temp_directory_path() / ("tuxblox-cache-" + name)) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    std::string path() const { return dir.string(); }
};

void writeFile(const fs::path& path, const std::string& body) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << body;
}

void it_adds_up_the_shards() {
    TempDir dir("size");
    const fs::path cache = fs::path(dir.path()) / "rbx-storage";
    writeFile(cache / "00" / "a", std::string(1000, 'x'));
    writeFile(cache / "ff" / "b", std::string(2000, 'x'));
    assert(measureClientCache(cache.string()) == 3000);
}

void a_missing_cache_measures_zero() {
    assert(measureClientCache("/does/not/exist/rbx-storage") == 0);
}

void the_path_follows_the_drive_rather_than_the_install_root() {
    const std::string expected = robloxDataDir("/opt/tuxblox") + "/rbx-storage";
    assert(clientCachePath("/opt/tuxblox") == expected);
}

void both_halves_are_measured() {
    const std::vector<std::string> paths = clientCachePaths("/opt/tuxblox");
    assert(paths.size() == 2);
    assert(paths[0] == clientCachePath("/opt/tuxblox"));
    assert(paths[1] == "/opt/tuxblox/RobloxPlayer/rbx-storage");
}

void clearing_leaves_the_folder_behind() {
    TempDir dir("clear");
    const fs::path cache = fs::path(dir.path()) / "rbx-storage";
    writeFile(cache / "00" / "a", "x");
    assert(clearClientCache(cache.string()));
    assert(fs::exists(cache));
    assert(fs::is_empty(cache));
}

void clearing_a_path_that_is_not_a_cache_is_refused() {
    TempDir dir("refuse");
    writeFile(fs::path(dir.path()) / "keep", "x");
    assert(!clearClientCache(dir.path()));
    assert(fs::exists(fs::path(dir.path()) / "keep"));
}

void clearing_something_that_is_not_there_is_refused() {
    assert(!clearClientCache("/does/not/exist/rbx-storage"));
}

void the_scratch_path_ignores_the_xdg_cache_variable() {
    setenv("HOME", "/home/someone", 1);
    setenv("XDG_CACHE_HOME", "/somewhere/else", 1);
    assert(robloxScratchPath() == "/home/someone/.cache/tuxblox/rbxcache");
    unsetenv("XDG_CACHE_HOME");
}

void clearing_scratch_empties_both_clients() {
    TempDir dir("scratch");
    const fs::path scratch = fs::path(dir.path()) / "rbxcache";
    writeFile(scratch / "player" / "ContentProvider_1" / "a", "x");
    writeFile(scratch / "studio" / "b", "y");
    assert(clearRobloxScratch(scratch.string()));
    assert(fs::exists(scratch));
    assert(fs::is_empty(scratch));
}

void clearing_scratch_that_is_not_there_succeeds() {
    assert(clearRobloxScratch("/does/not/exist/rbxcache"));
}

void clearing_a_path_that_is_not_scratch_is_refused() {
    TempDir dir("notscratch");
    writeFile(fs::path(dir.path()) / "keep", "x");
    assert(!clearRobloxScratch(dir.path()));
    assert(!clearRobloxScratch(std::string()));
    assert(fs::exists(fs::path(dir.path()) / "keep"));
}

} // namespace

int main() {
    it_adds_up_the_shards();
    a_missing_cache_measures_zero();
    the_path_follows_the_drive_rather_than_the_install_root();
    both_halves_are_measured();
    clearing_leaves_the_folder_behind();
    clearing_a_path_that_is_not_a_cache_is_refused();
    clearing_something_that_is_not_there_is_refused();
    the_scratch_path_ignores_the_xdg_cache_variable();
    clearing_scratch_empties_both_clients();
    clearing_scratch_that_is_not_there_succeeds();
    clearing_a_path_that_is_not_scratch_is_refused();
    std::printf("client_cache: all tests passed\n");
    return 0;
}
