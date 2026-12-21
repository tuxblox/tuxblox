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

#include "prefix_session.h"
#include "mac_client.h"
#include "launch_paths.h"
#include "session_facts.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <csignal>
#include <thread>
#include <unistd.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

const char* const kClientImages[] = {
    "robloxplayerbeta.exe",
    "robloxstudiobeta.exe",
};

const char* const kInstallerImages[] = {
    "robloxplayerinstaller.exe",
    "robloxstudioinstaller.exe",
};

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string readWholeFile(const fs::path& path) {
    try {
        std::ifstream f(path, std::ios::binary);
        if (!f) return "";
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    } catch (const std::exception&) {
        return "";
    }
}

std::string normalizePath(const std::string& p) {
    if (p.empty()) return p;
    std::string s = fs::path(p).lexically_normal().string();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

std::string wineprefixFromEnviron(const std::string& environBlob) {
    return normalizePath(envValueFromEnviron(environBlob, "WINEPREFIX"));
}

bool imageIsPlayer(const std::string& image) { return image == kClientImages[0]; }

bool imageIsStudio(const std::string& image) { return image == kClientImages[1]; }

bool imageIsInstaller(const std::string& image) {
    for (const char* candidate : kInstallerImages)
        if (image == candidate) return true;
    return false;
}

std::string layerTargetImage(const std::string& cmdlineBlob) {
    std::string joined = cmdlineBlob;
    for (char& c : joined) if (c == '\0') c = ' ';
    return wineImageNameFromCmdline(joined);
}

std::string resolvedPath(const std::string& p) {
    if (p.empty()) return p;
    std::error_code ec;
    const fs::path resolved = fs::weakly_canonical(p, ec);
    return normalizePath(ec ? p : resolved.string());
}

int parentPidIn(const std::string& procRoot, int pid) {
    std::ifstream file(procRoot + "/" + std::to_string(pid) + "/status");
    if (!file) return -1;
    std::string line;
    while (std::getline(file, line)) {
        if (line.rfind("PPid:", 0) != 0) continue;
        const size_t at = line.find_first_not_of(" \t", 5);
        if (at == std::string::npos) return -1;
        return std::atoi(line.c_str() + at);
    }
    return -1;
}

bool anyAlive(const std::vector<int>& pids) {
    for (int pid : pids)
        if (::kill(pid, 0) == 0) return true;
    return false;
}

int runtimeStopSignal() { return SIGRTMAX - 5; }

void stopMacClients(const std::vector<int>& pids) {
    if (pids.empty()) return;
    for (int pid : pids) ::kill(pid, runtimeStopSignal());
    for (int waited = 0; waited < 1000; waited += 100) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!anyAlive(pids)) return;
    }
    for (int pid : pids) ::kill(pid, SIGKILL);
}

} // namespace

std::string envValueFromEnviron(const std::string& environBlob, const std::string& key) {
    const std::string wanted = key + "=";
    size_t pos = 0;
    while (pos < environBlob.size()) {
        size_t end = environBlob.find('\0', pos);
        if (end == std::string::npos) end = environBlob.size();
        if (environBlob.compare(pos, wanted.size(), wanted) == 0)
            return environBlob.substr(pos + wanted.size(), end - pos - wanted.size());
        pos = end + 1;
    }
    return "";
}

namespace {

std::vector<int> collectPidsByEnvIn(const std::string& procRoot, const char* key,
                                    const std::string& prefixDir) {
    std::vector<int> pids;
    const std::string want = normalizePath(prefixDir);
    if (want.empty()) return pids; // never match every process on the machine

    std::error_code ec;
    fs::directory_iterator it(procRoot, ec);
    if (ec) return pids;

    const int self = static_cast<int>(getpid());
    for (const auto& entry : it) {
        const std::string name = entry.path().filename().string();
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) continue;

        const int pid = std::atoi(name.c_str());
        if (pid <= 0 || pid == self) continue;

        const std::string blob = readWholeFile(entry.path() / "environ");
        if (normalizePath(envValueFromEnviron(blob, key)) != want) continue;
        pids.push_back(pid);
    }
    return pids;
}

int terminatePidsEscalating(const std::vector<int>& pids) {
    if (pids.empty()) return 0;
    for (int pid : pids) ::kill(pid, SIGTERM);

    for (int waited = 0; waited < 3000; waited += 100) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!anyAlive(pids)) return static_cast<int>(pids.size());
    }
    for (int pid : pids) ::kill(pid, SIGKILL);
    return static_cast<int>(pids.size());
}

} // namespace

std::vector<int> collectPrefixPidsIn(const std::string& procRoot, const std::string& prefixDir) {
    return collectPidsByEnvIn(procRoot, "WINEPREFIX", prefixDir);
}

std::vector<int> collectRosemaryPidsIn(const std::string& procRoot, const std::string& prefixDir) {
    return collectPidsByEnvIn(procRoot, "ROSEMARY_PREFIX", prefixDir);
}

int terminatePrefixProcesses(const std::string& prefixDir) {
    return terminatePidsEscalating(collectPrefixPidsIn("/proc", prefixDir));
}

int terminateRosemaryProcesses(const std::string& prefixDir) {
    return terminatePidsEscalating(collectRosemaryPidsIn("/proc", prefixDir));
}

std::string wineImageNameFromCmdline(const std::string& firstCmdlineToken) {
    const std::string lower = toLower(firstCmdlineToken);
    const size_t cut = lower.find(".exe");
    if (cut == std::string::npos) return "";
    std::string image = lower.substr(0, cut + 4);
    for (char& c : image) if (c == '/') c = '\\';
    const size_t slash = image.rfind('\\');
    return slash == std::string::npos ? image : image.substr(slash + 1);
}

PrefixSessions prefixSessionsIn(const std::string& procRoot, const std::string& prefixDir) {
    PrefixSessions sessions;
    const std::string want = normalizePath(prefixDir);
    if (want.empty()) return sessions; // never match every process on the machine

    std::error_code ec;
    fs::directory_iterator it(procRoot, ec);
    if (ec) return sessions; // no /proc, or not readable -- "nothing running", not an error

    for (const auto& entry : it) {
        const std::string name = entry.path().filename().string();
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) continue;

        const std::string cmdline = readWholeFile(entry.path() / "cmdline");
        const size_t nul = cmdline.find('\0');
        const std::string first = nul == std::string::npos ? cmdline : cmdline.substr(0, nul);
        const std::string image = wineImageNameFromCmdline(first);
        const bool player = imageIsPlayer(image);
        const bool studio = imageIsStudio(image);
        if (!player && !studio && !imageIsInstaller(image)) continue;

        if (wineprefixFromEnviron(readWholeFile(entry.path() / "environ")) != want) continue;

        const int pid = std::atoi(name.c_str());
        if (player) {
            sessions.player++;
            sessions.playerPids.push_back(pid);
        } else if (studio) {
            sessions.studio++;
            sessions.studioPids.push_back(pid);
        } else {
            sessions.installers++;
        }
    }
    return sessions;
}

PrefixSessions prefixSessions(const std::string& prefixDir) {
    return prefixSessionsIn("/proc", prefixDir);
}

std::vector<int> macClientPidsIn(const std::string& procRoot, const std::string& installDir,
                                 LaunchTarget target) {
    std::vector<int> pids;
    const bool studio = target == LaunchTarget::Studio;
    const fs::path runtime = fs::path(installDir) / "runtime";
    const std::string wantPrefix = (runtime / "prefix").string();
    // cmdline carries the guest path now
    const std::string wantExe = macclient::guestExecutable(target);
    const std::string wantBundle = macclient::guestBundle(target) + std::string(1, '\0');

    const int self = static_cast<int>(getpid());
    std::error_code ec;
    fs::directory_iterator it(procRoot, ec);
    if (ec) return pids;

    for (const auto& entry : it) {
        const std::string name = entry.path().filename().string();
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) continue;
        const int pid = std::atoi(name.c_str());
        if (pid <= 0 || pid == self) continue;

        // cmdline is world-readable, environ is not.
        const std::string cmdline = readWholeFile(entry.path() / "cmdline");
        if (cmdline.find(wantExe) == std::string::npos &&
            cmdline.find(wantBundle) == std::string::npos) {
            continue;
        }
        if (cmdline.find("RobloxCrashHandler") != std::string::npos) continue;
        if (studio && cmdline.find("MacOS/RobloxStudio.app/") != std::string::npos) continue;

        // every guest inherits the marker.
        const std::string blob = readWholeFile(entry.path() / "environ");
        if (envValueFromEnviron(blob, "TUXBLOX_MAC_CLIENT") != "1") continue;
        if (envValueFromEnviron(blob, "ROSEMARY_PREFIX") != wantPrefix) continue;
        pids.push_back(pid);
    }

    std::vector<int> leaves;
    for (const int pid : pids) {
        const bool parentOfAnother = std::any_of(pids.begin(), pids.end(), [&](int other) {
            return other != pid && processParentPid(procRoot, other) == pid;
        });
        if (!parentOfAnother) leaves.push_back(pid);
    }
    return leaves;
}

std::vector<int> macClientPids(const std::string& installDir, LaunchTarget target) {
    return macClientPidsIn("/proc", installDir, target);
}

PrefixSessions installSessionsIn(const std::string& procRoot, const std::string& installDir) {
    PrefixSessions sessions = prefixSessionsIn(procRoot, installDir + "/runtime/pfx");
    for (int pid : macClientPidsIn(procRoot, installDir, LaunchTarget::Player)) {
        sessions.player++;
        sessions.playerPids.push_back(pid);
    }
    for (int pid : macClientPidsIn(procRoot, installDir, LaunchTarget::Studio)) {
        sessions.studio++;
        sessions.studioPids.push_back(pid);
    }
    return sessions;
}

PrefixSessions installSessions(const std::string& installDir) {
    return installSessionsIn("/proc", installDir);
}

std::vector<int> layerProcessesForIn(const std::string& procRoot, const std::string& installDir,
                                     LaunchTarget target) {
    std::vector<int> pids;
    std::error_code ec;
    const std::string layerBinary = resolvedPath(compatBinaryPath(installDir));
    const std::string wantPrefix = resolvedPath(installDir + "/runtime");
    const std::string wantImage = target == LaunchTarget::Player ? "robloxplayerbeta.exe"
                                                                 : "robloxstudiobeta.exe";

    fs::directory_iterator it(procRoot, ec);
    if (ec) return pids;

    const int self = static_cast<int>(getpid());
    for (const auto& entry : it) {
        const std::string name = entry.path().filename().string();
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) continue;

        const int pid = std::atoi(name.c_str());
        if (pid <= 0 || pid == self) continue;

        std::error_code linkEc;
        const fs::path exe = fs::read_symlink(entry.path() / "exe", linkEc);
        if (linkEc || resolvedPath(exe.string()) != layerBinary) continue;

        if (layerTargetImage(readWholeFile(entry.path() / "cmdline")) != wantImage) continue;
        if (resolvedPath(envValueFromEnviron(readWholeFile(entry.path() / "environ"),
                                            "TUXBLOX_PREFIX")) != wantPrefix) continue;
        pids.push_back(pid);
    }
    return pids;
}

std::vector<int> layerProcessesFor(const std::string& installDir, LaunchTarget target) {
    return layerProcessesForIn("/proc", installDir, target);
}

/// The layer stamps its own pid on every client it starts.
static int stampedLayerPid(const std::string& procRoot, int robloxPid) {
    std::ifstream environ(procRoot + "/" + std::to_string(robloxPid) + "/environ", std::ios::binary);
    std::istreambuf_iterator<char> first(environ), last;
    const std::string value = envValueFromEnviron(std::string(first, last), "TUXBLOX_SESSION_ID");
    try {
        return value.empty() ? -1 : std::stoi(value);
    } catch (const std::exception&) {
        return -1;
    }
}

int layerProcessForSessionIn(const std::string& procRoot, const std::string& installDir,
                             LaunchTarget target, int robloxPid) {
    if (robloxPid <= 0) return -1;
    const std::vector<int> layers = layerProcessesForIn(procRoot, installDir, target);
    if (layers.empty()) return -1;

    // Wine reparents what it starts, so the walk below can lose its way back.
    const int stamped = stampedLayerPid(procRoot, robloxPid);
    if (std::find(layers.begin(), layers.end(), stamped) != layers.end()) return stamped;

    int pid = robloxPid;
    for (int step = 0; step < 32 && pid > 1; ++step) {
        if (std::find(layers.begin(), layers.end(), pid) != layers.end()) return pid;
        pid = parentPidIn(procRoot, pid);
        if (pid <= 0) break;
    }
    return -1;
}

bool stopPrefixSession(const std::string& installDir, LaunchTarget target, int robloxPid) {
    {
        std::ifstream environ("/proc/" + std::to_string(robloxPid) + "/environ", std::ios::binary);
        std::istreambuf_iterator<char> first(environ), last;
        const std::string blob(first, last);
        if (envValueFromEnviron(blob, "TUXBLOX_MAC_CLIENT") == "1") {
            stopMacClients({robloxPid});
            return true;
        }
    }

    const int layer = layerProcessForSessionIn("/proc", installDir, target, robloxPid);
    if (layer <= 0) return false;

    const std::vector<int> client{robloxPid};
    ::kill(layer, SIGUSR1);
    for (int waited = 0; waited < 5000; waited += 100) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!anyAlive(client)) return true;
    }
    ::kill(robloxPid, SIGTERM);
    for (int waited = 0; waited < 3000; waited += 100) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!anyAlive(client)) return true;
    }
    ::kill(robloxPid, SIGKILL);
    return true;
}

int stopPrefixSessions(const std::string& installDir, LaunchTarget target) {
    const PrefixSessions sessions = installSessions(installDir);
    const std::vector<int> clients = target == LaunchTarget::Player ? sessions.playerPids
                                                                    : sessions.studioPids;
    if (clients.empty()) return 0;

    // no layer process to stand down: the exec replaced it.
    stopMacClients(macClientPids(installDir, target));

    for (int pid : layerProcessesFor(installDir, target)) ::kill(pid, SIGUSR1);

    for (int waited = 0; waited < 5000; waited += 100) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!anyAlive(clients)) return static_cast<int>(clients.size());
    }

    for (int pid : clients) ::kill(pid, SIGTERM);
    for (int waited = 0; waited < 3000; waited += 100) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!anyAlive(clients)) return static_cast<int>(clients.size());
    }
    for (int pid : clients) ::kill(pid, SIGKILL);
    return static_cast<int>(clients.size());
}

bool prefixHasSessionHolderIn(const std::string& procRoot, const std::string& prefixDir) {
    const PrefixSessions sessions = prefixSessionsIn(procRoot, prefixDir);
    return sessions.player + sessions.studio + sessions.installers > 0;
}

bool prefixHasSessionHolder(const std::string& prefixDir) {
    return prefixHasSessionHolderIn("/proc", prefixDir);
}

} // namespace tuxblox
