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

#include "process_launcher.h"
#include "log_entry.h"
#include "versions_manifest.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;

static bool contains(const std::vector<std::string>& env, const std::string& kv) {
    return std::find(env.begin(), env.end(), kv) != env.end();
}

int main() {
    using namespace tuxblox;
    using namespace std::chrono_literals;

    assert(compatBinaryPath("/x/tuxblox") == "/x/tuxblox/compat/main");

    {
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Player);
        assert(contains(env, "TUXBLOX_PREFIX=/x/tuxblox/runtime"));
        assert(contains(env, "TUXBLOX_LOG_DIR=/x/tuxblox/logs"));
        assert(!contains(env, "DXVK_ASYNC=1"));
        assert(!contains(env, "DXVK_CONFIG=dxgi.enableDummyCompositionSwapchain=True"));
    }

    {
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Studio, false);
        assert(contains(env, "DXVK_CONFIG=dxgi.enableDummyCompositionSwapchain=True"));
    }

    {
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Studio, true);
        assert(contains(env,
                        "DXVK_CONFIG=dxgi.enableDummyCompositionSwapchain=True;dxgi.syncInterval=1"));
    }

    {
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Player, true);
        assert(!contains(env, "DXVK_CONFIG=dxgi.syncInterval=1"));
    }

    {
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Player, true, true);
        assert(contains(env, "ROSEMARY_SHADER_THREADS=" + std::to_string(shaderCompileThreads())));
    }

    {
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Player, true, false);
        assert(contains(env, "ROSEMARY_SHADER_THREADS=1"));
    }

    {
        setenv("HOME", "/home/someone", 1);
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Player, true, true);
        assert(contains(env, "ROSEMARY_SHADER_CACHE=/home/someone/.cache/tuxblox/shadercache/player"));
        assert(shaderCachePath(LaunchTarget::Studio) ==
               "/home/someone/.cache/tuxblox/shadercache/studio");
    }

    {
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Studio, false, false);
        assert(contains(env,
                        "DXVK_CONFIG=dxgi.enableDummyCompositionSwapchain=True;dxvk.numCompilerThreads=1"));
    }

    {
        auto env = launchEnvVars("/x/tuxblox", LaunchTarget::Studio, false, true);
        assert(!contains(env,
                         "DXVK_CONFIG=dxgi.enableDummyCompositionSwapchain=True;dxvk.numCompilerThreads=1"));
    }

    {
        assert(metalPresentationMode("", true) == "fifo");
        assert(metalPresentationMode("", false) == "mailbox");

        assert(metalPresentationMode("vsync", false) == "fifo");
        assert(metalPresentationMode("immediate", true) == "immediate");
        assert(metalPresentationMode("mailbox", true) == "mailbox");
        assert(metalPresentationMode("avsync", true) == "fifo_relaxed");

        assert(metalPresentationMode("nonsense", true) == "fifo");
        assert(metalPresentationMode("nonsense", false) == "mailbox");
    }

    {
        assert(reportedRefreshRate(0, true).empty());
        assert(reportedRefreshRate(0, false) == "1000000");

        assert(reportedRefreshRate(240, true) == "240");
        assert(reportedRefreshRate(240, false) == "240");
    }

    {
        assert(getenv("TUXBLOX_PREFIX") == nullptr);
        (void)launchEnvVars("/x/tuxblox", LaunchTarget::Player);
        assert(getenv("TUXBLOX_PREFIX") == nullptr);
    }

    {
        TrackedProcess p;
        assert(p.start({"sh", "-c", "exit 0"}));
        assert(p.isRunning());
        std::this_thread::sleep_for(200ms);
        p.poll();
        assert(!p.isRunning());
    }

    {
        namespace fs = std::filesystem;
        fs::path pidFile = fs::temp_directory_path() / "tuxblox_test_process_launcher_grandchild_pid";
        fs::remove(pidFile);

        TrackedProcess p;
        std::string cmd = "sleep 30 & echo $! > " + pidFile.string() + "; wait";
        assert(p.start({"sh", "-c", cmd}));
        assert(p.isRunning());

        // wait for the grandchild's pid to actually be written.
        pid_t grandchildPid = -1;
        for (int i = 0; i < 50 && grandchildPid <= 0; ++i) {
            std::this_thread::sleep_for(50ms);
            std::ifstream in(pidFile);
            if (in) in >> grandchildPid;
        }
        assert(grandchildPid > 0);
        assert(fs::exists("/proc/" + std::to_string(grandchildPid)));

        p.stop();
        std::this_thread::sleep_for(2500ms); // stop() now has its own ~2s SIGTERM grace period, see Finding 2
        p.poll();
        assert(!p.isRunning());
        assert(!fs::exists("/proc/" + std::to_string(grandchildPid))); // grandchild actually reaped too

        fs::remove(pidFile);
    }

    {
        TrackedProcess p;
        assert(p.start({"sleep", "5"}));
        assert(p.isRunning());
        bool second = p.start({"sleep", "5"});
        assert(!second);
        p.stop();
        std::this_thread::sleep_for(300ms);
        p.poll();
        assert(!p.isRunning());
    }

    // ProcessLauncher: Player and Studio are tracked independently.
    {
        ProcessLauncher launcher("/nonexistent/tuxblox_test_install_dir");
        assert(!launcher.pollIsRunning(LaunchTarget::Player));
        assert(!launcher.pollIsRunning(LaunchTarget::Studio));
        launcher.stop(LaunchTarget::Player); // no-op, must not throw/crash
        launcher.stop(LaunchTarget::Studio);
    }

    {
        assert(std::string(exitCodeTitle(0)) == "OK");
        assert(std::string(exitCodeTitle(1)) == "General Error");
        assert(std::string(exitCodeTitle(132)) == "Illegal CPU instruction");
        assert(std::string(exitCodeTitle(139)) == "Segmentation Fault");
        assert(exitCodeTitle(999999) == nullptr);

        assert(std::string(exitCodeTitle(-2147483391)) == "Assertion failed");
        assert(std::string(exitCodeTitle(static_cast<int>(0x80000101))) == "Assertion failed");
        assert(std::string(exitCodeTitle(static_cast<int>(0xC0000005))) == "Access Violation");
        assert(std::string(exitCodeTitle(static_cast<int>(0xC0000409))) == "Stack Buffer Overrun");
    }

    {
        assert(wasForceTerminated(128 + SIGTERM));
        assert(wasForceTerminated(128 + SIGKILL));
        assert(wasForceTerminated(128 + SIGINT));
        assert(wasForceTerminated(128 + SIGHUP));

        // a fault is a crash and must still be reported
        assert(!wasForceTerminated(139));
        assert(!wasForceTerminated(134));
        assert(!wasForceTerminated(132));
        assert(!wasForceTerminated(0));
        assert(!wasForceTerminated(1));
        assert(!wasForceTerminated(2));
        assert(!wasForceTerminated(static_cast<int>(0xC0000005)));
        assert(!wasForceTerminated(static_cast<int>(0xC00000FD)));
    }

    {
        TrackedProcess p;
        assert(p.start({"sh", "-c", "exit 7"}));
        std::this_thread::sleep_for(200ms);
        p.poll();
        assert(!p.isRunning());
        auto ev = p.takeExitEvent();
        assert(ev.has_value());
        assert(ev->exitCode == 7);
        assert(!ev->stopRequested);
        assert(!p.takeExitEvent().has_value());
    }

    {
        TrackedProcess p;
        assert(p.start({"sleep", "30"}));
        assert(p.isRunning());
        p.stop();
        std::this_thread::sleep_for(2500ms);
        p.poll();
        assert(!p.isRunning());
        auto ev = p.takeExitEvent();
        assert(ev.has_value());
        assert(ev->exitCode != 0);
        assert(ev->stopRequested);
    }

    {
        namespace fs = std::filesystem;
        fs::path logPath = fs::temp_directory_path() / "tuxblox_test_process_launcher_log.txt";
        fs::remove(logPath);

        TrackedProcess p;
        assert(p.start({"sh", "-c", "echo hello-stdout; echo hello-stderr 1>&2"}, {}, logPath.string()));
        std::this_thread::sleep_for(200ms);
        p.poll();
        assert(!p.isRunning());

        std::ifstream in(logPath);
        assert(in);
        std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        assert(contents.find("hello-stdout") != std::string::npos);
        assert(contents.find("hello-stderr") != std::string::npos);

        fs::remove(logPath);
    }

    {
        namespace fs = std::filesystem;
        fs::path installDir = fs::temp_directory_path() / "tuxblox_test_stage_install_dir";
        fs::remove_all(installDir);
        fs::create_directories(installDir / "RobloxPlayer");
        {
            std::ofstream out(installDir / "RobloxPlayer" / "RobloxPlayerInstaller.exe");
            out << "fake installer";
        }

        std::string exePath = resolveOrBootstrapExePath(LaunchTarget::Player, installDir.string());
        fs::path expected = installDir / "runtime" / "pfx" / "drive_c" / "TuxBloxStaging" / "RobloxPlayerInstaller.exe";
        assert(exePath == expected.string());
        assert(fs::exists(expected));

        fs::remove_all(installDir);
    }

    {
        namespace fs = std::filesystem;
        fs::path logPath = fs::temp_directory_path() / "tuxblox_test_real_exit_code_log.txt";
        {
            std::ofstream out(logPath);
            out << "some proton startup noise\n";
            out << "TUXBLOX_REAL_EXIT_CODE=-2147467260\n";
            out << "more noise\n";
        }
        auto real = findRealExitCodeInLog(logPath.string());
        assert(real.has_value());
        assert(*real == -2147467260);
        fs::remove(logPath);
    }

    {
        namespace fs = std::filesystem;
        fs::path logPath = fs::temp_directory_path() / "tuxblox_test_real_beats_wrapper_log.txt";
        {
            std::ofstream out(logPath);
            out << "TUXBLOX_REAL_EXIT_CODE=-2147467260\n";
            out << "TUXBLOX_WRAPPER_EXIT_CODE=134\n";
        }
        auto real = findRealExitCodeInLog(logPath.string());
        assert(real.has_value());
        assert(*real == -2147467260);
        fs::remove(logPath);
    }

    {
        namespace fs = std::filesystem;
        fs::path logPath = fs::temp_directory_path() / "tuxblox_test_wrapper_only_log.txt";
        {
            std::ofstream out(logPath);
            out << "some proton startup noise\n";
            out << "TUXBLOX_WRAPPER_EXIT_CODE=139\n";
        }
        auto real = findRealExitCodeInLog(logPath.string());
        assert(real.has_value());
        assert(*real == 139);
        fs::remove(logPath);
    }

    {
        namespace fs = std::filesystem;
        fs::path logPath = fs::temp_directory_path() / "tuxblox_test_fault_then_signal_log.txt";
        {
            std::ofstream out(logPath);
            out << "TUXBLOX_REAL_EXIT_CODE=-1073741819\n";
            out << "TUXBLOX_REAL_EXIT_CODE=143\n";
        }
        auto real = findRealExitCodeInLog(logPath.string());
        assert(real.has_value());
        assert(*real == -1073741819);
        assert(!wasForceTerminated(*real));
        fs::remove(logPath);
    }

    {
        // only signals: still a force terminate
        namespace fs = std::filesystem;
        fs::path logPath = fs::temp_directory_path() / "tuxblox_test_signal_only_log.txt";
        {
            std::ofstream out(logPath);
            out << "TUXBLOX_REAL_EXIT_CODE=137\n";
            out << "TUXBLOX_REAL_EXIT_CODE=143\n";
        }
        auto real = findRealExitCodeInLog(logPath.string());
        assert(real.has_value());
        assert(*real == 143);
        assert(wasForceTerminated(*real));
        fs::remove(logPath);
    }

    {
        namespace fs = std::filesystem;
        fs::path logPath = fs::temp_directory_path() / "tuxblox_test_real_exit_code_log_empty.txt";
        {
            std::ofstream out(logPath);
            out << "nothing relevant here\n";
        }
        assert(!findRealExitCodeInLog(logPath.string()).has_value());
        assert(!findRealExitCodeInLog("/nonexistent/tuxblox_test_no_such_log.txt").has_value());
        fs::remove(logPath);
    }

    // nothing installed at all means no path.
    {
        namespace fs = std::filesystem;
        fs::path dir = fs::temp_directory_path() / "tuxblox_test_process_launcher_activepin";
        fs::remove_all(dir);
        fs::create_directories(dir);
        assert(resolveActiveVersionExePath(LaunchTarget::Player, dir.string()).empty());
        fs::remove_all(dir);
    }

    {
        namespace fs = std::filesystem;
        fs::path dir = fs::temp_directory_path() / "tuxblox_test_process_launcher_activepin2";
        fs::remove_all(dir);
        fs::create_directories(dir);
        assert(resolveActiveVersionExePath(LaunchTarget::Player, dir.string()).empty());
        fs::remove_all(dir);
    }

    {
        namespace fs = std::filesystem;
        fs::path dir = fs::temp_directory_path() / "tuxblox_test_process_launcher_activepin3";
        fs::remove_all(dir);
        fs::path versionDir = dir / "runtime/pfx/drive_c/users/user/AppData/Local/Roblox/Versions/version-abc123";
        fs::create_directories(versionDir);
        std::ofstream exeStub(versionDir / "RobloxStudioBeta.exe");
        exeStub << "stub";
        exeStub.close();

        std::string resolved = resolveActiveVersionExePath(LaunchTarget::Studio, dir.string());
        assert(resolved == (versionDir / "RobloxStudioBeta.exe").string());
        fs::remove_all(dir);
    }

    {
        const fs::path tmp = fs::temp_directory_path() / "tuxblox_launch_logname_test";
        fs::remove_all(tmp);
        fs::create_directories(tmp / "logs");

        const std::string a = launchLogPath(tmp.string(), LaunchTarget::Studio);
        assert(a.find("/logs/Studio-") != std::string::npos);
        assert(a.rfind(".log") == a.size() - 4);
        assert(a.find("-" + std::to_string(getpid()) + ".log") != std::string::npos);

        const std::string p = launchLogPath(tmp.string(), LaunchTarget::Player);
        assert(p.find("/logs/Player-") != std::string::npos);

        // timestamp is UTC in the compact ISO-8601 form: Studio-20260912T143107Z-<pid>.log
        const std::string stamp = a.substr(a.find("/logs/Studio-") + 13, 16);
        assert(stamp.size() == 16);
        assert(stamp[8] == 'T');
        assert(stamp[15] == 'Z');
        for (std::size_t i = 0; i < stamp.size(); ++i) {
            if (i == 8 || i == 15) continue;
            assert(stamp[i] >= '0' && stamp[i] <= '9');
        }

        fs::remove_all(tmp);
    }

    {
        fs::path tmp = fs::temp_directory_path() / "tuxblox_test_append_session_line";
        fs::remove_all(tmp);
        fs::create_directories(tmp);
        const std::string log = (tmp / "Player-20261115T000000Z-1.log").string();
        {
            std::ofstream out(log);
            out << "2026-11-15T00:45:46.872Z,0.872850,2e78,6,Warning [FLog::Output] something\n";
        }

        appendSessionLine(log, "Exit Code: 0");

        std::ifstream in(log);
        std::vector<std::string> lines;
        std::string line;
        while (std::getline(in, line)) lines.push_back(line);
        assert(lines.size() == 2);

        const std::vector<LogEntry> entries = groupLogEntries(lines);
        assert(entries.size() == 2);
        assert(entries[1].source == LogSource::TuxBlox);
        assert(entries[1].text == "TuxBlox: Exit Code: 0");
        assert(entries[1].time.size() == 12 && entries[1].time[2] == ':');

        fs::remove_all(tmp);
    }

    {
        fs::path tmp = fs::temp_directory_path() / "tuxblox_test_cap_session_log";
        fs::remove_all(tmp);
        fs::create_directories(tmp);
        const std::string log = (tmp / "Studio-20261115T000000Z-1.log").string();

        auto numbered = [](int i) {
            std::string text = "line " + std::to_string(i);
            text.resize(49, '.');
            return text;
        };

        {
            std::ofstream out(log, std::ios::binary);
            for (int i = 0; i < 1000; ++i) out << numbered(i) << "\n";
        }
        const auto full = static_cast<long long>(fs::file_size(log));

        assert(!capSessionLog(log, full + 1));
        assert(static_cast<long long>(fs::file_size(log)) == full);

        assert(capSessionLog(log, 10000));
        assert(static_cast<long long>(fs::file_size(log)) <= 10000 + 64);

        std::vector<std::string> kept;
        {
            std::ifstream in(log);
            std::string line;
            while (std::getline(in, line)) kept.push_back(line);
        }
        assert(kept.front() == numbered(0));
        assert(kept.back() == numbered(999));

        int markers = 0;
        long long dropped = 0;
        for (const std::string& line : kept) {
            if (line.rfind("(", 0) != 0 || line.find(" lines truncated)") == std::string::npos) continue;
            ++markers;
            dropped = std::atoll(line.c_str() + 1);
        }
        assert(markers == 1);
        assert(dropped > 0);
        assert(static_cast<long long>(kept.size()) - 1 + dropped == 1000);

        assert(!capSessionLog("/nonexistent/tuxblox_test_no_such_log.txt", 10));

        fs::remove_all(tmp);
    }

    printf("process_launcher: all tests passed\n");
    return 0;
}
