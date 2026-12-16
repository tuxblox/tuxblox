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
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include "lnk_resolver.h"
#include "prefix_session.h"
#include "session_list.h"
#include "settings.h"
#include "updater.h"
#include "versions_manifest.h"

namespace tuxblox {

enum class Tab { Start, About, Settings, Engine, Sessions };

enum class LaunchFollowUp { CloseWindow, ShowSessions };

LaunchFollowUp launchFollowUp(bool minimizeToBackground, bool startedFromTheWindow);

enum class VersionSelectMode { Latest, Previous, Next, ManualHash };

enum class VersionInstallPhase { Idle, ResolvingVersion, DownloadingManifest, DownloadingPackages, Extracting, Done, Error };

struct VersionInstallProgress {
    VersionInstallPhase phase = VersionInstallPhase::Idle;
    double fraction = 0.0;
    std::string errorMessage;
    LaunchTarget target = LaunchTarget::Player; // which app this progress belongs to
};

struct UninstallProgress {
    bool inProgress = false;
    std::string errorMessage; // non-empty iff the last attempt failed
};

// same shape as UninstallProgress, for the Wipe Prefix button.
struct WipePrefixProgress {
    bool inProgress = false;
    std::string errorMessage;
};

struct TerminateProgress {
    bool inProgress = false;
    int signalled = -1;
};

struct UninstallRobloxProgress {
    bool inProgress = false;
    std::string errorMessage;
};

struct AppSnapshot {
    UpdateProgress update;
    UninstallProgress uninstall;
    WipePrefixProgress wipePrefix;
    UninstallRobloxProgress uninstallRoblox;
    TerminateProgress terminate;
    Tab activeTab = Tab::Start;
    Settings settings;
    std::string containerWarning;
    std::optional<std::string> updateAvailableVersion;
    bool internalBuild = false;
    std::vector<ComponentChange> updateChanges;
    bool flatpakBundleBehindRelease = false;
    bool updateAwaitingRestart = false;
    bool updateNeedsExternalAction = false;

    std::optional<unsigned long long> clientCacheBytes;
    std::string clientCacheError;

    VersionsManifest versions;
    VersionInstallProgress versionInstall;

    PrefixSessions sessions;
    std::vector<Session> sessionList;
    bool stoppingPlayer = false;
    bool stoppingStudio = false;
    bool launchPending = false;
    LaunchTarget launchPendingTarget = LaunchTarget::Player;
};

class App {
public:
    App(std::string installDir, std::string launcherExePath);
    ~App();

    const std::string& installDir() const { return installDir_; }

    void startUpdateCheck();

    bool waitForUpdateCheck(std::chrono::milliseconds timeout);

    bool needsInstallerHandoff() const;
    std::string installerHandoffPath() const;

    std::string releaseHandoffPath() const;

    void setActiveTab(Tab tab);
    void showSession(int pid);
    int takeSessionToShow();

    void requestLaunch(LaunchTarget target);
    bool shouldQuit() const;

    void requestUninstall();
    bool needsUninstallHandoff() const;

    // measured off the census, which cannot afford it.
    void requestClientCacheSize();
    void requestClearClientCache();

    void requestWipePrefix();
    void requestUninstallRoblox();

    void requestStopSessions(LaunchTarget target);

    void requestStopSession(int pid);

    void requestTerminateProcesses();

    bool openRegistryEditor();

    std::string mcpGatewayPath() const;

    AppSnapshot snapshot() const;

    void updateSettings(Settings settings);

    void requestUpdateNow();


    void dismissUpdateNotification();

    void requestInstallVersion(LaunchTarget target, VersionSelectMode mode, const std::string& channel,
                                const std::string& manualHash = "");
    void requestDeleteVersion(LaunchTarget target, const std::string& hash);

private:
    void updateCheckThreadMain();
    void updateApplyThreadMain();
    bool prepareInstallerHandoff(const ReleaseFile& release, const std::string& releaseJson);
    void uninstallThreadMain();
    void wipePrefixThreadMain();
    void uninstallRobloxThreadMain();
    void recordEndedSessions(const std::vector<Session>& previous,
                             const std::vector<Session>& merged);
    void sessionPollThreadMain();
    void refreshVersionsIfChanged();
    void stopSessionsThreadMain(LaunchTarget target);
    void stopOneSessionThreadMain(int pid, LaunchTarget target);
    void resolveSessionLogs(std::vector<Session>& sessions);
    void terminateThreadMain();
    void versionInstallThreadMain(LaunchTarget target, VersionSelectMode mode, std::string channel,
                                   std::string manualHash);
    void applyEnvVars(const Settings& settings);

    std::string installDir_;
    std::string launcherExePath_;

    mutable std::mutex mutex_;
    AppSnapshot snapshot_;
    std::atomic<bool> needsInstallerHandoff_{false};
    std::atomic<bool> needsUninstallHandoff_{false};
    std::atomic<bool> shouldQuit_{false};
    std::string installerHandoffPath_;
    std::string releaseHandoffPath_;
    ReleaseFile pendingRelease_;
    std::string pendingReleaseJson_;
    std::atomic<bool> updateApplyStarted_{false};
    std::atomic<bool> updateCancel_{false};
    std::atomic<bool> uninstallCancel_{false};
    std::atomic<bool> versionInstallCancel_{false};
    std::atomic<bool> sessionPollStop_{false};
    std::atomic<bool> stopOneBusy_{false};
    std::atomic<bool> showSessionWhenItStarts_{false};
    int sessionToShow_ = 0;
    std::atomic<long long> launchRequestedAt_{0};
    std::atomic<int> launchRequestedTarget_{0};
    std::atomic<bool> stopPlayerBusy_{false};
    std::atomic<bool> stopStudioBusy_{false};
    std::atomic<bool> terminateBusy_{false};

    std::atomic<bool> clientCacheBusy_{false};
    std::thread clientCacheThread_;

    std::thread sessionPollThread_;
    std::thread stopOneThread_;
    std::vector<int> stoppedByUs_;
    std::thread stopPlayerThread_;
    std::thread stopStudioThread_;
    std::thread terminateThread_;
    std::thread updateThread_;
    std::thread updateApplyThread_;
    std::thread uninstallThread_;
    std::thread versionInstallThread_;
    std::thread wipePrefixThread_;
    std::thread uninstallRobloxThread_;
};

} // namespace tuxblox
