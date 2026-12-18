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

#include "flag_startup.h"
#include "mac_client.h"
#include "i18n.h"
#include "release_stamp.h"
#include "packaged_form.h"
#include "version.h"
#include <cstdlib>
#include "roblox_log_capture.h"
#include "process_launcher.h"
#include "client_cache.h"
#include "session_history.h"
#include "session_log_match.h"
#include "child_environment.h"
#include "prefix_user.h"
#include "root_guard.h"
#include "checksum.h"
#include "container_env.h"
#include "downloader.h"
#include "install_concurrency.h"
#include "manifest.h"
#include "prefix_session.h"
#include "roblox_deploy.h"
#include "roblox_config.h"
#include "tar_extract.h"
#include "update_decision.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace tuxblox {

namespace fs = std::filesystem;

namespace {
#ifdef TUXBLOX_TEST_SETUP_URL
const char* setupBaseUrl() {
    const char* override = std::getenv("TUXBLOX_SETUP_URL");
    return (override && *override) ? override : releasesBaseUrl().c_str();
}
#else
const char* setupBaseUrl() { return releasesBaseUrl().c_str(); }
#endif

} // namespace

App::App(std::string installDir, std::string launcherExePath)
    : installDir_(std::move(installDir)),
      launcherExePath_(std::move(launcherExePath)) {
    snapshot_.settings = loadSettings(installDir_);
    snapshot_.versions = loadInstalledVersions(installDir_);
    applyEnvVars(snapshot_.settings);

    if (isInsideDistrobox() && !std::filesystem::exists("/dev/dri")) {
        snapshot_.containerWarning =
            i18n::tr("Running inside a Distrobox container without GPU passthrough -- "
                     "Roblox will likely fail to render. Recreate the container with "
                     "GPU access, e.g. `distrobox create --nvidia ...` or "
                     "`--additional-flags \"--device /dev/dri\"`.");
    }

    snapshot_.sessions = installSessions(installDir_);
    sessionPollThread_ = std::thread(&App::sessionPollThreadMain, this);
}

App::~App() {
    updateCancel_.store(true);
    uninstallCancel_.store(true);
    versionInstallCancel_.store(true);
    sessionPollStop_.store(true);
    if (clientCacheThread_.joinable()) clientCacheThread_.join();
    if (sessionPollThread_.joinable()) sessionPollThread_.join();
    if (stopOneThread_.joinable()) stopOneThread_.join();
    if (stopPlayerThread_.joinable()) stopPlayerThread_.join();
    if (stopStudioThread_.joinable()) stopStudioThread_.join();
    if (terminateThread_.joinable()) terminateThread_.join();
    if (updateThread_.joinable()) updateThread_.join();
    if (updateApplyThread_.joinable()) updateApplyThread_.join();
    if (uninstallThread_.joinable()) uninstallThread_.join();
    if (wipePrefixThread_.joinable()) wipePrefixThread_.join();
    if (uninstallRobloxThread_.joinable()) uninstallRobloxThread_.join();
    if (versionInstallThread_.joinable()) versionInstallThread_.join();
}

void App::startUpdateCheck() {
    if (updateThread_.joinable()) return; // already started -- safe to call once
    updateThread_ = std::thread(&App::updateCheckThreadMain, this);
}

bool App::waitForUpdateCheck(std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        if (needsInstallerHandoff_.load()) return true;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const UpdatePhase phase = snapshot_.update.phase;
            if (phase == UpdatePhase::UpToDate || phase == UpdatePhase::Error) return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

bool App::needsInstallerHandoff() const {
    return needsInstallerHandoff_.load();
}

bool App::needsUninstallHandoff() const {
    return needsUninstallHandoff_.load();
}

bool App::shouldQuit() const {
    return shouldQuit_.load();
}

std::string App::installerHandoffPath() const {
    return installerHandoffPath_;
}

LaunchFollowUp launchFollowUp(bool minimizeToBackground, bool startedFromTheWindow) {
    if (!startedFromTheWindow || minimizeToBackground) return LaunchFollowUp::CloseWindow;
    return LaunchFollowUp::ShowSessions;
}

void App::setActiveTab(Tab tab) {
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_.activeTab = tab;
}

void App::showSession(int pid) {
    std::lock_guard<std::mutex> lock(mutex_);
    sessionToShow_ = pid;
    snapshot_.activeTab = Tab::Sessions;
}

int App::takeSessionToShow() {
    std::lock_guard<std::mutex> lock(mutex_);
    const int pid = sessionToShow_;
    sessionToShow_ = 0;
    return pid;
}

void App::requestLaunch(LaunchTarget target) {
    if (shouldQuit_.load()) return; // already spawned one -- ignore further clicks

    bool closeWindow;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closeWindow = launchFollowUp(snapshot_.settings.minimizeToBackground, true) ==
                      LaunchFollowUp::CloseWindow;
        if (!closeWindow) {
            snapshot_.launchPending = true;
            snapshot_.launchPendingTarget = target;
            showSessionWhenItStarts_.store(true);
            launchRequestedAt_.store(static_cast<long long>(std::time(nullptr)));
            launchRequestedTarget_.store(static_cast<int>(target));
        }
    }

    const char* targetArg = (target == LaunchTarget::Player) ? "player" : "studio";
    std::vector<char*> argv = {const_cast<char*>(launcherExePath_.c_str()), const_cast<char*>("--watch-launch"),
                               const_cast<char*>(targetArg)};
    if (allowRoot()) argv.push_back(const_cast<char*>("--allow-root"));
    argv.push_back(nullptr);
    ChildEnvironment environment;

    pid_t pid = fork();
    if (pid < 0) return; // fork failed -- nothing else to do, stay open
    if (pid == 0) {
        pid_t inner = fork();
        if (inner == 0) {
            setsid();
            execve(launcherExePath_.c_str(), argv.data(), environment.envp());
            _exit(127); // only reached if execve itself failed
        }
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0); // reap the immediate child; it exits almost instantly

    if (closeWindow) shouldQuit_.store(true);
}

bool App::openRegistryEditor() {
    return launchRegistryEditor(installDir_);
}

std::string App::mcpGatewayPath() const {
    std::error_code ignored;
    // An AppImage exports the gateway to the native install's folder, because an editor outside the
    // image has to be able to run it and the image's own mount does not outlive the session.
    if (packagedForm() == PackagedForm::AppImage) {
        const char* home = std::getenv("HOME");
        if (home != nullptr && home[0] != '\0') {
            const std::string exported = std::string(home) + "/.tuxblox/studio-mcp";
            if (fs::exists(exported, ignored)) return exported;
        }
    }
    const std::string path = installDir_ + "/studio-mcp";
    return fs::exists(path, ignored) ? path : std::string();
}

void App::requestTerminateProcesses() {
    if (terminateBusy_.exchange(true)) return; // already running -- ignore repeat clicks
    if (terminateThread_.joinable()) terminateThread_.join(); // an earlier run has finished -- reclaim it before reusing the slot
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.terminate.inProgress = true;
        snapshot_.terminate.signalled = -1;
    }
    terminateThread_ = std::thread(&App::terminateThreadMain, this);
}

void App::terminateThreadMain() {
    const int sessions = stopPrefixSessions(installDir_, LaunchTarget::Player) +
                          stopPrefixSessions(installDir_, LaunchTarget::Studio);
    const int signalled = sessions + terminatePrefixProcesses(installDir_ + "/runtime/pfx") +
                          terminateRosemaryProcesses(installDir_ + "/runtime/prefix");

    PrefixSessions sessionsLeft = installSessions(installDir_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.terminate.inProgress = false;
        snapshot_.terminate.signalled = signalled;
        snapshot_.sessions = sessionsLeft;
    }
    terminateBusy_.store(false);
}

void App::requestUninstall() {
    if (uninstallThread_.joinable()) return; // already in progress -- ignore repeat clicks
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.uninstall.inProgress = true;
        snapshot_.uninstall.errorMessage.clear();
    }
    uninstallThread_ = std::thread(&App::uninstallThreadMain, this);
}

void App::uninstallThreadMain() {
    std::string channel;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        channel = snapshot_.settings.channel;
    }

    auto fail = [&](const std::string& message) {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.uninstall.inProgress = false;
        snapshot_.uninstall.errorMessage = message;
    };

    std::optional<std::string> latestRelease;
    try {
        latestRelease = fetchLatestRelease(setupBaseUrl(), channel, &uninstallCancel_);
    } catch (const std::exception& e) {
        fail(i18n::trf("Couldn't reach tuxblox.net to prepare the uninstaller: {0}", {e.what()}));
        return;
    }
    if (!latestRelease.has_value()) {
        fail(i18n::tr("No published release found for the current channel -- can't fetch an uninstaller."));
        return;
    }

    ReleaseFile release;
    try {
        release = parseReleaseFile(fetchManifestJson(
            releaseFileUrl(setupBaseUrl(), channel, *latestRelease), &uninstallCancel_));
    } catch (const std::exception& e) {
        fail(i18n::trf("Couldn't fetch the release: {0}", {e.what()}));
        return;
    }

    EnsureInstallerResult ensured =
        ensureInstallerBinary(release, setupBaseUrl(), installDir_, &uninstallCancel_, nullptr);
    if (!ensured.ok) {
        fail(ensured.errorMessage.empty() ? i18n::tr("Failed to prepare the uninstaller.") : ensured.errorMessage);
        return;
    }

    installerHandoffPath_ = ensured.installerPath; // see its declaration comment on write-before-flag ordering
    needsUninstallHandoff_.store(true);
}

void App::requestClientCacheSize() {
    if (clientCacheBusy_.exchange(true)) return;
    if (clientCacheThread_.joinable()) clientCacheThread_.join();
    clientCacheThread_ = std::thread([this] {
        unsigned long long bytes = 0;
        for (const std::string& path : clientCachePaths(installDir_)) {
            if (clientCacheExists(path)) bytes += measureClientCache(path);
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot_.clientCacheBytes = bytes;
        }
        clientCacheBusy_.store(false);
    });
}

void App::requestClearClientCache() {
    if (clientCacheBusy_.exchange(true)) return;
    if (clientCacheThread_.joinable()) clientCacheThread_.join();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.clientCacheBytes.reset();
    }
    clientCacheThread_ = std::thread([this] {
        bool cleared = clearRobloxScratch(robloxScratchPath());
        unsigned long long bytes = 0;
        for (const std::string& path : clientCachePaths(installDir_)) {
            if (!clientCacheExists(path)) continue;
            cleared = clearClientCache(path) && cleared;
            bytes += measureClientCache(path);
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot_.clientCacheBytes = bytes;
            snapshot_.clientCacheError =
                cleared ? std::string() : i18n::tr("The cache could not be cleared. Close Roblox and try again.");
        }
        clientCacheBusy_.store(false);
    });
}

void App::requestWipePrefix() {
    if (wipePrefixThread_.joinable()) return; // already in progress -- ignore repeat clicks
    {
        std::lock_guard<std::mutex> lock(mutex_);
        VersionInstallPhase installPhase = snapshot_.versionInstall.phase;
        bool installRunning = installPhase != VersionInstallPhase::Idle &&
                               installPhase != VersionInstallPhase::Done &&
                               installPhase != VersionInstallPhase::Error;
        if (installRunning) return;
        snapshot_.wipePrefix.inProgress = true;
        snapshot_.wipePrefix.errorMessage.clear();
    }
    wipePrefixThread_ = std::thread(&App::wipePrefixThreadMain, this);
}

void App::wipePrefixThreadMain() {
    namespace fs = std::filesystem;
    const std::string runtimeDir = installDir_ + "/runtime";

    std::string error;
    std::error_code ec;
    if (fs::exists(runtimeDir, ec) && !ec) {
        for (const auto& entry : fs::directory_iterator(runtimeDir, ec)) {
            if (ec) break;
            std::error_code removeEc;
            fs::remove_all(entry.path(), removeEc); // best-effort per entry
            if (removeEc && error.empty()) {
                error = i18n::trf("Failed to remove {0}: {1}", {entry.path().string(), removeEc.message()});
            }
        }
    }
    if (ec && error.empty()) {
        error = i18n::trf("Failed to read {0}: {1}", {runtimeDir, ec.message()});
    }

    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_.wipePrefix.inProgress = false;
    snapshot_.wipePrefix.errorMessage = error;
    snapshot_.versions = loadInstalledVersions(installDir_);
}

void App::requestUninstallRoblox() {
    if (uninstallRobloxThread_.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const VersionInstallPhase phase = snapshot_.versionInstall.phase;
        if (phase != VersionInstallPhase::Idle && phase != VersionInstallPhase::Done &&
            phase != VersionInstallPhase::Error) {
            return;
        }
        if (snapshot_.wipePrefix.inProgress) return;
        snapshot_.uninstallRoblox.inProgress = true;
        snapshot_.uninstallRoblox.errorMessage.clear();
    }
    uninstallRobloxThread_ = std::thread(&App::uninstallRobloxThreadMain, this);
}

void App::uninstallRobloxThreadMain() {
    namespace fs = std::filesystem;
    std::string error;

    auto clear = [&error](const std::string& dir) {
        std::error_code ec;
        if (!fs::exists(dir, ec) || ec) return;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            std::error_code removeEc;
            fs::remove_all(entry.path(), removeEc);
            if (removeEc && error.empty()) {
                error = i18n::trf("Failed to remove {0}: {1}",
                                  {entry.path().string(), removeEc.message()});
            }
        }
    };

    for (const LaunchTarget target : {LaunchTarget::Player, LaunchTarget::Studio}) {
        if (macclient::servesTarget(target)) macclient::removeBuild(installDir_, "", target);
    }
    clear(prefixVersionsDir(installDir_));

    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_.uninstallRoblox.inProgress = false;
    snapshot_.uninstallRoblox.errorMessage = error;
    snapshot_.versions = loadInstalledVersions(installDir_);
}

// once per session: ended entries persist all run.
void App::recordEndedSessions(const std::vector<Session>& previous,
                              const std::vector<Session>& merged) {
    for (const Session& session : merged) {
        if (session.running || session.endedAt == 0) continue;
        const bool wasRunning = std::any_of(previous.begin(), previous.end(),
            [&session](const Session& old) {
                return old.pid == session.pid && old.startedAt == session.startedAt && old.running;
            });
        if (!wasRunning) continue;
        // an unread start time would persist as a 1970 session.
        if (session.startedAt <= 0 || session.endedAt <= session.startedAt) continue;
        appendSessionHistory(installDir_,
                             {session.target, session.startedAt, session.endedAt, session.endedReason});
    }
}

void App::sessionPollThreadMain() {
    while (!sessionPollStop_.load()) {
        const int period = showSessionWhenItStarts_.load() ? 100 : 1000;
        for (int waited = 0; waited < period && !sessionPollStop_.load(); waited += 100) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (sessionPollStop_.load()) return;

        PrefixSessions sessions = installSessions(installDir_);
        std::vector<Session> live = allLiveSessionsIn("/proc", installDir_);

        std::vector<Session> previous;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            previous = snapshot_.sessionList;
        }
        std::vector<Session> merged = mergeSessions(previous, live);
        resolveSessionLogs(merged);
        recordEndedSessions(previous, merged);

        const LaunchTarget pendingTarget = static_cast<LaunchTarget>(launchRequestedTarget_.load());
        const int arrived = arrivedSession(previous, live, pendingTarget);
        const long long waited = static_cast<long long>(std::time(nullptr)) - launchRequestedAt_.load();
        const bool wanted = showSessionWhenItStarts_.load();

        bool settled = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const bool haveBuild = pendingTarget == LaunchTarget::Player
                                       ? !snapshot_.versions.player.activeHash.empty()
                                       : !snapshot_.versions.studio.activeHash.empty();
            settled = wanted && (arrived != 0 || waited > (haveBuild ? 60 : 900));

            snapshot_.sessions = sessions;
            snapshot_.sessionList = merged;
            if (settled) snapshot_.launchPending = false;
            // the tab stays where it was: starting Roblox is not a reason to move it
            if (wanted && arrived != 0) sessionToShow_ = arrived;
            if (sessions.player == 0) snapshot_.stoppingPlayer = false;
            if (sessions.studio == 0) snapshot_.stoppingStudio = false;
        }
        if (settled) showSessionWhenItStarts_.store(false);
        refreshVersionsIfChanged();
    }
}

void App::refreshVersionsIfChanged() {
    auto installedHashes = [this](LaunchTarget target) {
        std::vector<std::string> hashes;
        if (macclient::servesTarget(target)) {
            macclient::Build build;
            if (macclient::installedBuild(installDir_, build, target)) hashes.push_back(build.upload);
        } else {
            hashes = scanPrefixVersions(installDir_, target);
        }
        std::sort(hashes.begin(), hashes.end());
        return hashes;
    };

    const std::vector<std::string> player = installedHashes(LaunchTarget::Player);
    const std::vector<std::string> studio = installedHashes(LaunchTarget::Studio);

    auto hashesOf = [](const AppVersions& versions) {
        std::vector<std::string> out;
        for (const InstalledVersion& version : versions.installed) out.push_back(version.hash);
        std::sort(out.begin(), out.end());
        return out;
    };

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (hashesOf(snapshot_.versions.player) == player &&
            hashesOf(snapshot_.versions.studio) == studio) {
            return;
        }
    }

    VersionsManifest fresh = loadInstalledVersions(installDir_);
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_.versions = fresh;
}

void App::requestStopSessions(LaunchTarget target) {
    const bool player = target == LaunchTarget::Player;
    std::atomic<bool>& busy = player ? stopPlayerBusy_ : stopStudioBusy_;
    if (busy.exchange(true)) return; // a stop for this app is already running
    std::thread& thread = player ? stopPlayerThread_ : stopStudioThread_;
    if (thread.joinable()) thread.join(); // an earlier stop has finished -- reclaim it before reusing the slot
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (player) {
            snapshot_.stoppingPlayer = true;
        } else {
            snapshot_.stoppingStudio = true;
        }
    }
    thread = std::thread(&App::stopSessionsThreadMain, this, target);
}

namespace {

std::vector<LogCandidate> logCandidatesIn(const std::string& dir, bool fromNameOnly) {
    std::vector<LogCandidate> candidates;
    std::error_code error;
    std::filesystem::directory_iterator entries(dir, error);
    if (error) return candidates;

    for (const std::filesystem::directory_entry& entry : entries) {
        const std::string name = entry.path().filename().string();
        LogCandidate candidate;
        if (name.find("_Player_") != std::string::npos || name.rfind("Player-", 0) == 0) {
            candidate.target = LaunchTarget::Player;
        } else if (name.find("_Studio_") != std::string::npos || name.rfind("Studio-", 0) == 0) {
            candidate.target = LaunchTarget::Studio;
        } else {
            continue;
        }
        candidate.path = entry.path().string();
        candidate.startedAt = robloxLogStartTime(name);
        if (candidate.startedAt == 0 && !fromNameOnly) {
            struct stat status {};
            if (::stat(entry.path().c_str(), &status) == 0) candidate.startedAt = status.st_mtime;
        }
        if (candidate.startedAt == 0) continue;
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

std::string announcedRobloxLog(const std::string& capturedLogPath, const std::string& logsDir) {
    for (const std::string& name : announcedLogFileNames(capturedLogPath)) {
        if (isCrashHandlerLog(name)) continue;
        const std::string path = logsDir + "/" + name;
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error)) return path;
    }
    return "";
}

} // namespace

void App::resolveSessionLogs(std::vector<Session>& sessions) {
    const bool wantCaptured = std::any_of(sessions.begin(), sessions.end(),
                                          [](const Session& s) { return s.capturedLogPath.empty(); });
    auto anyRobloxMissing = [&sessions] {
        return std::any_of(sessions.begin(), sessions.end(),
                           [](const Session& s) { return s.robloxLogPath.empty(); });
    };

    if (wantCaptured) {
        const std::vector<std::string> matched =
            matchCapturedLogs(logCandidatesIn(installDir_ + "/logs", false), sessions);
        for (size_t i = 0; i < sessions.size(); ++i) {
            if (sessions[i].capturedLogPath.empty()) sessions[i].capturedLogPath = matched[i];
        }
    }

    if (anyRobloxMissing()) {
        const std::string logsDir = robloxLogsDir(installDir_);
        for (Session& session : sessions) {
            if (!session.robloxLogPath.empty()) continue;
            session.robloxLogPath = announcedRobloxLog(session.capturedLogPath, logsDir);
        }
        if (anyRobloxMissing()) {
            const std::vector<std::string> matched =
                matchSessionLogs(logCandidatesIn(logsDir, true), sessions);
            for (size_t i = 0; i < sessions.size(); ++i) {
                if (sessions[i].robloxLogPath.empty()) sessions[i].robloxLogPath = matched[i];
            }
        }
    }

    std::vector<int> stopped;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped = stoppedByUs_;
    }
    for (Session& session : sessions) {
        if (session.running || session.exitDescribed) continue;
        const bool weStoppedIt = std::find(stopped.begin(), stopped.end(), session.pid) != stopped.end();
        std::optional<int> marker;
        if (!session.capturedLogPath.empty()) marker = findRealExitCodeInLog(session.capturedLogPath);
        session.endedReason = describeExit(weStoppedIt, marker);
        session.exitDescribed = true;
    }
}

void App::requestStopSession(int pid) {
    LaunchTarget target = LaunchTarget::Studio;
    bool known = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const Session& session : snapshot_.sessionList) {
            if (session.pid != pid || !session.running) continue;
            target = session.target;
            known = true;
            break;
        }
    }
    if (!known) return;

    bool idle = false;
    if (!stopOneBusy_.compare_exchange_strong(idle, true)) return;
    if (stopOneThread_.joinable()) stopOneThread_.join();
    stopOneThread_ = std::thread(&App::stopOneSessionThreadMain, this, pid, target);
}

void App::stopOneSessionThreadMain(int pid, LaunchTarget target) {
    if (stopPrefixSession(installDir_, target, pid)) {
        std::lock_guard<std::mutex> lock(mutex_);
        stoppedByUs_.push_back(pid);
    } else {
        fprintf(stderr, "TuxBlox: could not work out what is running session %d, so it was left alone\n", pid);
    }
    stopOneBusy_.store(false);
}

void App::stopSessionsThreadMain(LaunchTarget target) {
    stopPrefixSessions(installDir_, target);

    PrefixSessions sessions = installSessions(installDir_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.sessions = sessions;
        if (target == LaunchTarget::Player) {
            snapshot_.stoppingPlayer = false;
        } else {
            snapshot_.stoppingStudio = false;
        }
    }
    (target == LaunchTarget::Player ? stopPlayerBusy_ : stopStudioBusy_).store(false);
}

AppSnapshot App::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

void App::updateSettings(Settings settings) {
    saveSettings(installDir_, settings);
    bool envChanged;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        envChanged = snapshot_.settings.envVars != settings.envVars;
        snapshot_.settings = settings;
    }
    if (envChanged) {
        applyEnvVars(settings);
    }
}

void App::requestUpdateNow() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!snapshot_.updateAvailableVersion.has_value()) return;
    }
    if (updateApplyStarted_.exchange(true)) return; // already fetching -- ignore repeat clicks
    if (updateApplyThread_.joinable()) updateApplyThread_.join();
    updateApplyThread_ = std::thread(&App::updateApplyThreadMain, this);
}

void App::updateApplyThreadMain() {
    ReleaseFile release;
    std::string releaseJson;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        release = pendingRelease_;
        releaseJson = pendingReleaseJson_;
    }
    if (!prepareInstallerHandoff(release, releaseJson)) {
        updateApplyStarted_.store(false);
        return;
    }
    needsInstallerHandoff_.store(true);
}

std::string App::releaseHandoffPath() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return releaseHandoffPath_;
}

bool App::prepareInstallerHandoff(const ReleaseFile& release, const std::string& releaseJson) {
    EnsureInstallerResult ensured = ensureInstallerBinary(release, setupBaseUrl(), installDir_, &updateCancel_,
        [this](UpdateProgress p) {
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot_.update = p;
        });
    if (!ensured.ok) return false;

    const std::string problem = writeReleaseHandoff(installDir_, releaseJson);
    if (!problem.empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.update = {UpdatePhase::Error, 0.0,
                            i18n::trf("Could not prepare the update: {0}.", {problem})};
        return false;
    }
    const std::string handoff = installDir_ + "/.release-incoming.json";
    {
        std::lock_guard<std::mutex> lock(mutex_);
        releaseHandoffPath_ = handoff;
    }

    installerHandoffPath_ = ensured.installerPath; // see its declaration comment on write-before-flag ordering
    return true;
}

void App::dismissUpdateNotification() {
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_.updateAvailableVersion.reset();
}

void App::applyEnvVars(const Settings& settings) {
    for (const auto& kv : exportedEnvPairs(settings)) {
        auto pos = kv.find('=');
        setenv(kv.substr(0, pos).c_str(), kv.substr(pos + 1).c_str(), 1);
    }
}

void App::updateCheckThreadMain() {
    std::string channel;
    bool autoUpdate;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        channel = snapshot_.settings.channel;
        autoUpdate = snapshot_.settings.autoUpdate;
    }

    auto report = [&](UpdateProgress p) {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.update = p;
    };

    report({UpdatePhase::CheckingManifest, 0.0});

    std::optional<std::string> namedRelease;
    std::string releaseChannel = channel;
    try {
        namedRelease = fetchLatestRelease(setupBaseUrl(), channel, &updateCancel_);
    } catch (const std::exception& e) {
        report({UpdatePhase::Error, 0.0, i18n::trf("Could not check for updates: {0}", {e.what()})});
        return;
    }

    if (launcherFlags().followPromotedBuild) {
        for (const std::string& above : channelsAbove(channel)) {
            std::optional<std::string> promoted;
            try {
                promoted = fetchLatestRelease(setupBaseUrl(), above, &updateCancel_);
            } catch (const std::exception&) {
                continue;
            }
            if (!promoted.has_value()) continue;
            if (namedRelease.has_value() && compareReleases(*promoted, *namedRelease) <= 0) continue;
            namedRelease = promoted;
            releaseChannel = above;
        }
        if (releaseChannel != channel) {
            fprintf(stderr, "TuxBlox: %s is published on %s and is ahead of %s, so this install "
                            "is taking it; the channel it follows is still %s\n",
                    namedRelease->c_str(), releaseChannel.c_str(), channel.c_str(), channel.c_str());
        }
    }
    if (!namedRelease.has_value()) {
        report({UpdatePhase::UpToDate, 1.0});
        return;
    }

    if (!launcherFlags().updater) {
        fprintf(stderr, "TuxBlox: not checking for updates; tuxbloxDisableUpdater is set\n");
        report({UpdatePhase::UpToDate, 1.0});
        return;
    }

    auto result = runUpdateCheck(setupBaseUrl(), releaseChannel, *namedRelease,
        [&](UpdateProgress p) { report(p); },
        &updateCancel_, installDir_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.internalBuild = result.internal;
    }
    if (result.needsHandoff) {
        const bool bundleBehind = isFlatpak() && flatpakBundleBehind(result.release, installDir_);
        // A Flatpak carries every component, so there is nothing for it to fetch and nothing to
        // hand over to: it only reports that flatpak has a newer bundle.
        if (isFlatpak() && !bundleBehind) {
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot_.update = {UpdatePhase::UpToDate, 1.0};
            return;
        }
        if (packagedForm() == PackagedForm::AppImage && (autoUpdate || result.forced)) {
            const ReplaceAppImageResult replaced = replaceRunningAppImage(
                result.release, setupBaseUrl(), &updateCancel_,
                [&](UpdateProgress p) { report(p); });
            if (replaced.ok) {
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_.updateAwaitingRestart = true;
                snapshot_.update = {UpdatePhase::UpToDate, 1.0};
                return;
            }
            if (!replaced.unwritable) return; // reported already, or cancelled
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot_.updateAvailableVersion = *namedRelease;
            snapshot_.updateChanges = result.changes;
            snapshot_.updateNeedsExternalAction = true;
            snapshot_.update = {UpdatePhase::UpToDate, 1.0};
            return;
        }
        if (!isPackaged() && (autoUpdate || result.forced)) {
            if (!prepareInstallerHandoff(result.release, result.releaseJson)) return;
            needsInstallerHandoff_.store(true);
        } else if (bundleBehind && result.release.components.count("flatpak") == 0) {
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot_.update = {UpdatePhase::UpToDate, 1.0};
        } else {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!isPackaged()) {
                pendingRelease_ = result.release;
                pendingReleaseJson_ = result.releaseJson;
            }
            snapshot_.updateAvailableVersion = *namedRelease;
            snapshot_.updateChanges = result.changes;
            snapshot_.flatpakBundleBehindRelease = bundleBehind;
            snapshot_.updateNeedsExternalAction = isPackaged();
            snapshot_.update = {UpdatePhase::UpToDate, 1.0};
        }
    }
}

void App::requestInstallVersion(LaunchTarget target, VersionSelectMode mode, const std::string& channel,
                                 const std::string& manualHash) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        VersionInstallPhase phase = snapshot_.versionInstall.phase;
        bool stillRunning = phase != VersionInstallPhase::Idle && phase != VersionInstallPhase::Done &&
                             phase != VersionInstallPhase::Error;
        if (stillRunning) return; // genuinely in progress -- ignore repeat clicks
        if (snapshot_.wipePrefix.inProgress) return;
        snapshot_.versionInstall = VersionInstallProgress{VersionInstallPhase::ResolvingVersion, 0.0, "", target};
    }
    if (versionInstallThread_.joinable()) versionInstallThread_.join();
    versionInstallCancel_.store(false);
    versionInstallThread_ = std::thread(&App::versionInstallThreadMain, this, target, mode, channel, manualHash);
}

void App::versionInstallThreadMain(LaunchTarget target, VersionSelectMode mode, std::string channel,
                                    std::string manualHash) {
    auto report = [&](VersionInstallProgress p) {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.versionInstall = p;
    };
    auto fail = [&](const std::string& message) {
        report({VersionInstallPhase::Error, 0.0, message, target});
    };

    channel = normalizeChannel(channel);

    if (macclient::servesTarget(target)) {
        report({VersionInstallPhase::ResolvingVersion, 0.05, "", target});
        const macclient::EnsureResult installed = macclient::ensureCurrent(
            installDir_, channel,
            [&](uint64_t got, uint64_t total) {
                if (!total) return;
                const bool complete = got >= total;
                report({complete ? VersionInstallPhase::Extracting
                                 : VersionInstallPhase::DownloadingPackages,
                        0.1 + 0.8 * static_cast<double>(got) / static_cast<double>(total), "",
                        target});
            },
            target, true, &versionInstallCancel_);

        if (!installed.ok) {
            if (!versionInstallCancel_)
                fail(i18n::trf("Couldn't install the Roblox client: {0}", {installed.error}));
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot_.versions = loadInstalledVersions(installDir_);
        }
        report({VersionInstallPhase::Done, 1.0, "", target});
        return;
    }

    const char* binaryType = robloxBinaryType(target);

    std::string hash;
    std::vector<std::string> channelsToTry{channel};
    try {
        if (mode == VersionSelectMode::ManualHash) {
            hash = manualHash;
        } else if (mode == VersionSelectMode::Latest) {
            hash = parseClientVersionHash(fetchClientVersionJson(binaryType, channel, &versionInstallCancel_));
        } else if (mode == VersionSelectMode::Next) {
            const std::string released = robloxDefaultChannel();
            std::string pending;
            try {
                pending = fetchClientVersionJson(binaryType, robloxPendingChannel(), &versionInstallCancel_);
            } catch (const std::exception& e) {
                if (isNotAuthorized(e.what())) {
                    fail(i18n::tr("Roblox has no upcoming version right now. There is nothing newer "
                                  "than the current release to install yet."));
                    return;
                }
                throw;
            }
            const std::string pendingVersion = parseClientVersionNumber(pending);
            const std::string liveVersion = parseClientVersionNumber(
                fetchClientVersionJson(binaryType, released, &versionInstallCancel_));
            const PendingBuild standing = comparePendingToLive(pendingVersion, liveVersion);
            if (standing == PendingBuild::SameAsLive) {
                channel = released;
            }
            if (standing == PendingBuild::OlderThanLive) {
                fail(i18n::tr("Roblox is not offering a newer version than the current release right "
                              "now, so there is nothing to install."));
                return;
            }
            hash = parseClientVersionHash(pending);
            if (standing == PendingBuild::Newer) channelsToTry = pendingChannelsInOrder();
        } else { // Previous
            channel = robloxDefaultChannel();
            channelsToTry = {channel};
            std::string body;
            try {
                body = fetchText(configPreviousUrl(channel, binaryType), &versionInstallCancel_);
            } catch (const std::exception& e) {
                if (isNotFound(e.what())) {
                    fail(i18n::tr("TuxBlox hasn't recorded an earlier version of this app yet. It notes "
                                  "each new Roblox version as it is released, so this will work once "
                                  "Roblox releases its next one."));
                    return;
                }
                fail(i18n::trf("Couldn't reach TuxBlox's version list, so there is no earlier version "
                               "to install right now: {0}", {std::string(e.what())}));
                return;
            }
            const std::optional<std::string> previous = parsePreviousHash(body);
            if (!previous.has_value()) {
                fail(i18n::tr("TuxBlox hasn't recorded an earlier version of this app yet. It notes "
                              "each new Roblox version as it is released, so this will work once "
                              "Roblox releases its next one."));
                return;
            }
            hash = *previous;
        }
    } catch (const std::exception& e) {
        const std::string detail = e.what();
        if (isNotAuthorized(detail)) {
            fail(i18n::tr("Roblox does not allow this channel to be looked up, so TuxBlox cannot find its "
                          "latest version. Type an exact version instead, or use the live channel."));
        } else {
            fail(i18n::trf("Couldn't resolve a version: {0}", {detail}));
        }
        return;
    }
    if (hash.empty()) {
        fail(i18n::tr("No version hash to install."));
        return;
    }

    report({VersionInstallPhase::DownloadingManifest, 0.05, "", target});

    std::vector<PackageEntry> packages;
    try {
        static const char* kMirrors[] = {"setup.rbxcdn.com", "setup-aws.rbxcdn.com"};
        std::string manifestText;
        std::string lastError;
        bool ok = false;
        for (const std::string& candidate : channelsToTry) {
            for (const char* mirror : kMirrors) {
                const std::string url = setupCdnUrl(mirror, candidate, hash, "rbxPkgManifest.txt");
                try {
                    manifestText = fetchText(url, &versionInstallCancel_);
                    channel = candidate;
                    ok = true;
                    break;
                } catch (const std::exception& e) {
                    if (!lastError.empty()) lastError += "; ";
                    lastError += std::string(e.what());
                }
            }
            if (ok) break;
        }
        if (!ok) throw std::runtime_error(lastError);
        packages = parsePackageManifest(manifestText);
    } catch (const std::exception& e) {
        fail(i18n::trf("Couldn't fetch the package manifest (this version may have been purged from "
                       "Roblox's CDN): {0}", {e.what()}));
        return;
    }

    const std::string versionDir = robloxDataDir(installDir_) + "/Versions/" + hash;
    const std::string stagingDir = installDir_ + "/RobloxPackageStaging/" + hash;
    std::error_code ec;
    fs::create_directories(stagingDir, ec);

    report({VersionInstallPhase::DownloadingPackages, 0.1, "", target});

    struct PackageWork {
        std::string name;
        std::string md5;
        std::string archivePath;
        std::string destDir;
        uint64_t packedSize = 0;
    };
    std::vector<PackageWork> work;
    uint64_t totalBytes = 0;
    for (const auto& pkg : packages) {
        auto subdir = packageInstallSubdir(pkg.name, target);
        if (!subdir.has_value()) continue;
        work.push_back({pkg.name, pkg.md5, stagingDir + "/" + pkg.name,
                        versionDir + (subdir->empty() ? "" : ("/" + *subdir)), pkg.packedSize});
        totalBytes += pkg.packedSize;
    }
    if (work.empty()) {
        fs::remove_all(stagingDir, ec);
        fail(i18n::tr("Roblox's package list had nothing TuxBlox knows how to install."));
        return;
    }

    std::vector<std::string> workDests;
    workDests.reserve(work.size());
    for (const PackageWork& item : work) workDests.push_back(item.destDir);
    const std::vector<std::string> dests = distinctDestDirs(workDests);
    std::vector<std::mutex> destLocks(dests.size());

    std::vector<std::atomic<uint64_t>> received(work.size());
    for (auto& value : received) value = 0;

    std::atomic<size_t> nextJob{0};
    std::atomic<size_t> extracted{0};
    std::atomic<size_t> downloadersLeft{0};
    std::atomic<bool> stop{false};
    std::mutex failureMutex;
    std::string failure;

    std::mutex queueMutex;
    std::condition_variable queueReady;
    std::deque<size_t> ready;

    double highestFraction = 0.0;
    std::mutex publishMutex;

    auto noteFailure = [&](const std::string& message) {
        {
            std::lock_guard<std::mutex> lock(failureMutex);
            if (failure.empty()) failure = message;
        }
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            stop = true;
        }
        queueReady.notify_all();
    };

    auto publish = [&]() {
        uint64_t done = 0;
        for (const auto& value : received) done += value;
        const size_t unpacked = extracted.load();
        const VersionInstallPhase phase = downloadersLeft.load() == 0 ? VersionInstallPhase::Extracting
                                                                       : VersionInstallPhase::DownloadingPackages;
        double fraction = 0.0;
        {
            std::lock_guard<std::mutex> lock(publishMutex);
            fraction = monotonicInstallFraction(highestFraction, done, totalBytes, unpacked, work.size());
        }
        report({phase, 0.1 + 0.85 * fraction, "", target});
    };

    auto downloadWorker = [&]() {
        static const char* kMirrors[] = {"setup.rbxcdn.com", "setup-aws.rbxcdn.com"};
        for (;;) {
            const size_t index = nextJob++;
            if (index >= work.size() || stop || versionInstallCancel_) break;
            const PackageWork& item = work[index];

            DownloadOutcome outcome{DownloadResult::Failed, "no mirror attempted"};
            for (const char* mirror : kMirrors) {
                outcome = downloadFile(setupCdnUrl(mirror, channel, hash, item.name), item.archivePath,
                    [&](uint64_t now, uint64_t) {
                        received[index] = now;
                        publish();
                    },
                    &versionInstallCancel_);
                if (outcome.result == DownloadResult::Ok) break;
                if (stop || versionInstallCancel_) break;
            }
            if (stop || versionInstallCancel_) break;

            if (outcome.result != DownloadResult::Ok) {
                noteFailure(i18n::trf("Failed to download {0}: {1}", {item.name, outcome.errorMessage}));
                break;
            }
            if (md5File(item.archivePath) != item.md5) {
                noteFailure(i18n::trf("Checksum mismatch for {0} -- refusing to install a corrupted package.", {item.name}));
                break;
            }
            received[index] = item.packedSize;

            {
                std::lock_guard<std::mutex> lock(queueMutex);
                ready.push_back(index);
            }
            queueReady.notify_one();
        }

        {
            std::lock_guard<std::mutex> lock(queueMutex);
            --downloadersLeft;
        }
        queueReady.notify_all();
    };

    auto extractWorker = [&]() {
        for (;;) {
            size_t index = 0;
            {
                std::unique_lock<std::mutex> lock(queueMutex);
                queueReady.wait_until(lock, std::chrono::system_clock::now() + std::chrono::milliseconds(100), [&] {
                    return !ready.empty() || stop || versionInstallCancel_ || downloadersLeft.load() == 0;
                });
                if (stop || versionInstallCancel_) return;
                if (ready.empty() && downloadersLeft.load() != 0) continue;
                if (ready.empty()) {
                    if (downloadersLeft.load() == 0) return;
                    continue;
                }
                index = ready.front();
                ready.pop_front();
            }

            const PackageWork& item = work[index];
            try {
                std::lock_guard<std::mutex> guard(destLocks[destDirIndex(dests, item.destDir)]);
                extractZip(item.archivePath, item.destDir);
            } catch (const std::exception& e) {
                noteFailure(i18n::trf("Failed to extract {0}: {1}", {item.name, e.what()}));
                return;
            }

            std::error_code removeError;
            fs::remove(item.archivePath, removeError);
            ++extracted;
            publish();
        }
    };

    {
        const size_t downloaders = std::min<size_t>(4, work.size());
        const unsigned int cores = std::thread::hardware_concurrency();
        const size_t extractors = std::min<size_t>(cores > 0 ? cores : 1, work.size());
        downloadersLeft = downloaders;

        std::vector<std::thread> pool;
        pool.reserve(downloaders + extractors);
        for (size_t at = 0; at < downloaders; ++at) pool.emplace_back(downloadWorker);
        for (size_t at = 0; at < extractors; ++at) pool.emplace_back(extractWorker);
        for (auto& worker : pool) worker.join();
    }

    if (!failure.empty()) {
        fs::remove_all(versionDir, ec);
        fs::remove_all(stagingDir, ec);
        fail(failure);
        return;
    }
    if (versionInstallCancel_) {
        fs::remove_all(versionDir, ec);
        fs::remove_all(stagingDir, ec);
        fail(i18n::tr("Cancelled."));
        return;
    }
    if (extracted.load() != work.size()) {
        fs::remove_all(versionDir, ec);
        fs::remove_all(stagingDir, ec);
        fail(i18n::tr("Roblox's packages were not all unpacked."));
        return;
    }
    fs::remove_all(stagingDir, ec);

    {
        std::ofstream appSettings(versionDir + "/AppSettings.xml", std::ios::binary);
        if (!appSettings) {
            fs::remove_all(versionDir, ec);
            fail(i18n::trf("Failed to write AppSettings.xml into {0}", {versionDir}));
            return;
        }
        appSettings << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       "<Settings>\n"
                       "\t<ContentFolder>content</ContentFolder>\n"
                       "\t<BaseUrl>http://www.roblox.com</BaseUrl>\n"
                       "</Settings>";
        if (!appSettings) {
            fs::remove_all(versionDir, ec);
            fail(i18n::trf("Failed to write AppSettings.xml into {0}", {versionDir}));
            return;
        }
    }

    {
        static const char* kMirrors[] = {"setup.rbxcdn.com", "setup-aws.rbxcdn.com"};
        const std::string installerName = robloxInstallerName(target);
        report({VersionInstallPhase::DownloadingPackages, 0.96, "", target});

        DownloadOutcome outcome{DownloadResult::Failed, "no mirror attempted"};
        for (const char* mirror : kMirrors) {
            outcome = downloadFile(setupCdnUrl(mirror, channel, hash, installerName),
                                   versionDir + "/" + installerName, [](uint64_t, uint64_t) {},
                                   &versionInstallCancel_);
            if (outcome.result != DownloadResult::Failed) break;
        }
        if (outcome.result != DownloadResult::Ok) {
            fs::remove_all(versionDir, ec);
            fail(outcome.result == DownloadResult::Cancelled
                     ? i18n::tr("Cancelled.")
                     : i18n::trf("Couldn't download {0}, so this version would not be able to "
                                 "update itself: {1}",
                                 {installerName, outcome.errorMessage}));
            return;
        }
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.versions = loadInstalledVersions(installDir_);
    }
    report({VersionInstallPhase::Done, 1.0, "", target});
}

void App::requestDeleteVersion(LaunchTarget target, const std::string& hash) {
    if (macclient::servesTarget(target)) {
        macclient::removeBuild(installDir_, hash, target);
    } else {
        std::error_code ec;
        fs::remove_all(prefixVersionsDir(installDir_) + "/" + hash, ec); // best-effort
    }

    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_.versions = loadInstalledVersions(installDir_);
}

} // namespace tuxblox
