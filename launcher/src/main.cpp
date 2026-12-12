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

#include "app.h"
#include "i18n.h"
#include "user_agent.h"
#include "bootstrap/command.h"
#include "adw_env.h"
#include "ui_adw/launcher_window.h"
#include "ui_adw/message_box.h"
#include "ui_payload.h"
#include "ui_stack.h"
#include <sstream>
#include <fstream>
#include "flag_startup.h"
#include "FlagManager.h"
#include "install_paths.h"
#include "root_guard.h"
#include "headless_launch.h"
#include "watch_launch.h"
#include "prefix_file_bridge.h"
#include "license_file.h"
#include "desktop_integration.h"
#include "single_instance.h"
#include "app_scope.h"
#include "system_requirements.h"
#include "release_stamp.h"
#include "packaged_form.h"
#include "version.h"
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <unistd.h>
#include <vector>

namespace {

bool startsWith(const std::string& s, const char* prefix) {
    return s.rfind(prefix, 0) == 0;
}

int runMessageBoxCommand(int argc, char** argv) {
    std::string buttons = "OK";
    int defaultButton = -1;
    bool canDismiss = true;
    int iconFd = -1;
    int answerFd = -1;
    int at = 0;

    for (; at < argc; ++at) {
        const std::string arg = argv[at];
        if (arg == "--buttons" && at + 1 < argc) buttons = argv[++at];
        else if (arg == "--default" && at + 1 < argc) defaultButton = atoi(argv[++at]);
        else if (arg == "--answer-fd" && at + 1 < argc) answerFd = atoi(argv[++at]);
        else if (arg == "--icon-fd" && at + 1 < argc) iconFd = atoi(argv[++at]);
        else if (arg == "--no-dismiss") canDismiss = false;
        else break;
    }
    if (argc - at != 2) {
        fprintf(stderr, "TuxBlox: --message-box takes a title and a message\n");
        return 2;
    }

    const tuxblox::MessageBoxOutcome outcome =
        tuxblox::showRequestedMessageBox(argv[at], argv[at + 1], buttons, defaultButton, canDismiss, iconFd);
    if (answerFd >= 0 && outcome.how != tuxblox::MessageBoxOutcome::NoDisplay) {
        const char byte = outcome.how == tuxblox::MessageBoxOutcome::Pressed
                              ? static_cast<char>('0' + outcome.button)
                              : 'x';
        const ssize_t wrote = write(answerFd, &byte, 1);
        (void)wrote;
        close(answerFd);
    }

    switch (outcome.how) {
        case tuxblox::MessageBoxOutcome::Pressed: return 0;
        case tuxblox::MessageBoxOutcome::Dismissed: return 1;
        case tuxblox::MessageBoxOutcome::NoDisplay: break;
    }
    return 2;
}

bool bypassSystemRequirements() {
    std::string dir;
    try {
        dir = tuxblox::installDir();
    } catch (...) {
    }
    if (!tuxblox::flagBoolOffline(dir, "tbxFlagBypassSystemRequirements")) return false;
    fprintf(stderr, "TuxBlox: tbxFlagBypassSystemRequirements is set, starting on a system that "
                    "does not meet every requirement\n");
    return true;
}

} // namespace

int main(int argc, char** argv) {
    using namespace tuxblox;

    try {
        i18n::initializeFromSettingsFile(installDir() + "/settings.json");
    } catch (...) {
        i18n::initializeFromSetting("system");
    }

#ifdef TUXBLOX_HAS_UI_PAYLOAD
    setUiStackPayload(embeddedUiStackPayload());
    // A packaged form already ships a matching stack beside its launcher, and its own directory is
    // read-only, so placing would unpack 45MB into the cache for nothing.
    if (!isPackaged()) {
        const std::string placeFailure = placeEmbeddedUiStack();
        if (!placeFailure.empty()) fprintf(stderr, "TuxBlox: %s\n", placeFailure.c_str());
    }
#endif

    if (argc > 1 && std::string(argv[1]) == "--message-box") return runMessageBoxCommand(argc - 2, argv + 2);

    if (const std::optional<int> code = bootstrap::runCommand(argc, argv)) return *code;

    const bool allowRootRequested = takeAllowRootFlag(argc, argv);
    if (!rootRunAllowed(allowRootRequested, geteuid())) {
        return 1;
    }
    setAllowRoot(allowRootRequested);

    ensureAppScope();

    if (argc > 1 && std::string(argv[1]) == "--version") {
        printf("%s\n", reportedVersion(kTuxBloxBuildId).c_str());
        return 0;
    }

    if (argc > 1 && std::string(argv[1]) == "--component-version") {
        printf("%s\n", kTuxBloxVersion);
        return 0;
    }

    if (argc > 1 && std::string(argv[1]) == "--changelogs") {
        const std::string path =
            argc > 2 ? argv[2] : installDir() + "/changelogs.md";
        std::ifstream in(path);
        if (!in) {
            fprintf(stderr, "TuxBlox: no changelog at %s\n", path.c_str());
            return 1;
        }
        std::stringstream body;
        body << in.rdbuf();
        showChangelogsBox(reportedVersion(kTuxBloxBuildId), body.str());
        return 0;
    }

    {
        const std::vector<UnmetRequirement> unmet = unmetRequirements(collectSystemFacts());
        if (!unmet.empty() && !bypassSystemRequirements()) {
            showErrorMessageBox(i18n::tr("TuxBlox is not supported on your system"), unsupportedSystemMessage(unmet));
            return 1;
        }
    }

    if (argc > 1) {
        std::string arg1 = argv[1];

        LaunchTarget target = LaunchTarget::Player;
        std::string uri;
        bool headless = false;

        if (startsWith(arg1, "roblox-player:") || startsWith(arg1, "roblox:")) {
            headless = true; target = LaunchTarget::Player; uri = arg1;
        } else if (startsWith(arg1, "roblox-studio-auth:") || startsWith(arg1, "roblox-studio:")) {
            headless = true; target = LaunchTarget::Studio; uri = arg1;
        } else if (arg1 == "--launch-player") {
            headless = true; target = LaunchTarget::Player;
        } else if (arg1 == "--launch-studio") {
            headless = true; target = LaunchTarget::Studio;
        }

        if (headless) {
            std::string dir;
            try {
                dir = installDir();
            } catch (const std::exception& e) {
                fprintf(stderr, "TuxBlox: %s\n", e.what());
                return 1;
            }
            return runHeadlessQuickLaunch(dir, target, uri);
        }

        if (arg1 == "--watch-launch" && argc > 2) {
            std::string arg2 = argv[2];
            LaunchTarget watchTarget;
            if (arg2 == "player") watchTarget = LaunchTarget::Player;
            else if (arg2 == "studio") watchTarget = LaunchTarget::Studio;
            else { fprintf(stderr, "TuxBlox: --watch-launch needs 'player' or 'studio'\n"); return 1; }

            std::string dir;
            try {
                dir = installDir();
            } catch (const std::exception& e) {
                fprintf(stderr, "TuxBlox: %s\n", e.what());
                return 1;
            }
            return runWatchAndLaunch(dir, watchTarget, "", reportedVersion(kTuxBloxVersion));
        }

        if (arg1 == "--run-exe" && argc > 2) {
            const std::string exeArg = argv[2];
            const size_t slash = exeArg.find_last_of("\\/");
            std::string leaf = slash == std::string::npos ? exeArg : exeArg.substr(slash + 1);
            for (char& c : leaf) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

            LaunchTarget runTarget;
            if (leaf == "robloxstudiobeta.exe") runTarget = LaunchTarget::Studio;
            else if (leaf == "robloxplayerbeta.exe") runTarget = LaunchTarget::Player;
            else {
                fprintf(stderr, "TuxBlox: --run-exe only accepts RobloxStudioBeta.exe "
                                "or RobloxPlayerBeta.exe, got '%s'\n", leaf.c_str());
                return 1;
            }

            std::string dir;
            try {
                dir = installDir();
            } catch (const std::exception& e) {
                fprintf(stderr, "TuxBlox: %s\n", e.what());
                return 1;
            }
            return runWatchAndLaunch(dir, runTarget, "", reportedVersion(kTuxBloxVersion));
        }

        if (arg1 == "--open-file" && argc > 2) {
            std::string dir;
            try {
                dir = installDir();
            } catch (const std::exception& e) {
                fprintf(stderr, "TuxBlox: %s\n", e.what());
                return 1;
            }

            const std::string winPath = bridgeHostPathIntoPrefix(dir, argv[2]);
            if (winPath.empty()) {
                showErrorMessageBox(i18n::tr("TuxBlox Error"),
                                    i18n::trf("Could not open this file in Roblox Studio:\n{0}", {argv[2]}));
                return 1;
            }
            return runWatchAndLaunch(dir, LaunchTarget::Studio, winPath, reportedVersion(kTuxBloxVersion));
        }
    }

    // GUI mode.
    std::string dir;
    try {
        dir = installDir();
    } catch (const std::exception& e) {
        fprintf(stderr, "%s\nDetails: %s\n", i18n::tr("TuxBlox has encountered an error and has to quit!"), e.what());
        return 1;
    }

    {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }

    if (!acquireSingleInstanceLock(dir)) {
        showErrorMessageBox(i18n::tr("TuxBlox Error"),
                            i18n::tr("An instance of the TuxBlox Launcher is already running!"));
        return 1;
    }

    std::string exePath = selfExePath();
    if (exePath.empty()) {
        exePath = dir + "/TuxBloxLauncher";
    }

    ensureLicenseFile(dir);

    setUserAgent(UserAgentProduct::Client, reportedVersion(kTuxBloxVersion), loadSettings(dir).channel,
                 packagedFormName());

    initLauncherFlags(dir);

    App app(dir, exePath);

    if (app.snapshot().settings.autoUpdate) {
        app.startUpdateCheck();
        app.waitForUpdateCheck(std::chrono::seconds(5));
    }

    int windowStatus = 0;
    if (!app.needsInstallerHandoff()) {
        writeDesktopEntries(exePath);

        useBundledEnvironment(interfaceStackRoot());
        windowStatus = runLauncherWindow(app, exePath, dir);
        restoreBundledEnvironment();
    }
    if (windowStatus != 0 && !app.needsInstallerHandoff() && !app.needsUninstallHandoff()) return windowStatus;

    if (app.needsUninstallHandoff()) {
        std::string installerPath = app.installerHandoffPath();
        std::string dir = installDir();
        char* installerArgv[] = {
            const_cast<char*>(installerPath.c_str()),
            const_cast<char*>("--uninstall"),
            const_cast<char*>("--dir"),
            const_cast<char*>(dir.c_str()),
            allowRoot() ? const_cast<char*>("--allow-root") : nullptr,
            nullptr
        };
        execv(installerPath.c_str(), installerArgv);
        fprintf(stderr, "TuxBlox: uninstaller ready but failed to launch it at %s\n", installerPath.c_str());
        return 1;
    }

    if (app.needsInstallerHandoff()) {
        std::string installerPath = app.installerHandoffPath();
        std::string channel = app.snapshot().settings.channel;
        std::string dir = installDir();
        std::string releaseFile = app.releaseHandoffPath();
        std::vector<char*> installerArgv = {
            const_cast<char*>(installerPath.c_str()),
            const_cast<char*>("--channel"),
            const_cast<char*>(channel.c_str()),
            const_cast<char*>("--dir"),
            const_cast<char*>(dir.c_str()),
        };
        if (!releaseFile.empty()) {
            installerArgv.push_back(const_cast<char*>("--release-file"));
            installerArgv.push_back(const_cast<char*>(releaseFile.c_str()));
        }
        if (allowRoot()) installerArgv.push_back(const_cast<char*>("--allow-root"));
        installerArgv.push_back(nullptr);
        execv(installerPath.c_str(), installerArgv.data());
        fprintf(stderr, "TuxBlox: update ready but failed to launch the updater at %s\n", installerPath.c_str());
        return 1;
    }

    return 0;
}
