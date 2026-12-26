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

#include "flag_startup.h"
#include "headless_launch.h"
#include "fastflag_file.h"
#include "i18n.h"
#include "root_guard.h"
#include "install_paths.h"
#include "prefix_session.h"
#include "presence_loop.h"
#include "system_info.h"
#include "process_launcher.h"
#include "process_name.h"
#include "roblox_autoupdate.h"
#include "server_region.h"
#include "desktop_integration.h"
#include "wine_shortcut_export.h"
#include <cstdio>
#include "settings.h"

#include <cstdlib>
#include <ctime>
#include <unistd.h>
#include <vector>

namespace tuxblox {

int runHeadlessQuickLaunch(const std::string& installDir, LaunchTarget target, const std::string& uri) {
    initLauncherFlags(installDir);

    const Settings settings = loadSettings(installDir);
    i18n::initializeFromSetting(settings.language);

    ensureRobloxCanSelfUpdate(installDir, target);
    applyFastFlags(installDir, target, settings);
    exportPrefixShortcuts(installDir, selfExePath());
    claimLaunchAssociations(installDir, target);

    const std::vector<std::string> extraEnv = launchEnvPairs(settings);

    if (target == LaunchTarget::Player || presenceWatchWanted(settings)) {
        setProcessName("tuxbloxWatcher");

        ProcessLauncher launcher(installDir);
        const std::time_t launchStart = std::time(nullptr);
        const LaunchOutcome outcome = launcher.launch(target, uri, extraEnv);
        if (!outcome.ok) {
            fprintf(stderr, "TuxBlox: %s\n", outcome.errorMessage.c_str());
            return 1;
        }
        runPresenceLoop(installDir, target, settings, launchStart,
                        [&] { return launcher.pollIsRunning(target); },
                        makeServerRegionWatcher(serverRegionNotifyEnabled(settings.serverRegionNotify),
                                                presenceNotificationIcon(target)),
                        outcome.logPath);
        return 0;
    }

    std::string exePath = resolveActiveVersionExePath(target, installDir);
    if (exePath.empty()) exePath = resolveOrBootstrapExePath(target, installDir);
    if (exePath.empty()) {
        fprintf(stderr, "TuxBlox: could not resolve or download the Roblox executable\n");
        return 1;
    }

    std::vector<std::string> launchEnv = launchEnvVars(installDir, target, settings.vsync ? displayRefreshHz() : 0, settings.parallelShaderCompile);
    for (const std::string& kv : flagEnvVars(installDir)) launchEnv.push_back(kv);
    for (const std::string& kv : extraEnv) launchEnv.push_back(kv);
    clearInheritedQtEnvironment();
    for (const auto& kv : launchEnv) {
        auto pos = kv.find('=');
        setenv(kv.substr(0, pos).c_str(), kv.substr(pos + 1).c_str(), 1);
    }

    std::string compat = compatBinaryPath(installDir);
    std::vector<std::string> argvStrings = {compat, "run"};
    if (allowRoot()) argvStrings.push_back("--allow-root");
    argvStrings.push_back(exePath);
    if (!uri.empty()) argvStrings.push_back(uri);

    std::vector<char*> argv;
    argv.reserve(argvStrings.size() + 1);
    for (auto& s : argvStrings) argv.push_back(const_cast<char*>(s.c_str()));
    argv.push_back(nullptr);

    execv(compat.c_str(), argv.data());

    fprintf(stderr, "TuxBlox: failed to exec %s\n", compat.c_str());
    return 1;
}

} // namespace tuxblox
