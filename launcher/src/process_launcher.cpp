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
#include "FlagManager.h"
#include "fastflag_file.h"
#include "mac_client.h"
#include "process_launcher.h"
#include "settings.h"
#include "wine_shortcut_export.h"
#include "i18n.h"
#include "root_guard.h"
#include "launch_paths.h"
#include "system_info.h"

#include "downloader.h"
#include "install_paths.h"
#include "prefix_session.h"
#include "roblox_deploy.h"
#include "versions_manifest.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <signal.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;

namespace tuxblox {

bool wasForceTerminated(int exitCode) {
    return exitCode == 128 + SIGTERM || exitCode == 128 + SIGKILL ||
           exitCode == 128 + SIGINT || exitCode == 128 + SIGHUP;
}

const char* exitCodeTitle(int exitCode) {
    switch (exitCode) {
        case 0:   return i18n::tr("OK");
        case 1:   return i18n::tr("General Error");
        case 127: return i18n::tr("Not Executable");
        case 132: return i18n::tr("Illegal CPU instruction");
        case 134: return i18n::tr("Aborted");
        case 137: return i18n::tr("Killed");
        case 139: return i18n::tr("Segmentation Fault");
        case 143: return i18n::tr("Terminated");
        case static_cast<int>(0x80000003): return i18n::tr("Breakpoint");
        case static_cast<int>(0x80000101): return i18n::tr("Assertion failed");
        case static_cast<int>(0xC0000005): return i18n::tr("Access Violation");
        case static_cast<int>(0xC000001D): return i18n::tr("Illegal CPU instruction");
        case static_cast<int>(0xC0000094): return i18n::tr("Division by Zero");
        case static_cast<int>(0xC00000FD): return i18n::tr("Stack Overflow");
        case static_cast<int>(0xC0000135): return i18n::tr("Missing Library");
        case static_cast<int>(0xC0000139): return i18n::tr("Missing Library Entry Point");
        case static_cast<int>(0xC000013A): return i18n::tr("Interrupted");
        case static_cast<int>(0xC0000142): return i18n::tr("Library Failed to Start");
        case static_cast<int>(0xC0000374): return i18n::tr("Heap Corruption");
        case static_cast<int>(0xC0000409): return i18n::tr("Stack Buffer Overrun");
        default:  return nullptr; // not in the table -- caller shows the bare code, no made-up description
    }
}

void appendSessionLine(const std::string& logPath, const std::string& message) {
    if (logPath.empty()) return;

    static const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

    struct timespec now {};
    struct tm utc {};
    if (::clock_gettime(CLOCK_REALTIME, &now) != 0 || ::gmtime_r(&now.tv_sec, &utc) == nullptr) return;

    char head[96];
    const int length = std::snprintf(
        head, sizeof(head), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ,%.6f,%04x,6,Info TuxBlox: ",
        utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec,
        static_cast<int>(now.tv_nsec / 1000000), elapsed,
        static_cast<unsigned>(::getpid()) & 0xffffu);
    if (length <= 0) return;

    std::ofstream out(logPath, std::ios::binary | std::ios::app);
    if (!out) return;
    out << std::string(head, static_cast<size_t>(length)) << message << "\n";
}

bool capSessionLog(const std::string& logPath, long long maxBytes) {
    if (logPath.empty() || maxBytes <= 0) return false;

    std::error_code ec;
    const long long size = static_cast<long long>(fs::file_size(logPath, ec));
    if (ec || size <= maxBytes) return false;

    const long long half = maxBytes / 2;
    std::ifstream in(logPath, std::ios::binary);
    if (!in) return false;

    std::string head(static_cast<size_t>(half), '\0');
    in.read(head.data(), static_cast<std::streamsize>(half));
    head.resize(static_cast<size_t>(in.gcount()));
    if (const size_t end = head.rfind('\n'); end != std::string::npos) head.resize(end + 1);

    in.clear();
    in.seekg(static_cast<std::streamoff>(size - half));
    std::string tail(static_cast<size_t>(half), '\0');
    in.read(tail.data(), static_cast<std::streamsize>(half));
    tail.resize(static_cast<size_t>(in.gcount()));
    if (const size_t start = tail.find('\n'); start != std::string::npos) tail.erase(0, start + 1);

    long long remaining = size - static_cast<long long>(head.size()) - static_cast<long long>(tail.size());
    if (remaining <= 0) return false;

    long long dropped = 0;
    in.clear();
    in.seekg(static_cast<std::streamoff>(head.size()));
    std::vector<char> buffer(64 * 1024);
    while (remaining > 0 && in) {
        const auto want = static_cast<std::streamsize>(
            std::min<long long>(remaining, static_cast<long long>(buffer.size())));
        in.read(buffer.data(), want);
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        dropped += std::count(buffer.begin(), buffer.begin() + got, '\n');
        remaining -= got;
    }
    in.close();

    const std::string capped = logPath + ".capped";
    {
        std::ofstream out(capped, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << head;
        if (!head.empty() && head.back() != '\n') out << "\n";
        out << "(" << dropped << " lines truncated)\n" << tail;
        out.flush();
        if (!out) {
            out.close();
            fs::remove(capped, ec);
            return false;
        }
    }

    fs::rename(capped, logPath, ec);
    if (ec) {
        fs::remove(capped, ec);
        return false;
    }
    return true;
}

std::optional<int> findRealExitCodeInLog(const std::string& logPath) {
    if (logPath.empty()) return std::nullopt;

    std::ifstream in(logPath);
    if (!in) return std::nullopt;

    constexpr const char* kRealMarker = "TUXBLOX_REAL_EXIT_CODE=";
    constexpr const char* kWrapperMarker = "TUXBLOX_WRAPPER_EXIT_CODE=";
    const size_t realLen = std::strlen(kRealMarker);
    const size_t wrapperLen = std::strlen(kWrapperMarker);

    std::optional<int> real, realFault, wrapper;
    std::string line;
    while (std::getline(in, line)) {
        std::optional<int>* slot = nullptr;
        size_t markerLen = 0;
        if (line.compare(0, realLen, kRealMarker) == 0) {
            slot = &real;
            markerLen = realLen;
        } else if (line.compare(0, wrapperLen, kWrapperMarker) == 0) {
            slot = &wrapper;
            markerLen = wrapperLen;
        } else {
            continue;
        }
        try {
            const int code = std::stoi(line.substr(markerLen));
            *slot = code;
            if (slot == &real && !wasForceTerminated(code)) realFault = code;
        } catch (const std::exception&) {
            // malformed line -- ignore and keep whatever was found earlier.
        }
    }
    if (realFault) return realFault;
    return real ? real : wrapper;
}

bool TrackedProcess::start(const std::vector<std::string>& argv, const std::vector<std::string>& env,
                            const std::string& logFilePath) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (running_) return false;
    }
    if (argv.empty()) return false;

    pid_t pid = fork();
    if (pid < 0) return false;

    if (pid == 0) {
        setpgid(0, 0);

        if (!logFilePath.empty()) {
            int fd = ::open(logFilePath.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
            if (fd >= 0) {
                dup2(fd, STDOUT_FILENO);
                dup2(fd, STDERR_FILENO);
                if (fd > STDERR_FILENO) close(fd);
            }
        }

        clearInheritedQtEnvironment();
        for (const auto& kv : env) {
            auto pos = kv.find('=');
            if (pos != std::string::npos) {
                setenv(kv.substr(0, pos).c_str(), kv.substr(pos + 1).c_str(), 1);
            }
        }
        std::vector<char*> cargv;
        cargv.reserve(argv.size() + 1);
        for (const auto& a : argv) cargv.push_back(const_cast<char*>(a.c_str()));
        cargv.push_back(nullptr);
        execvp(cargv[0], cargv.data());
        _exit(127); // only reached if execvp failed
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        pid_ = pid;
        running_ = true;
        stopRequested_ = false;
        pendingExitEvent_.reset();
    }
    return true;
}

void TrackedProcess::poll() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!running_) return;
    int status = 0;
    pid_t r = waitpid(pid_, &status, WNOHANG);
    if (r == pid_) {
        int code = 0;
        if (WIFEXITED(status)) {
            code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            code = 128 + WTERMSIG(status);
        }
        pendingExitEvent_ = ExitEvent{code, stopRequested_};
        running_ = false;
        pid_ = -1;
    } else if (r < 0) {
        running_ = false;
        pid_ = -1;
    }
}

bool TrackedProcess::isRunning() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return running_;
}

std::optional<ExitEvent> TrackedProcess::takeExitEvent() {
    std::lock_guard<std::mutex> lock(mutex_);
    auto ev = pendingExitEvent_;
    pendingExitEvent_.reset();
    return ev;
}

void TrackedProcess::stop() {
    pid_t pidToKill;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_) return;
        stopRequested_ = true;
        pidToKill = pid_;
    }
    kill(-pidToKill, SIGTERM);
    for (int i = 0; i < 20; ++i) {
        poll();
        if (!isRunning()) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (isRunning()) {
        kill(-pidToKill, SIGKILL);
    }
}

namespace {

std::string stageInPrefix(const std::string& installDir, const std::string& srcPath) {
    const std::string stageDir = installDir + "/runtime/pfx/drive_c/TuxBloxStaging";
    std::error_code ec;
    fs::create_directories(stageDir, ec);
    const std::string dest = stageDir + "/" + fs::path(srcPath).filename().string();
    fs::copy_file(srcPath, dest, fs::copy_options::overwrite_existing, ec);
    if (ec) return srcPath; // best-effort -- fall back to the raw path if the copy failed
    return dest;
}

} // namespace

std::string resolveOrBootstrapExePath(LaunchTarget target, const std::string& installDir) {
    const std::string driveC = installDir + "/runtime/pfx/drive_c";
    std::string found = resolveExePath(target, driveC);
    if (!found.empty()) return found; // already inside the prefix's C: -- no staging needed

    // Roblox's installer refuses to run beside another copy of itself.
    if (prefixSessions(installDir + "/runtime/pfx").installers > 0) return "";

    const bool isPlayer = target == LaunchTarget::Player;
    const std::string cacheDir = installDir + (isPlayer ? "/RobloxPlayer" : "/RobloxStudio");
    const std::string installerName = robloxInstallerName(target);
    const std::string installerPath = cacheDir + "/" + installerName;
    const std::string url = std::string("https://setup.rbxcdn.com/") + installerName;

    if (fs::exists(installerPath)) return stageInPrefix(installDir, installerPath);

    std::error_code ec;
    fs::create_directories(cacheDir, ec);
    std::atomic<bool> noCancel{false};
    // a half-written exe would read as present next time.
    const std::string partial = installerPath + ".part";
    auto outcome = downloadFile(url, partial, [](uint64_t, uint64_t) {}, &noCancel);
    if (outcome.result != DownloadResult::Ok) {
        fs::remove(partial, ec);
        return "";
    }
    fs::rename(partial, installerPath, ec);
    if (ec) return "";
    return stageInPrefix(installDir, installerPath);
}

ProcessLauncher::ProcessLauncher(std::string installDir) : installDir_(std::move(installDir)) {}

TrackedProcess& ProcessLauncher::processFor(LaunchTarget target) {
    return target == LaunchTarget::Player ? player_ : studio_;
}

bool ProcessLauncher::pollIsRunning(LaunchTarget target) {
    TrackedProcess& p = processFor(target);
    p.poll();
    return p.isRunning();
}

namespace {

std::string logTimestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tmBuf{};
    gmtime_r(&t, &tmBuf);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%dT%H%M%SZ", &tmBuf);
    return buf;
}

} // namespace

std::string launchLogPath(const std::string& installDir, LaunchTarget target) {
    const std::string targetName = target == LaunchTarget::Player ? "Player" : "Studio";
    return installDir + "/logs/" + targetName + "-" + logTimestamp() + "-" +
           std::to_string(getpid()) + ".log";
}

bool launchRegistryEditor(const std::string& installDir) {
    const std::string exePath = installDir + "/runtime/pfx/drive_c/windows/regedit.exe";
    std::error_code ec;
    if (!fs::exists(exePath, ec) || ec) return false;

    std::vector<std::string> argv = {compatBinaryPath(installDir), "run"};
    if (allowRoot()) argv.push_back("--allow-root");
    argv.push_back(exePath);

    std::vector<char*> cargv;
    cargv.reserve(argv.size() + 1);
    for (const std::string& argument : argv) cargv.push_back(const_cast<char*>(argument.c_str()));
    cargv.push_back(nullptr);
    const std::vector<std::string> env = launchEnvVars(installDir, LaunchTarget::Player, loadSettings(installDir).vsync ? displayRefreshHz() : 0,
                                                   loadSettings(installDir).parallelShaderCompile);

    const pid_t outer = fork();
    if (outer < 0) return false;
    if (outer == 0) {
        if (fork() == 0) {
            setsid();
            clearInheritedQtEnvironment();
            for (const std::string& pair : env) {
                const size_t equals = pair.find('=');
                if (equals != std::string::npos) {
                    setenv(pair.substr(0, equals).c_str(), pair.substr(equals + 1).c_str(), 1);
                }
            }
            execvp(cargv[0], cargv.data());
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    while (waitpid(outer, &status, 0) < 0 && errno == EINTR) {
    }
    return true;
}

static std::string menuBar(const std::string& asked) {
    if (asked == "intitle") return "titlebar";
    if (asked == "belowtitle") return "strip";
    if (asked == "hidden") return "none";
    return std::string();
}

std::string reportedRefreshRate(int64_t asked, bool vsync) {
    if (asked > 0) return std::to_string(asked);
    if (vsync) return std::string();
    return "1000000";
}

std::string metalPresentationMode(const std::string& asked, bool vsync) {
    if (asked == "immediate") return "immediate";
    if (asked == "mailbox") return "mailbox";
    if (asked == "vsync") return "fifo";
    if (asked == "avsync") return "fifo_relaxed";
    return vsync ? "fifo" : "mailbox";
}

static void macClientEnv(LaunchTarget target, const std::string& installDir,
                         std::vector<std::string>& env) {
    const Settings settings = loadSettings(installDir);
    env.push_back("ROSEMARY_PROC_TRANSLATED=0");
    env.push_back("TUXBLOX_WEBVIEW_GPU=0");
    // the desktop draws the window, never the client.
    env.push_back("ROSEMARY_DECORATIONS=server");
    env.push_back(std::string("ROSEMARY_PLAIN_CTRL_CLICK=") +
                  (flagBool("tuxbloxMacPlainCtrlClick") ? "1" : "0"));
    if (const std::string icons = windowControlIconsPath(); !icons.empty()) {
        env.push_back("ROSEMARY_WINDOW_CONTROLS=" + icons);
    }
    if (const std::string hz = reportedRefreshRate(flagInt("tuxbloxMacReportedRefreshRate"), settings.vsync);
        !hz.empty()) {
        env.push_back("ROSEMARY_SCREEN_REFRESH_RATE=" + hz);
    }
    env.push_back("ROSEMARY_METAL_PRESENTATION_MODE=" +
                  metalPresentationMode(flagString("tuxbloxMetalPresentationMode"), settings.vsync));
    if (!settings.vsync) {
        const int64_t rate = flagInt("tuxbloxMacUncappedDisplayLinkRate");
        env.push_back("ROSEMARY_DISPLAY_LINK_RATE=" + std::to_string(rate > 0 ? rate : 10000));
    }

    std::string channels = "logfile";
    if (settings.debugLogging) channels += ",prefix,webkit,metal,import,library";
    for (const std::string& pair : env) {
        const std::string key = "ROSEMARY_DEBUG=";
        if (pair.rfind(key, 0) != 0) continue;
        const std::string asked = pair.substr(key.size());
        if (!asked.empty()) channels += "," + asked;
    }
    env.push_back("ROSEMARY_DEBUG=" + channels);

    if (flagBool("tuxbloxMacPreferXWayland") && std::getenv("WAYLAND_DISPLAY") != nullptr) {
        env.push_back("SDL_VIDEODRIVER=x11");
    }
    std::string askedMenu = flagString("tuxbloxMacMenuBar");
    if (askedMenu.empty() && target == LaunchTarget::Player) askedMenu = "hidden";
    const std::string menu = menuBar(askedMenu);
    if (!menu.empty()) {
        env.push_back("ROSEMARY_MENU=" + menu);
    }
    env.push_back(std::string("SDL_APP_ID=net.tuxblox.TuxBlox.") +
                  (target == LaunchTarget::Studio ? "Studio" : "Player"));
    env.push_back("TUXBLOX_MAC_CLIENT=1");
}

LaunchOutcome ProcessLauncher::launch(LaunchTarget target, const std::string& uri,
                                       const std::vector<std::string>& extraEnv) {
    TrackedProcess& p = processFor(target);
    if (p.isRunning()) {
        return {false, i18n::tr("already running"), "", false};
    }

    if (target == LaunchTarget::Player) stopPrefixSessions(installDir_, LaunchTarget::Player);

    const bool macClient = macclient::servesTarget(target);
    std::string exePath;
    bool wasBootstrapInstall = false;
    if (macClient) {
        const Settings settings = loadSettings(installDir_);
        macclient::EnsureResult prepared = macclient::ensureCurrent(installDir_, "", {}, target);
        if (!prepared.ok) {
            return {false,
                    std::string(i18n::tr("could not prepare the Roblox client")) + ": " +
                        prepared.error,
                    "", false};
        }
        exePath = prepared.build.exe;

        exportPrefixShortcuts(installDir_, selfExePath());

        const std::string flagError = macclient::writeAppSettings(
            prepared.build, renderClientAppSettings(settings.fastFlags.player));
        if (!flagError.empty()) {
            return {false,
                    std::string(i18n::tr("could not write the Roblox settings")) + ": " + flagError,
                    "", false};
        }
    } else {
        exePath = resolveActiveVersionExePath(target, installDir_);
    }
    if (!macClient && exePath.empty()) {
        exePath = resolveOrBootstrapExePath(target, installDir_);
        const std::string driveC = installDir_ + "/runtime/pfx/drive_c";
        wasBootstrapInstall = !exePath.empty() && resolveExePath(target, driveC).empty();
    }
    if (exePath.empty()) {
        if (prefixSessions(installDir_ + "/runtime/pfx").installers > 0) {
            return {false, i18n::tr("Roblox is already installing"), "", false};
        }
        return {false, i18n::tr("could not resolve or download the Roblox executable"), "", false};
    }

    const Settings launchSettings = loadSettings(installDir_);
    std::vector<std::string> env =
        launchEnvVars(installDir_, target, launchSettings.vsync ? displayRefreshHz() : 0, launchSettings.parallelShaderCompile);
    for (const std::string& kv : flagEnvVars(installDir_)) env.push_back(kv);
    env.insert(env.end(), extraEnv.begin(), extraEnv.end());
    if (macClient) macClientEnv(target, installDir_, env);

    std::vector<std::string> argv = {compatBinaryPath(installDir_), "run"};
    if (allowRoot()) argv.push_back("--allow-root");
    argv.push_back(macClient ? "--mac" : "--win");
    if (macClient) {
        const std::vector<std::string> guest =
            macclient::clientLaunchArgs(macclient::guestExecutable(target), uri);
        argv.insert(argv.end(), guest.begin() + 1, guest.end());
    } else {
        argv.push_back(exePath);
        if (!uri.empty()) argv.push_back(uri);
    }

    const std::string logsDir = installDir_ + "/logs";
    std::error_code ec;
    fs::create_directories(logsDir, ec);
    const std::string logPath = launchLogPath(installDir_, target);

    if (!p.start(argv, env, logPath)) {
        return {false, i18n::tr("failed to start Proton process"), "", false};
    }
    return {true, "", logPath, wasBootstrapInstall};
}

void ProcessLauncher::stop(LaunchTarget target) {
    processFor(target).stop();
}

std::optional<ExitEvent> ProcessLauncher::takeExitEvent(LaunchTarget target) {
    return processFor(target).takeExitEvent();
}

} // namespace tuxblox
