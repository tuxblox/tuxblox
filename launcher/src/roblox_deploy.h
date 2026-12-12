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
#include <optional>
#include <string>
#include <vector>
#include "lnk_resolver.h"

namespace tuxblox {

const char* robloxBinaryType(LaunchTarget target);

const char* robloxInstallerName(LaunchTarget target);

std::string normalizeChannel(const std::string& channel);

std::string fetchClientVersionJson(const std::string& binaryType, const std::string& channel,
                                    const std::atomic<bool>* cancel = nullptr);

std::string parseClientVersionHash(const std::string& json);

std::string parseClientVersionNumber(const std::string& json);

// fetches the raw DeployHistory.txt body for a channel.
std::string fetchDeployHistory(const std::string& channel, const std::atomic<bool>* cancel = nullptr);

std::string fetchText(const std::string& url, const std::atomic<bool>* cancel = nullptr);

std::optional<std::string> previousVersionFromDeployHistory(const std::string& deployHistoryText,
                                                              const std::string& binaryType,
                                                              const std::string& currentHash);

struct PackageEntry {
    std::string name;        // e.g. "RobloxApp.zip"
    std::string md5;         // hex, from the manifest
    uint64_t packedSize = 0;
    uint64_t unpackedSize = 0;
};

std::vector<PackageEntry> parsePackageManifest(const std::string& manifestText);

std::optional<std::string> packageInstallSubdir(const std::string& packageName, LaunchTarget target);

std::string setupCdnUrl(const std::string& mirrorHost, const std::string& channel,
                        const std::string& hash, const std::string& filename);

std::string deployHistoryUrl(const std::string& mirrorHost, const std::string& channel);

const char* robloxPendingChannel();

const char* robloxDefaultChannel();

std::string httpStatusErrorText(long httpCode, const std::string& url);

bool isNotAuthorized(const std::string& errorText);

bool isNotFound(const std::string& errorText);

enum class PendingBuild { Newer, SameAsLive, OlderThanLive };

PendingBuild comparePendingToLive(const std::string& pendingVersion, const std::string& liveVersion);

std::vector<std::string> pendingChannelsInOrder();

} // namespace tuxblox
