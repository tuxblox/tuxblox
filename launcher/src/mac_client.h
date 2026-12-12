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
#include <atomic>
#include <cstdint>
#include "lnk_resolver.h"
#include <functional>
#include <string>
#include <vector>

namespace tuxblox::macclient {

struct Build {
    std::string upload;   // Roblox's "version-<hash>" identifier
    std::string version;  // "0.748.0.7481526"
    std::string dir;      // directory holding RobloxPlayer.app
    std::string app;      // .../RobloxPlayer.app
    std::string exe;      // .../RobloxPlayer.app/Contents/MacOS/RobloxPlayer
};

struct EnsureResult {
    bool ok = false;
    std::string error;   // reason when ok is false
    Build build;
};

bool servesTarget(LaunchTarget target);

std::string clientRoot(const std::string& installDir, LaunchTarget target);

bool installedBuild(const std::string& installDir, Build& out,
                    LaunchTarget target = LaunchTarget::Player);

bool hasInstalledClient(const std::string& installDir,
                        LaunchTarget target = LaunchTarget::Player);

bool integrityIntact(const std::string& installDir,
                     LaunchTarget target = LaunchTarget::Player);

EnsureResult ensureCurrent(const std::string& installDir, const std::string& channel,
                           const std::function<void(uint64_t, uint64_t)>& onProgress = {},
                           LaunchTarget target = LaunchTarget::Player, bool force = false,
                           const std::atomic<bool>* cancel = nullptr);

bool removeBuild(const std::string& installDir, const std::string& upload,
                 LaunchTarget target = LaunchTarget::Player);

std::string writeAppSettings(const Build& build, const std::string& settingsJson);

std::string resolveRosemary(const std::string& installDir);

std::vector<std::string> clientLaunchArgs(const std::string& executable,
                                          const std::string& deepLink);

std::string guestPathFor(const std::string& hostPath);

std::string recordedChannel(const std::string& installDir, LaunchTarget target);

std::string guestExecutable(LaunchTarget target);

std::string guestBundle(LaunchTarget target);

bool validUpload(const std::string& upload);
std::string setupUrl(const std::string& host, const std::string& channel,
                     const std::string& upload,
                     LaunchTarget target = LaunchTarget::Player);

} // namespace tuxblox::macclient
