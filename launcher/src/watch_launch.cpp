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

#include "watch_launch.h"

#include "flag_startup.h"
#include "crash_report.h"
#include "i18n.h"
#include "install_paths.h"
#include "prefix_session.h"
#include "presence_loop.h"
#include "process_launcher.h"
#include "process_name.h"
#include "roblox_autoupdate.h"
#include "roblox_log_capture.h"
#include "settings.h"
#include "server_region.h"
#include "system_info.h"
#include "ui_adw/message_box.h"
#include "fastflag_file.h"
#include "versions_manifest.h"
#include "desktop_integration.h"
#include "wine_shortcut_export.h"
#include <ctime>
#include <optional>
#include <vector>

namespace tuxblox {

constexpr long kMaxLogCopyBytes = 4 * 1024 * 1024;
constexpr long long kMaxSessionLogBytes = 8LL * 1024 * 1024;


int runWatchAndLaunch(const std::string& installDir, LaunchTarget target, const std::string& uri,
                       const std::string& currentVersion) {
    setProcessName("tuxbloxWatcher");

    initLauncherFlags(installDir);

    Settings settings = loadSettings(installDir);
    i18n::initializeFromSetting(settings.language);

    ensureRobloxCanSelfUpdate(installDir, target);
    exportPrefixShortcuts(installDir, selfExePath());
    claimLaunchAssociations(installDir, target);
    auto extraEnv = launchEnvPairs(settings);

    applyFastFlags(installDir, target, settings);

    ProcessLauncher launcher(installDir);
    std::time_t launchStart = std::time(nullptr);
    auto outcome = launcher.launch(target, uri, extraEnv);
    if (!outcome.ok) {
        std::string message = i18n::trf("A TuxBlox process has exited with a non-zero exit code.\n{0}",
                                        {outcome.errorMessage});
        showErrorMessageBox(i18n::tr("TuxBlox Error"), message);
        return 1;
    }

    const bool player = target == LaunchTarget::Player;
    runPresenceLoop(installDir, target, settings, launchStart,
                    [&] {
                        return launcher.pollIsRunning(target) ||
                               !macClientPids(installDir, target).empty();
                    },
                    makeServerRegionWatcher(serverRegionNotifyEnabled(settings.serverRegionNotify),
                                            presenceNotificationIcon(target)),
                    outcome.logPath);

    auto ev = launcher.takeExitEvent(target);

    const std::vector<std::string> appendedLogs =
        appendRobloxSessionLogs(installDir, launchStart, outcome.logPath, player);
    removeAppendedRobloxLogs(installDir, appendedLogs, player);

    const std::optional<int> loggedExitCode =
        (!ev || ev->exitCode == 2) ? findRealExitCodeInLog(outcome.logPath) : std::nullopt;

    const std::optional<int> endedWith = ev ? std::optional<int>(ev->exitCode) : loggedExitCode;
    if (endedWith.has_value()) {
        appendSessionLine(outcome.logPath,
                          i18n::trf("Exit Code: {0}", {std::to_string(*endedWith)}));
    }
    capSessionLog(outcome.logPath, kMaxSessionLogBytes);
    exportPrefixShortcuts(installDir, selfExePath());

    if (outcome.wasBootstrapInstall && ev && !ev->stopRequested && ev->exitCode == 0) {
        const bool firstInstall = scanPrefixVersions(installDir, target).size() <= 1;
        if (firstInstall) {
            writeClientDesktopShortcut(installDir, selfExePath(), target);
        }
    }

    if (!ev || ev->stopRequested || ev->exitCode == 0) {
        return 0; // clean exit (or nothing to report) -- no UI at all
    }

    int protonExitCode = ev->exitCode;
    std::optional<int> robloxExitCode;
    if (ev->exitCode == 2) {
        robloxExitCode = loggedExitCode;
    }
    int displayCode = robloxExitCode.value_or(protonExitCode);

    if (wasForceTerminated(displayCode)) {
        return 0;
    }

    const char* title = exitCodeTitle(displayCode);
    std::string exitCodeLine = i18n::trf("Exit Code: {0}", {std::to_string(displayCode)});
    if (title) exitCodeLine += std::string(" (") + title + ")";

    std::string popupTitle, message;
    constexpr int kRefusedSignature = static_cast<int>(0xC0000428); // STATUS_INVALID_IMAGE_HASH
    if (ev->exitCode == 3 || robloxExitCode == kRefusedSignature) {
        showErrorMessageBox(i18n::tr("Failed to launch Roblox"),
            i18n::tr("Failed to verify the integrity of Roblox. Some files might be unsigned or have "
                     "been tampered with. Please make sure TuxBlox is up to date, then reinstall "
                     "Roblox and try again."));
        return 1;
    }

    if (ev->exitCode == 1) {
        popupTitle = i18n::tr("TuxBlox Error");
        message = i18n::tr("TuxBlox has encountered an error and has quit!");
    } else if (ev->exitCode == 2) {
        popupTitle = i18n::tr("Roblox Error");
        message = i18n::tr("Roblox has exited with a non-zero exit code.\n") + exitCodeLine;
    } else {
        popupTitle = i18n::tr("Something went wrong");
        message = i18n::tr("An unknown error has occurred which has crashed TuxBlox.\n") + exitCodeLine;
    }

    auto sendReport = [&] {
        CrashReport report;
        report.launcherVersion = currentVersion;
        report.compatVersion = readInstalledCompatVersion(installDir).value_or("");
        report.target = target;
        report.tuxbloxExitCode = protonExitCode;
        report.robloxExitCode = robloxExitCode;
        report.logPath = outcome.logPath;
        report.sessionSeconds = static_cast<long>(std::time(nullptr) - launchStart);
        report.systemInfo = collectSystemInfo();
        report.settings = settings;
        return uploadCrashReport(report);
    };

    auto withReference = [&](const std::string& reference) {
        if (reference.empty()) return message;
        return message + "\n" + i18n::trf("Reference ID: {0}", {reference});
    };

    const std::string logTail = readLogTail(outcome.logPath, kMaxLogCopyBytes);
    const bool canReport = launcherFlags().crashTelemetry && telemetryReachable();

    if (!canReport) {
        showErrorMessageBoxWithCopy(popupTitle, message, logTail);
    } else if (settings.sendCrashReports) {
        showErrorMessageBoxWithCopy(popupTitle, withReference(sendReport().referenceId), logTail);
    } else if (showErrorMessageBoxWithAction(popupTitle, message, i18n::tr("Report"))) {
        const ReportMessage told = reportResultMessage(sendReport());
        showErrorMessageBox(told.title, told.body);
    }

    return 1;
}

} // namespace tuxblox
