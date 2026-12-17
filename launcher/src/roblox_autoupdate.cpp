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

#include "roblox_autoupdate.h"
#include "i18n.h"
#include "prefix_user.h"

#include "desktop_notify.h"
#include "downloader.h"
#include "mac_client.h"
#include "roblox_deploy.h"
#include "roblox_registry.h"
#include "versions_manifest.h"

#include <atomic>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <sys/wait.h>
#include <unistd.h>

namespace tuxblox {

namespace {

} // namespace

std::string robloxVersionsDir(const std::string& installDir) {
    return robloxDataDir(installDir) + "/Versions";
}

void ensureVersionInstallers(const std::string& installDir, LaunchTarget target) {
    static const char* kMirrors[] = {"setup.rbxcdn.com", "setup-aws.rbxcdn.com"};
    const std::string versionsDir = robloxVersionsDir(installDir);
    const std::string installerName = robloxInstallerName(target);
    const std::string channel = robloxRecordedChannel(installDir, target);

    for (const std::string& hash : scanPrefixVersions(installDir, target)) {
        const std::string path = versionsDir + "/" + hash + "/" + installerName;
        std::error_code error;
        if (std::filesystem::exists(path, error) && !error) continue;

        // a half-written exe would read as present next time.
        const std::string partial = path + ".part";
        std::atomic<bool> noCancel{false};
        for (const char* mirror : kMirrors) {
            const DownloadOutcome outcome =
                downloadFile(setupCdnUrl(mirror, channel, hash, installerName), partial,
                             [](uint64_t, uint64_t) {}, &noCancel);
            if (outcome.result == DownloadResult::Ok) {
                std::filesystem::rename(partial, path, error);
                break;
            }
            std::filesystem::remove(partial, error);
        }
    }
}

void ensureRobloxCanSelfUpdate(const std::string& installDir, LaunchTarget target) {
    if (macclient::servesTarget(target)) return;

    ensureVersionInstallers(installDir, target);
}

} // namespace tuxblox
