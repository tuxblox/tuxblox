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

#include "session_history.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace tuxblox;

namespace {

struct TempDir {
    fs::path dir;
    explicit TempDir(const std::string& name)
        : dir(fs::temp_directory_path() / ("tuxblox-history-" + name)) {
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

void an_entry_survives_a_reread() {
    TempDir dir("reread");
    appendSessionHistory(dir.path(), {LaunchTarget::Player, 100, 4300, "Crashed"});
    const auto back = readSessionHistory(dir.path());
    assert(back.size() == 1);
    assert(back[0].endedReason == "Crashed");
    assert(back[0].endedAt == 4300);
    assert(back[0].target == LaunchTarget::Player);
}

void the_newest_entry_is_first() {
    TempDir dir("order");
    appendSessionHistory(dir.path(), {LaunchTarget::Player, 100, 200, ""});
    appendSessionHistory(dir.path(), {LaunchTarget::Studio, 300, 400, ""});
    const auto back = readSessionHistory(dir.path());
    assert(back.size() == 2);
    assert(back[0].startedAt == 300);
    assert(back[0].target == LaunchTarget::Studio);
}

void a_truncated_file_does_not_lose_the_next_entry() {
    TempDir dir("truncated");
    writeFile(fs::path(dir.path()) / "sessions.json", "[ {\"started\"");
    appendSessionHistory(dir.path(), {LaunchTarget::Player, 100, 200, ""});
    assert(readSessionHistory(dir.path()).size() == 1);
}

void a_file_that_is_not_a_list_reads_as_empty() {
    TempDir dir("notalist");
    writeFile(fs::path(dir.path()) / "sessions.json", "{\"entries\": 3}");
    assert(readSessionHistory(dir.path()).empty());
}

void it_keeps_only_the_most_recent_entries() {
    TempDir dir("limit");
    for (std::size_t i = 0; i < kSessionHistoryLimit + 10; i++) {
        appendSessionHistory(dir.path(), {LaunchTarget::Player, static_cast<std::time_t>(i),
                                          static_cast<std::time_t>(i + 1), ""});
    }
    const auto back = readSessionHistory(dir.path());
    assert(back.size() == kSessionHistoryLimit);
    assert(back[0].startedAt == static_cast<std::time_t>(kSessionHistoryLimit + 9));
}

void a_missing_file_reads_as_empty() {
    TempDir dir("missing");
    assert(readSessionHistory(dir.path()).empty());
}

} // namespace

int main() {
    an_entry_survives_a_reread();
    the_newest_entry_is_first();
    a_truncated_file_does_not_lose_the_next_entry();
    a_file_that_is_not_a_list_reads_as_empty();
    it_keeps_only_the_most_recent_entries();
    a_missing_file_reads_as_empty();
    std::printf("session_history: all tests passed\n");
    return 0;
}
