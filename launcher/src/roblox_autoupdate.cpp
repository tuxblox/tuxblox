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

bool versionInUse(const std::string& versionDir) {
    std::error_code error;
    const std::string prefix = versionDir + "/";
    for (const auto& entry : std::filesystem::directory_iterator("/proc", error)) {
        const std::string pid = entry.path().filename().string();
        if (pid.empty() || !std::isdigit(static_cast<unsigned char>(pid[0]))) continue;
        const std::string exe = std::filesystem::read_symlink(entry.path() / "exe", error).string();
        if (error) { error.clear(); continue; }
        if (exe.rfind(prefix, 0) == 0) return true;
    }
    return false;
}

} // namespace

std::optional<std::string> ownExePath() {
    char buf[4096];
    const ssize_t length = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (length <= 0) return std::nullopt;
    buf[length] = '\0';
    return std::string(buf);
}

std::string robloxVersionsDir(const std::string& installDir) {
    return robloxDataDir(installDir) + "/Versions";
}

bool canRunUpdateCheck(const std::optional<std::string>& exe) {
    return exe.has_value();
}

std::vector<std::string> updateEnvironment(const std::string& installDir, LaunchTarget target) {
    return {
        std::string("TUXBLOX_BOOTSTRAPPER_DOWNLOAD_APP=") +
            (target == LaunchTarget::Player ? "player" : "studio"),
        "TUXBLOX_BOOTSTRAPPER_INSTALL_DIR=" + robloxVersionsDir(installDir),
    };
}

bool robloxInstallerDoesFirstInstall(const std::string& installDir, LaunchTarget target) {
    return scanPrefixVersions(installDir, target).empty();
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

void runRobloxUpdateCheck(const std::string& installDir, LaunchTarget target) {
    if (macclient::servesTarget(target)) return;

    if (robloxInstallerDoesFirstInstall(installDir, target)) return;

    ensureVersionInstallers(installDir, target);

    const std::optional<std::string> exe = ownExePath();
    if (!canRunUpdateCheck(exe)) {
        fprintf(stderr, "TuxBlox: could not find this launcher's own path, skipping the "
                         "Roblox update check\n");
        return;
    }

    const std::vector<std::string> versionsBefore = scanPrefixVersions(installDir, target);

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "TuxBlox: could not start the update check, launching anyway\n");
        return;
    }
    if (pid == 0) {
        for (const auto& pair : updateEnvironment(installDir, target)) {
            const auto split = pair.find('=');
            setenv(pair.substr(0, split).c_str(), pair.substr(split + 1).c_str(), 1);
        }
        const char* argv[] = {exe->c_str(), "--update-roblox", nullptr};
        execv(exe->c_str(), const_cast<char* const*>(argv));
        _exit(127); // only reached if execv failed
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "TuxBlox: the Roblox update check did not finish, launching anyway\n");
        showDesktopNotification(
            i18n::tr("Failed to Update Roblox"),
            i18n::tr("Something went wrong while attempting to update Roblox, so the update "
                     "was skipped. Please check your internet connection and try again."));
        return;
    }

    const std::string installed =
        newestAddedVersion(installDir, versionsBefore, scanPrefixVersions(installDir, target));
    removeSupersededVersions(installDir, target, installed);
}

void removeSupersededVersions(const std::string& installDir, LaunchTarget target,
                               const std::string& keepHash) {
    if (keepHash.empty()) return;

    const std::string versionsDir = robloxVersionsDir(installDir);

    const std::string recorded = robloxRecordedVersion(installDir, target);

    for (const std::string& hash : scanPrefixVersions(installDir, target)) {
        if (hash == keepHash) continue;
        if (!recorded.empty() && hash == recorded) continue;

        const std::string dir = versionsDir + "/" + hash;
        if (versionInUse(dir)) continue;

        std::error_code error;
        std::filesystem::remove_all(dir, error);
        if (error) continue;
        std::filesystem::remove(dir + ".zip", error);
    }

}

} // namespace tuxblox
