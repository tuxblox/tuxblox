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
#include "app.h"
#include "i18n.h"
#include "user_agent.h"
#include "cli.h"
#include "install_paths.h"
#include "console_ui.h"
#include "ui_cache.h"
#include "ui_extract.h"
#include "ui_payload.h"
#include "uninstall.h"
#include "release_stamp.h"
#include "version.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>

namespace {
bool hasGraphicalSession() {
    const char* display = getenv("DISPLAY");
    const char* wayland = getenv("WAYLAND_DISPLAY");
    if ((display && *display) || (wayland && *wayland)) {
        return true;
    }
    const char* runtimeDir = getenv("XDG_RUNTIME_DIR");
    std::error_code ec;
    return runtimeDir && *runtimeDir && std::filesystem::exists(std::filesystem::path(runtimeDir) / "wayland-0", ec);
}

bool commandExists(const char* name) {
    const char* path = getenv("PATH");
    if (!path) {
        return false;
    }
    std::string rest = path;
    size_t start = 0;
    while (start <= rest.size()) {
        const size_t end = rest.find(':', start);
        const std::string dir = rest.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!dir.empty() && access((dir + "/" + name).c_str(), X_OK) == 0) {
            return true;
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return false;
}

void showGraphicalNotice(const std::string& details) {
    const char* const tools[] = {"zenity", "kdialog", "xmessage"};
    for (const char* tool : tools) {
        if (!commandExists(tool)) {
            continue;
        }
        const int kind = tool == tools[0] ? 0 : tool == tools[1] ? 1 : 2;
        const char* text = details.c_str();
        const char* title = tuxblox::i18n::tr("TuxBlox Installer");
        const pid_t child = fork();
        if (child == 0) {
            if (kind == 0) {
                execlp(tool, tool, "--error", "--title", title, "--text", text, static_cast<char*>(nullptr));
            } else if (kind == 1) {
                execlp(tool, tool, "--title", title, "--error", text, static_cast<char*>(nullptr));
            } else {
                execlp(tool, tool, "-center", text, static_cast<char*>(nullptr));
            }
            _exit(127);
        }
        if (child < 0) {
            continue;
        }
        int status = 0;
        waitpid(child, &status, 0);
        if (WIFEXITED(status) && WEXITSTATUS(status) != 127) {
            return;
        }
    }
}

bool HeadlessRun = false;

void reportError(const std::string& details) {
    fprintf(stderr, "%s: %s\n", tuxblox::i18n::tr("Error"), details.c_str());
    if (!HeadlessRun && hasGraphicalSession()) {
        showGraphicalNotice(details);
    }
}

void printUninstallResult(bool ok, const char* failureText) {
    if (ok) {
        printf("%s\n", tuxblox::i18n::tr("TuxBlox has been completely removed from this system."));
    } else {
        fprintf(stderr, "%s: %s\n", tuxblox::i18n::tr("Error"), failureText);
    }
}

bool runInterfaceDialog(const std::string& uiBinaryPath, const char* flag) {
    const pid_t child = fork();
    if (child == 0) {
        execl(uiBinaryPath.c_str(), uiBinaryPath.c_str(), flag, static_cast<char*>(nullptr));
        _exit(127);
    }
    if (child < 0) {
        return false;
    }
    int status = 0;
    waitpid(child, &status, 0);
    return !(WIFEXITED(status) && WEXITSTATUS(status) == 127);
}

void showUninstallResult(bool ok, const char* failureText, const std::string& uiBinaryPath) {
    const char* flag = ok ? "--uninstall-result-ok" : "--uninstall-result-failed";
    if (uiBinaryPath.empty() || !runInterfaceDialog(uiBinaryPath, flag)) {
        printUninstallResult(ok, failureText);
    }
}

} // namespace

int main(int argc, char** argv) {
    using namespace tuxblox;

    // the bytes the linker put in this binary
    setUiStackPayload(embeddedUiStackPayload());

    initializeLanguage(argc, argv);

    const CliOptions options = parseArgs(argc, argv);
    if (!options.error.empty()) {
        fprintf(stderr, "%s\n\n%s", options.error.c_str(), usageText().c_str());
        return 2;
    }
    if (options.help) {
        printf("%s", usageText().c_str());
        return 0;
    }
    if (options.version) {
        printf("%s\n", reportedVersion(kTuxBloxVersion).c_str());
        return 0;
    }
    if (options.componentVersion) {
        printf("%s\n", kTuxBloxVersion);
        return 0;
    }

    if (geteuid() == 0) {
        if (!options.allowRoot) {
            fprintf(stderr, "%s\n", i18n::tr("TuxBlox: refusing to run as root. Re-run as a normal user, or pass "
                                             "--allow-root if you have a specific reason."));
            return 1;
        }
        printf("%s\n", i18n::tr("WARNING: The current user is root, it is highly recommended to launch TuxBlox as "
                                "a normal user unless there is a specific reason why"));
        fflush(stdout);
    }

    HeadlessRun = options.headless;

    if (!options.dir.empty()) {
        std::error_code ec;
        const std::filesystem::path path(options.dir);
        if (std::filesystem::exists(path, ec) && !std::filesystem::is_directory(path, ec)) {
            reportError(i18n::trf("--dir names a file, not a folder: {0}", {options.dir}));
            return 2;
        }
        if (!std::filesystem::exists(path.parent_path(), ec)) {
            reportError(i18n::trf("--dir's parent folder does not exist: {0}", {options.dir}));
            return 2;
        }
    }

    if (options.uninstall) {
        std::string uiBinaryPath;
        if (!options.headless && hasGraphicalSession()) {
            const UiStackResult stack = ensureUiStack(kTuxBloxVersion);
            if (stack.ok) {
                uiBinaryPath = stack.uiBinaryPath;
            }
        }

        const bool ok = performUninstall(options.dir.empty() ? installDir() : options.dir);
        const char* failureText = i18n::tr(
            "Desktop shortcuts and URL handlers were removed, but the TuxBlox folder could "
            "not be fully deleted. You may need to remove it manually.");
        if (options.headless) {
            printUninstallResult(ok, failureText);
        } else {
            showUninstallResult(ok, failureText, uiBinaryPath);
        }

        try {
            std::error_code cacheEc;
            std::filesystem::remove_all(uiCacheRoot(), cacheEc);
            const std::string home = homeCacheRoot();
            if (!home.empty()) std::filesystem::remove_all(home, cacheEc);
        } catch (const std::exception&) {
        }
        return ok ? 0 : 1;
    }

    setUserAgent(UserAgentProduct::Installer, reportedVersion(kTuxBloxVersion), options.channel);

    initInstallerFlags(options.dir.empty() ? installDir() : options.dir, options.channel);
    App app(options.channel, releaseSourceFor(options), options.dir);

    if (options.headless) {
        app.start();
        if (!runConsoleInstall(app)) {
            app.cancel(); // no-op if it already finished; unblocks a cancelled run
            return 1;
        }
    } else {
        if (!hasGraphicalSession()) {
            reportError(i18n::tr("There is no graphical session to show the installer in. Run this installer from your desktop, or use --headless to install from the terminal."));
            app.cancel();
            return 1;
        }
        const UiStackResult stack = ensureUiStack(kTuxBloxVersion);
        if (!stack.ok) {
            app.cancel();
            reportError(stack.errorMessage);
            if (!stack.errorDetail.empty()) {
                fprintf(stderr, "Details: %s\n", stack.errorDetail.c_str());
            }
            return 1;
        }
        app.cancel();
        const std::string resolvedDir = options.dir.empty() ? installDir() : std::string();
        std::vector<char*> args;
        args.push_back(const_cast<char*>(stack.uiBinaryPath.c_str()));
        for (int i = 1; i < argc; ++i) {
            args.push_back(argv[i]);
        }
        if (!resolvedDir.empty()) {
            args.push_back(const_cast<char*>("--dir"));
            args.push_back(const_cast<char*>(resolvedDir.c_str()));
        }
        args.push_back(nullptr);
        // the interface installs the libraries it runs from
        if (!stack.stackArchivePath.empty()) setenv(kPayloadSourceEnv, stack.stackArchivePath.c_str(), 1);
        execv(stack.uiBinaryPath.c_str(), args.data());
        const int execError = errno;
        reportError(i18n::tr("TuxBlox unpacked its interface but could not start it. This usually means the folder it was unpacked into does not allow programs to run. Try running this installer with --headless."));
        fprintf(stderr, "Details: %s: %s\n", stack.uiBinaryPath.c_str(), strerror(execError));
        return 1;
    }

    const std::string launcher = app.launcherPath();

    if (options.noLaunch) {
        return 0;
    }

    if (options.allowRoot) {
        execl(launcher.c_str(), launcher.c_str(), "--allow-root", (char*)nullptr);
    } else {
        execl(launcher.c_str(), launcher.c_str(), (char*)nullptr);
    }
    reportError(i18n::trf("TuxBlox was installed successfully, but failed to launch {0}. "
                          "You can try running it manually.", {launcher}));
    return 1;
}
