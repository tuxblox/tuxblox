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

#include "changelog.h"
#include "settings.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

int main() {
    using namespace tuxblox;

    const bool haveNotes = !embeddedChangelog().empty();

    assert(changelogUnseen("", "4.0.16.0") == haveNotes);
    assert(changelogUnseen("4.0.15.0", "4.0.16.0") == haveNotes);

    // the same release is never shown twice.
    assert(!changelogUnseen("4.0.16.0", "4.0.16.0"));

    if (haveNotes) {
        assert(embeddedChangelog().back() != '\n');
    }

    const std::string dir = (fs::temp_directory_path() / "tuxblox_test_changelog_dir").string();
    fs::remove_all(dir);

    assert(loadSettings(dir).lastVersion.empty());

    Settings settings = loadSettings(dir);
    settings.sendCrashReports = true;
    settings.lastVersion = "4.0.16.0";
    saveSettings(dir, settings);
    assert(loadSettings(dir).lastVersion == "4.0.16.0");

    {
        std::ofstream out(dir + "/settings.json");
        out << R"({"send_crash_reports": true, "channel": "canary", "last_version": 7})";
    }
    const Settings odd = loadSettings(dir);
    assert(odd.lastVersion.empty());
    assert(odd.channel == "canary");

    fs::remove_all(dir);
    printf("changelog: ok\n");
    return 0;
}
