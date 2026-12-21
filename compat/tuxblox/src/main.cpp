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


#include <array>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include "release_stamp.h"
#include "support/flag_startup.h"
#include "prefix/prefix.h"
#include "support/account_name.h"
#include "support/host_folders.h"
#include "launch/client_process.h"
#include "launch/proton.h"
#include "launch/session.h"
#include "launch/webview_env.h"
#include "support/log_limit.h"
#include "support/util.h"

#include "embedded_data.h"

#ifndef TUXBLOX_VERSION
#define TUXBLOX_VERSION "unknown"
#endif

namespace {

// version variables
const std::string TuxBloxVersion = TUXBLOX_VERSION;

const std::array<std::string, 6> RobloxProcesses = {
    // clients
    "RobloxPlayerBeta.exe",
    "RobloxStudioBeta.exe",

    "RobloxPlayerInstaller.exe",
    "RobloxStudioInstaller.exe",

    // Roblox Crash handler and the Studio MCP Server
    "RobloxCrashHandler.exe",
    "StudioMCP.exe",
};

enum class RunMode {
    None,
    Run
};

enum class Backend {
    FromTarget,
    Windows,
    Mac
};

struct CommandLine {
    RunMode mode = RunMode::None;
    Backend backend = Backend::FromTarget;
    bool allowRoot = false;
    bool handled = false;
    std::vector<std::string> target;
};

bool windowsTarget(const std::string& target) {
    std::string extension = std::filesystem::path(target).extension().string();
    for (char& character : extension) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return extension == ".exe" || extension == ".msi";
}

bool runsOnWindows(const CommandLine& command) {
    switch (command.backend) {
    case Backend::Windows:
        return true;
    case Backend::Mac:
        return false;
    case Backend::FromTarget:
        break;
    }
    return windowsTarget(command.target.front());
}

void createRosemaryPrefix(const std::filesystem::path& rosemary,
                          const std::filesystem::path& prefix,
                          const std::filesystem::path& bundle) {
    const pid_t child = ::fork();
    if (child < 0) {
        return;
    }
    if (child == 0) {
        ::execl(rosemary.c_str(), rosemary.c_str(), "prefix", "create", prefix.c_str(),
                "--bundle", bundle.c_str(), static_cast<char *>(nullptr));
        ::_exit(127);
    }

    int status = 0;
    while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        tuxblox::log("The shipped Darwin base could not be unpacked, falling back to fetching it.");
    }
}

// Roblox fills the guest's temporary folder and never clears it.
bool linkGuestTempDir(const std::filesystem::path& prefix) {
    const char *pHome = std::getenv("HOME");
    const std::string cache =
        tuxblox::robloxCacheDir("player", pHome != nullptr ? pHome : "");
    if (cache.empty()) {
        return false; // no home folder: the prefix keeps its own
    }

    // the guest's /tmp links here, and the runtime reads it.
    const std::filesystem::path guestTemp = prefix / "root/private/tmp";
    tuxblox::makeDirs(guestTemp.parent_path());
    tuxblox::makeDirs(cache);
    return tuxblox::linkHostFolder(guestTemp, cache) != tuxblox::HostFolderLink::Kept;
}

// read back, because the runtime names it
std::filesystem::path guestAccountDir(const std::filesystem::path& prefix) {
    std::error_code error;
    std::filesystem::directory_iterator entries(prefix / "root/Users", error);
    if (error) return {};

    std::filesystem::path found;
    for (const std::filesystem::directory_entry& entry : entries) {
        if (entry.path().filename() == "Shared" || !entry.is_directory(error) || error) continue;
        if (!found.empty()) return {}; // two accounts, so nothing here can pick one
        found = entry.path();
    }
    return found;
}

// kept outside the prefix, which wiping the drive deletes
std::string linkPlayerData(const std::filesystem::path& prefix,
                           const std::filesystem::path& installRoot) {
    const std::filesystem::path account = guestAccountDir(prefix);
    if (account.empty()) return "";

    const std::pair<const char *, const char *> folders[] = {
        {"Library/Roblox", "RobloxPlayer"},
        {"Library/Logs/Roblox", "RobloxPlayer/logs"},
    };

    std::string relocated;
    for (const auto& [guestRelative, hostRelative] : folders) {
        const std::filesystem::path guest = account / guestRelative;
        tuxblox::makeDirs(guest.parent_path());
        if (!tuxblox::moveOutOfPrefix(guest, installRoot / hostRelative)) continue;
        relocated += std::string("~/") + guestRelative + "\n";
    }
    return relocated;
}

std::string appBundle(const std::vector<std::string>& target) {
    for (const std::string& argument : target) {
        const size_t app = argument.find(".app");
        if (app == std::string::npos || argument.rfind('/', app) == std::string::npos) continue;
        const size_t end = app + 4;
        if (end == argument.size() || argument[end] == '/') return argument.substr(0, end);
    }
    return std::string();
}

int execRosemary(const std::filesystem::path& layerDir, const std::string& tuxbloxPrefix,
                 const std::vector<std::string>& target) {
    const std::filesystem::path rosemary = layerDir / "rosemary";
    const std::filesystem::path prefix = std::filesystem::path(tuxbloxPrefix) / "prefix";
    ::setenv("ROSEMARY_PREFIX", prefix.c_str(), 1);
    ::setenv("ROSEMARY_PREFIX_SETUP", "download", 1);

    tuxblox::setWebviewRelocationEnv((layerDir / "files/lib/tuxblox-webview").string());

    std::error_code error;
    const std::filesystem::path bundle = layerDir / "minidarwin-x86_64.bundle";
    if (!std::filesystem::is_regular_file(prefix / ".rosemary/state.yaml", error) &&
        std::filesystem::exists(bundle, error)) {
        createRosemaryPrefix(rosemary, prefix, bundle);
    }
    std::string relocated;
    if (linkGuestTempDir(prefix)) relocated += "/private/tmp\n";

    const std::filesystem::path installRoot =
        std::filesystem::weakly_canonical(std::filesystem::path(tuxbloxPrefix), error).parent_path();
    if (installRoot.is_absolute()) relocated += linkPlayerData(prefix, installRoot);

    if (!relocated.empty()) ::setenv("ROSEMARY_PREFIX_RELOCATED", relocated.c_str(), 1);

    const std::string application = appBundle(target);
    std::vector<std::string> arguments{application.empty() ? rosemary.string() : application,
                                       "run"};
    arguments.insert(arguments.end(), target.begin(), target.end());

    std::vector<char *> raw;
    raw.reserve(arguments.size() + 1);
    for (std::string& argument : arguments) {
        raw.push_back(const_cast<char *>(argument.c_str()));
    }
    raw.push_back(nullptr);

    ::execv(tuxblox::clientProcessPath(rosemary, application).c_str(), raw.data());
    tuxblox::log("Could not start the macOS runtime: " + std::string(std::strerror(errno)));
    return 1;
}

std::filesystem::path installDir(const char *pArgv0) {
    std::error_code error;
    const std::filesystem::path self =
        std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error && !self.empty()) {
        return self.parent_path();
    }
    return std::filesystem::absolute(std::filesystem::path(pArgv0).parent_path(), error);
}

CommandLine parseCommandLine(int argc, char *argv[]) {
    CommandLine parsed;

    int index = 1;
    for (; index < argc; index++) {
        const std::string_view argument = argv[index];

        if (argument == "--version") {
            std::cout << tuxblox::versionLine(TuxBloxVersion) << std::endl;
            parsed.handled = true;
            return parsed;
        }

        if (argument == "--allow-root") {
            parsed.allowRoot = true;
        } else if (argument == "--win") {
            parsed.backend = Backend::Windows;
        } else if (argument == "--mac") {
            parsed.backend = Backend::Mac;
        } else if (argument == "run") {
            parsed.mode = RunMode::Run;
        } else {
            break;
        }
    }

    for (; index < argc; index++) {
        parsed.target.push_back(argv[index]);
    }
    return parsed;
}

} // namespace

int runMain(int argc, char *argv[]) {
    const CommandLine command = parseCommandLine(argc, argv);
    if (command.handled) {
        return 0;
    }

    sigset_t stopSignal;
    sigemptyset(&stopSignal);
    sigaddset(&stopSignal, SIGUSR1);
    sigprocmask(SIG_BLOCK, &stopSignal, nullptr);

    if (::geteuid() == 0) {
        if (!command.allowRoot) {
            tuxblox::log("Refusing to run as root. Re-run as a normal user, or pass --allow-root if you have a specific reason.");
            return 1;
        }
        tuxblox::log("WARNING: The current user is root, it is highly recommended to launch TuxBlox as a normal user unless there is a specific reason why");
    }

    if (command.mode == RunMode::None) {
        tuxblox::log("An option must be specified.");
        return 1;
    }

    if (command.mode == RunMode::Run && command.target.empty()) {
        tuxblox::log("no executable passed to run");
        return 1;
    }

    const char *pPrefixDir = std::getenv("TUXBLOX_PREFIX");
    if (pPrefixDir == nullptr || *pPrefixDir == '\0') {
        tuxblox::log("TUXBLOX_PREFIX is not set?");
        return 1;
    }

    const std::string invocation = tuxblox::joinCommandLine({argv, argv + argc});

    const std::string& release = tuxblox::releaseVersion();
    tuxblox::log("Runtime version " + TuxBloxVersion +
                 (release.empty() ? "" : " (release " + release + ")"));
    tuxblox::log("Session ID is " + tuxblox::currentSessionId());

    tuxblox::initLayerFlags(installDir(argv[0]).parent_path().string());

    if (command.mode == RunMode::Run && !runsOnWindows(command)) {
        sigprocmask(SIG_UNBLOCK, &stopSignal, nullptr);
        return execRosemary(installDir(argv[0]), pPrefixDir, command.target);
    }


    tuxblox::Proton proton(installDir(argv[0]));
    proton.cleanupLegacyDist();

    const std::filesystem::path prefixDir = std::filesystem::path(pPrefixDir) / "pfx";

    tuxblox::Session session(proton, prefixDir);
    session.buildVersion = TuxBloxVersion;
    session.invocation = invocation;
    session.layerBinary = installDir(argv[0]) / "main";
    session.tuxbloxPrefix = pPrefixDir;
    session.initWine();

    tuxblox::Prefix prefix(proton, std::filesystem::path(pPrefixDir), TuxBloxVersion);

    if (proton.missingDefaultPrefix()) {
        proton.makeDefaultPrefix(session.env,
                                 [&session](const std::vector<std::string>& command,
                                            const tuxblox::Environment& env) {
                                     return session.runProc(command, env);
                                 });
    }

    session.initSession();

    std::vector<std::string> target = command.target;

    if (command.mode == RunMode::Run && !target.empty()) {
        tuxblox::replaceRunningSession(prefixDir, tuxblox::imageNameOf(target.front()),
                                       installDir(argv[0]) / "main", pPrefixDir);
    }

    const bool ownsPrefix =
        !tuxblox::otherSessionsInDrive(session.layerBinary, session.tuxbloxPrefix);

    if (ownsPrefix) {
        if (tuxblox::driveNeedsRepair(pPrefixDir, !ownsPrefix)) {
            tuxblox::log("The virtual drive was not closed properly last time, so it is being repaired first.");
            prefix.rebuildTrackedFiles();
        }

        prefix.setup(session);

        const std::string account = tuxblox::prefixAccountName(prefixDir, tuxblox::accountName());
        for (std::string& entry : target) {
            entry = tuxblox::retargetAfterAccountRename(entry, prefixDir, account);
        }
    }

    session.applyDllOverrides();

    tuxblox::markDriveInUse(pPrefixDir);

    const int rc = session.run(target);

    if (session.waitForPrefixDrain(tuxblox::PrefixDrainTimeoutSeconds)) {
        return 0;
    }

    return rc == 0 ? 0 : 2;
}

int main(int argc, char *argv[]) {
    tuxblox::watchLogFile(STDERR_FILENO);

    try {
        return runMain(argc, argv);
    } catch (const std::exception& failure) {
        tuxblox::log(std::string("TuxBlox could not start: ") + failure.what());
        return 1;
    }
}
