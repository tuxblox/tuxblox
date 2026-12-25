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

#include "tuxblox_changelog_md.h"

namespace tuxblox {

std::string embeddedChangelog() {
    std::string text(reinterpret_cast<const char*>(kTuxBloxChangelogMd), kTuxBloxChangelogMdLen);
    const std::string::size_type end = text.find_last_not_of(" \t\r\n");
    if (end == std::string::npos) return std::string();
    text.erase(end + 1);
    return text;
}

bool changelogUnseen(const std::string& lastVersion, const std::string& release) {
    return lastVersion != release && !embeddedChangelog().empty();
}

} // namespace tuxblox
