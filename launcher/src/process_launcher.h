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

#pragma once
#include <optional>
#include <string>
#include <vector>
#include <mutex>
#include <sys/types.h>
#include "lnk_resolver.h"
#include "launch_paths.h"

namespace tuxblox {

struct ExitEvent {
    int exitCode = 0;
    bool stopRequested = false;
};

const char* exitCodeTitle(int exitCode);

bool wasForceTerminated(int exitCode);

std::optional<int> findRealExitCodeInLog(const std::string& logPath);

void appendSessionLine(const std::string& logPath, const std::string& message);

bool capSessionLog(const std::string& logPath, long long maxBytes);

class TrackedProcess {
public:
    bool start(const std::vector<std::string>& argv, const std::vector<std::string>& env = {},
               const std::string& logFilePath = "");
    void poll();
    bool isRunning() const;
    void stop();

    std::optional<ExitEvent> takeExitEvent();

private:
    mutable std::mutex mutex_;
    pid_t pid_ = -1;
    bool running_ = false;
    bool stopRequested_ = false;
    std::optional<ExitEvent> pendingExitEvent_;
};

struct LaunchOutcome {
    bool ok = false;
    std::string errorMessage;
    std::string logPath; // where this launch's stdout/stderr were captured, valid only if ok
    bool wasBootstrapInstall = false;
};

std::string resolveOrBootstrapExePath(LaunchTarget target, const std::string& installDir);

bool launchRegistryEditor(const std::string& installDir);

std::string launchLogPath(const std::string& installDir, LaunchTarget target);

std::string metalPresentationMode(const std::string& asked, bool vsync);

std::string reportedRefreshRate(int64_t asked, bool vsync);

class ProcessLauncher {
public:
    explicit ProcessLauncher(std::string installDir);

    bool pollIsRunning(LaunchTarget target);
    LaunchOutcome launch(LaunchTarget target, const std::string& uri = "",
                          const std::vector<std::string>& extraEnv = {});
    void stop(LaunchTarget target);

    std::optional<ExitEvent> takeExitEvent(LaunchTarget target);

private:
    TrackedProcess& processFor(LaunchTarget target);

    std::string installDir_;
    TrackedProcess player_;
    TrackedProcess studio_;
};

} // namespace tuxblox
