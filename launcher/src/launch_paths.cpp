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

#include "launch_paths.h"
#include "prefix_user.h"
#include "install_paths.h"
#include "versions_manifest.h"

#include <cstdlib>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;

namespace tuxblox {

std::string compatBinaryPath(const std::string& installDir) {
    return compatDirUnder(installDir) + "/main";
}

unsigned shaderCompileThreads() {
    const unsigned cores = std::thread::hardware_concurrency();
    return cores > 0 ? cores : 1;
}

std::string shaderCachePath(LaunchTarget target) {
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') return std::string();
    const char* client = target == LaunchTarget::Studio ? "studio" : "player";
    return (fs::path(home) / ".cache" / "tuxblox" / "shadercache" / client).string();
}

std::string windowControlIconsPath() {
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    fs::path base;
    if (xdg != nullptr && xdg[0] == '/') {
        base = xdg;
    } else {
        const char* home = std::getenv("HOME");
        if (home == nullptr || home[0] != '/') return std::string();
        base = fs::path(home) / ".cache";
    }
    const fs::path icons = base / "tuxblox" / "icons" / "TuxBloxSystem" / "32x32" / "actions";
    std::error_code ec;
    if (!fs::is_directory(icons, ec)) return std::string();
    return icons.string();
}

void clearInheritedQtEnvironment() {
    static const char* const kNames[] = {"QT_QPA_PLATFORM", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"};
    for (const char* pName : kNames) unsetenv(pName);
}

std::vector<std::string> launchEnvVars(const std::string& installDir, LaunchTarget target, int frameRateCapHz,
                                       bool parallelShaders) {
    std::vector<std::string> env = {
        "TUXBLOX_PREFIX=" + installDir + "/runtime",
        "TUXBLOX_LOG_DIR=" + installDir + "/logs",
    };
    if (target == LaunchTarget::Studio) {
        std::string dxvk = "dxgi.enableDummyCompositionSwapchain=True";
        // A ceiling on the frame rate rather than a sync interval: the desktop already paces what it
        // shows, so making the renderer wait as well stacks a second queue of frames in front of every
        // click, and it settles at 60 rather than at the rate the monitor actually runs.
        if (frameRateCapHz > 0) dxvk += ";dxvk.maxFrameRate=" + std::to_string(frameRateCapHz);
        if (!parallelShaders) dxvk += ";dxvk.numCompilerThreads=1";
        env.push_back("DXVK_CONFIG=" + dxvk);
    } else {
        env.push_back("ROSEMARY_SHADER_THREADS=" +
                      std::to_string(parallelShaders ? shaderCompileThreads() : 1));
        const std::string cache = shaderCachePath(target);
        if (!cache.empty()) env.push_back("ROSEMARY_SHADER_CACHE=" + cache);
    }
    return env;
}

std::string resolveActiveVersionExePath(LaunchTarget target, const std::string& installDir) {
    VersionsManifest manifest = loadInstalledVersions(installDir);
    const AppVersions& av = appVersionsFor(manifest, target);
    if (av.activeHash.empty()) return "";

    const std::string versionDir = robloxDataDir(installDir) + "/Versions/" + av.activeHash;
    const std::string exePath = versionDir + "/" + targetExeName(target);

    std::error_code ec;
    if (!fs::exists(exePath, ec) || ec) return "";
    return exePath;
}

} // namespace tuxblox
