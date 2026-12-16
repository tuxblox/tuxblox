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

#pragma once
#include "lnk_resolver.h"
#include "settings.h"
#include <optional>
#include <string>
#include <vector>

namespace tuxblox {

std::optional<std::string> ownExePath();

// where Roblox keeps its installed versions inside the virtual drive.
std::string robloxVersionsDir(const std::string& installDir);

bool robloxInstallerDoesFirstInstall(const std::string& installDir, LaunchTarget target);

// a version without Roblox's own installer cannot update itself.
void ensureVersionInstallers(const std::string& installDir, LaunchTarget target);

bool canRunUpdateCheck(const std::optional<std::string>& exe);

// the "NAME=VALUE" pairs the check is run with.
std::vector<std::string> updateEnvironment(const std::string& installDir, LaunchTarget target);

void runRobloxUpdateCheck(const std::string& installDir, LaunchTarget target);

void removeSupersededVersions(const std::string& installDir, LaunchTarget target,
                               const std::string& keepHash);

} // namespace tuxblox
