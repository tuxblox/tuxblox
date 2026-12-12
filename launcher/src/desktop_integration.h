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
#include <functional>
#include <string>
#include <vector>

namespace tuxblox {

void writeDesktopEntries(const std::string& launcherExePath);

void ensureDesktopIntegration(const std::string& launcherExePath, const std::string& installDir);

void claimLaunchAssociations(const std::string& installDir, LaunchTarget target);

bool handlerServesLaunch(const std::string& desktopId, bool studioLaunch);

std::string launcherNamedByEntry(const std::string& execLine);

bool entriesOwnedByAnother(const std::string& entryText, const std::string& launcherExePath,
                           const std::function<bool(const std::string&)>& exists);

bool shouldClaimAssociation(const std::string& currentDefault);

std::string launcherCommandPath(const std::string& launcherExePath);

std::vector<std::string> schemesToClaim(bool playerInstalled, bool studioInstalled);

// the .rbxl/.rbxm types, which only Studio can open.
bool shouldClaimPlaceFiles(bool studioInstalled);

std::string explicitDefaultFor(const std::string& mimeappsText, const std::string& mimeType);

} // namespace tuxblox
