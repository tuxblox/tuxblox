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
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// writes a NUL-delimited blob, the shape /proc/<pid>/cmdline and environ use.
static void writeNulJoined(const fs::path& p, const std::vector<std::string>& parts) {
    std::ofstream f(p, std::ios::binary);
    for (const auto& s : parts) {
        f.write(s.data(), static_cast<std::streamsize>(s.size()));
        f.put('\0');
    }
}

static void makeProcEntry(const fs::path& procRoot, const std::string& pid,
                          const std::string& cmdline, const std::string& wineprefix) {
    fs::create_directories(procRoot / pid);
    writeNulJoined(procRoot / pid / "cmdline", {cmdline});
    std::vector<std::string> env = {"PATH=/usr/bin"};
    if (!wineprefix.empty()) env.push_back("WINEPREFIX=" + wineprefix);
    writeNulJoined(procRoot / pid / "environ", env);
}

static void makeMacProcEntry(const fs::path& procRoot, const std::string& pid,
                             const std::string& cmdline, const std::string& rosemaryPrefix,
                             bool marked, int ppid = 1) {
    fs::create_directories(procRoot / pid);
    writeNulJoined(procRoot / pid / "cmdline", {cmdline});
    std::vector<std::string> env = {"PATH=/usr/bin"};
    if (marked) env.push_back("TUXBLOX_MAC_CLIENT=1");
    if (!rosemaryPrefix.empty()) env.push_back("ROSEMARY_PREFIX=" + rosemaryPrefix);
    writeNulJoined(procRoot / pid / "environ", env);
    std::ofstream(procRoot / pid / "stat")
        << pid << " (rosemary) S " << ppid << " 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
}

int main() {
    using namespace tuxblox;

    assert(wineImageNameFromCmdline("C:\\users\\user\\RobloxStudioBeta.exe") ==
           "robloxstudiobeta.exe");
    assert(wineImageNameFromCmdline("C:\\Program Files\\Roblox Studio\\RobloxStudioBeta.exe -foo") ==
           "robloxstudiobeta.exe");
    assert(wineImageNameFromCmdline(
               "C:\\x\\RobloxCrashHandler.exe --attachment=C:\\y\\RobloxStudioBeta.exe") ==
           "robloxcrashhandler.exe");
    assert(wineImageNameFromCmdline("C:/users/user/RobloxPlayerBeta.exe") ==
           "robloxplayerbeta.exe");
    assert(wineImageNameFromCmdline("/usr/bin/bash").empty());
    assert(wineImageNameFromCmdline("").empty());

    const fs::path tmp = fs::temp_directory_path() / "tuxblox_prefix_session_test";
    fs::remove_all(tmp);
    const fs::path procRoot = tmp / "proc";
    fs::create_directories(procRoot);

    const std::string wanted = (tmp / "runtime" / "pfx").string();
    const std::string other  = (tmp / "otherprefix" / "pfx").string();

    // nothing running at all.
    assert(!prefixHasSessionHolderIn(procRoot.string(), wanted));

    // non-numeric /proc entries are skipped, not treated as pids.
    fs::create_directories(procRoot / "self");
    assert(!prefixHasSessionHolderIn(procRoot.string(), wanted));

    // A holder image, but in a different prefix.
    makeProcEntry(procRoot, "101", "C:\\x\\RobloxStudioBeta.exe", other);
    assert(!prefixHasSessionHolderIn(procRoot.string(), wanted));

    makeProcEntry(procRoot, "102", "C:\\windows\\system32\\explorer.exe", wanted);
    assert(!prefixHasSessionHolderIn(procRoot.string(), wanted));

    // the real thing.
    makeProcEntry(procRoot, "103", "C:\\x\\RobloxStudioBeta.exe", wanted);
    assert(prefixHasSessionHolderIn(procRoot.string(), wanted));

    assert(prefixHasSessionHolderIn(procRoot.string(), wanted + "/"));
    fs::remove_all(procRoot / "103");
    makeProcEntry(procRoot, "104", "C:\\x\\RobloxStudioBeta.exe", wanted + "/");
    assert(prefixHasSessionHolderIn(procRoot.string(), wanted));

    // the installer counts as a holder too (SESSION_HOLDER_IMAGES).
    fs::remove_all(procRoot / "104");
    makeProcEntry(procRoot, "105", "C:\\x\\RobloxStudioInstaller.exe", wanted);
    assert(prefixHasSessionHolderIn(procRoot.string(), wanted));

    // A missing /proc root is "nothing running", not an error.
    assert(!prefixHasSessionHolderIn((tmp / "nope").string(), wanted));

    {
        const fs::path killRoot = tmp / "proc_kill";
        fs::create_directories(killRoot);
        makeProcEntry(killRoot, "10", "C:\\x\\RobloxPlayerBeta.exe", wanted);
        makeProcEntry(killRoot, "11", "C:\\windows\\system32\\services.exe", wanted);
        makeProcEntry(killRoot, "12", "/usr/bin/wineserver", wanted);
        makeProcEntry(killRoot, "13", "C:\\x\\RobloxPlayerBeta.exe", other);
        makeProcEntry(killRoot, "14", "/usr/bin/firefox", "");

        std::vector<int> pids = collectPrefixPidsIn(killRoot.string(), wanted);
        std::sort(pids.begin(), pids.end());
        assert((pids == std::vector<int>{10, 11, 12}));

        assert(collectPrefixPidsIn(killRoot.string(), (tmp / "nope").string()).empty());
        assert(collectPrefixPidsIn(killRoot.string(), "").empty());
    }

    {
        const fs::path censusRoot = tmp / "proc_census";
        fs::create_directories(censusRoot);
        makeProcEntry(censusRoot, "20", "C:\\x\\RobloxStudioBeta.exe", wanted);
        makeProcEntry(censusRoot, "21", "C:\\x\\RobloxStudioBeta.exe", wanted);
        makeProcEntry(censusRoot, "22", "C:\\x\\RobloxPlayerBeta.exe", wanted);
        makeProcEntry(censusRoot, "23", "C:\\x\\RobloxPlayerInstaller.exe", wanted);
        makeProcEntry(censusRoot, "24", "C:\\x\\RobloxStudioBeta.exe", other);
        makeProcEntry(censusRoot, "25", "C:\\windows\\system32\\explorer.exe", wanted);

        PrefixSessions sessions = prefixSessionsIn(censusRoot.string(), wanted);
        assert(sessions.studio == 2);
        assert(sessions.player == 1);
        assert(sessions.installers == 1);
        std::vector<int> studioPids = sessions.studioPids;
        std::sort(studioPids.begin(), studioPids.end());
        assert((studioPids == std::vector<int>{20, 21}));
        assert((sessions.playerPids == std::vector<int>{22}));

        // the trailing-slash spelling the layer sets WINEPREFIX with must match.
        assert(prefixSessionsIn(censusRoot.string(), wanted + "/").studio == 2);

        fs::remove_all(censusRoot / "20");
        fs::remove_all(censusRoot / "21");
        fs::remove_all(censusRoot / "22");
        PrefixSessions installerOnly = prefixSessionsIn(censusRoot.string(), wanted);
        assert(installerOnly.player == 0 && installerOnly.studio == 0);
        assert(installerOnly.installers == 1);
        assert(prefixHasSessionHolderIn(censusRoot.string(), wanted));

        // A missing /proc root is "nothing running", not an error.
        PrefixSessions none = prefixSessionsIn((tmp / "nope").string(), wanted);
        assert(none.player == 0 && none.studio == 0 && none.installers == 0);

        PrefixSessions empty = prefixSessionsIn(censusRoot.string(), "");
        assert(empty.player == 0 && empty.studio == 0 && empty.installers == 0);
    }

    {
        const fs::path blindRoot = tmp / "proc_blind";
        fs::create_directories(blindRoot / "30");
        writeNulJoined(blindRoot / "30" / "cmdline", {"C:\\x\\RobloxPlayerBeta.exe"});
        // no environ file at all.
        assert(prefixSessionsIn(blindRoot.string(), wanted).player == 0);
        assert(!prefixHasSessionHolderIn(blindRoot.string(), wanted));
    }

    {
        std::string blob;
        for (const char* entry : {"PATH=/usr/bin", "TUXBLOX_PREFIX=/opt/tb/runtime", "HOME=/root"}) {
            blob += entry;
            blob.push_back('\0');
        }
        assert(envValueFromEnviron(blob, "TUXBLOX_PREFIX") == "/opt/tb/runtime");
        assert(envValueFromEnviron(blob, "PATH") == "/usr/bin");
        assert(envValueFromEnviron(blob, "MISSING").empty());
        assert(envValueFromEnviron(blob, "TUXBLOX").empty());
    }

    {
        const fs::path layerRoot = tmp / "proc_layer";
        const fs::path installDir = tmp / "install";
        const fs::path layerBinary = installDir / "compat" / "main";
        fs::create_directories(layerBinary.parent_path());
        std::ofstream(layerBinary) << "not really a binary";

        const std::string prefixEnv = (installDir / "runtime").string();

        auto makeLayerEntry = [&](const std::string& pid, const fs::path& exe,
                                  const std::string& targetExe, const std::string& tuxbloxPrefix) {
            fs::create_directories(layerRoot / pid);
            writeNulJoined(layerRoot / pid / "cmdline", {exe.string(), "run", "--immediate", targetExe});
            std::vector<std::string> env = {"PATH=/usr/bin"};
            if (!tuxbloxPrefix.empty()) env.push_back("TUXBLOX_PREFIX=" + tuxbloxPrefix);
            writeNulJoined(layerRoot / pid / "environ", env);
            fs::create_symlink(exe, layerRoot / pid / "exe");
        };

        makeLayerEntry("40", layerBinary, "/v/RobloxStudioBeta.exe", prefixEnv);
        makeLayerEntry("41", layerBinary, "/v/RobloxPlayerBeta.exe", prefixEnv);
        makeLayerEntry("42", layerBinary, "/v/RobloxStudioBeta.exe", prefixEnv);

        const fs::path otherInstall = tmp / "install2";
        const fs::path otherBinary = otherInstall / "compat" / "main";
        fs::create_directories(otherBinary.parent_path());
        std::ofstream(otherBinary) << "another install";
        makeLayerEntry("43", otherBinary, "/v/RobloxStudioBeta.exe", (otherInstall / "runtime").string());

        // the same binary, pointed at a different drive by TUXBLOX_PREFIX.
        makeLayerEntry("44", layerBinary, "/v/RobloxStudioBeta.exe", (tmp / "elsewhere").string());

        // A Roblox process itself is not a layer process.
        makeProcEntry(layerRoot, "45", "C:\\v\\RobloxStudioBeta.exe", wanted);

        std::vector<int> studio = layerProcessesForIn(layerRoot.string(), installDir.string(),
                                                     LaunchTarget::Studio);
        std::sort(studio.begin(), studio.end());
        assert((studio == std::vector<int>{40, 42}));

        std::vector<int> player = layerProcessesForIn(layerRoot.string(), installDir.string(),
                                                     LaunchTarget::Player);
        assert((player == std::vector<int>{41}));

        const fs::path linkedInstall = tmp / "install-link";
        fs::create_directory_symlink(installDir, linkedInstall);
        std::vector<int> viaLink = layerProcessesForIn(layerRoot.string(), linkedInstall.string(),
                                                      LaunchTarget::Player);
        assert((viaLink == std::vector<int>{41}));

        // nothing running for an install with no processes at all.
        assert(layerProcessesForIn(layerRoot.string(), (tmp / "install3").string(),
                                   LaunchTarget::Studio).empty());
        // A missing /proc root is "nothing running", not an error.
        assert(layerProcessesForIn((tmp / "nope").string(), installDir.string(),
                                   LaunchTarget::Studio).empty());
    }

    {
        const fs::path quietInstall = tmp / "install_quiet";
        fs::create_directories(quietInstall / "runtime" / "pfx");
        assert(stopPrefixSessions(quietInstall.string(), LaunchTarget::Player) == 0);
        assert(stopPrefixSessions(quietInstall.string(), LaunchTarget::Studio) == 0);
    }

    {
        const fs::path sessRoot = tmp / "proc_session";
        const fs::path installDir = tmp / "install";
        const fs::path layerBinary = installDir / "compat" / "main";
        const fs::path otherInstall = tmp / "install2";
        const fs::path otherBinary = otherInstall / "compat" / "main";
        const std::string prefixEnv = (installDir / "runtime").string();

        auto makeLayer = [&](const std::string& pid, const fs::path& exe,
                             const std::string& targetExe, const std::string& tuxbloxPrefix) {
            fs::create_directories(sessRoot / pid);
            writeNulJoined(sessRoot / pid / "cmdline", {exe.string(), "run", "--immediate", targetExe});
            std::vector<std::string> env = {"PATH=/usr/bin", "TUXBLOX_PREFIX=" + tuxbloxPrefix};
            writeNulJoined(sessRoot / pid / "environ", env);
            fs::create_symlink(exe, sessRoot / pid / "exe");
        };
        auto makeChild = [&](const std::string& pid, const std::string& ppid) {
            fs::create_directories(sessRoot / pid);
            std::ofstream(sessRoot / pid / "status")
                << "Name:\tsomething\nPid:\t" << pid << "\nPPid:\t" << ppid << "\n";
        };

        makeLayer("100", layerBinary, "/v/RobloxStudioBeta.exe", prefixEnv);
        makeLayer("101", layerBinary, "/v/RobloxStudioBeta.exe", prefixEnv);
        makeLayer("102", otherBinary, "/v/RobloxStudioBeta.exe", (otherInstall / "runtime").string());

        makeChild("200", "100");   // Roblox straight under its layer
        makeChild("300", "101");   // an intermediate, e.g. explorer in virtual-desktop mode
        makeChild("201", "300");   // Roblox under the intermediate
        makeChild("202", "102");   // belongs to another install
        makeChild("203", "1");     // orphaned, parented to init
        // Wine reparents what it starts, so the only way back is the stamp.
        auto makeStamped = [&](const std::string& pid, const std::string& session) {
            makeChild(pid, "1");
            writeNulJoined(sessRoot / pid / "environ",
                           {"PATH=/usr/bin", "TUXBLOX_SESSION_ID=" + session});
        };
        makeStamped("204", "100");
        makeStamped("205", "102");
        makeStamped("206", "nonsense");

        const std::string install = installDir.string();

        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 200) == 100);
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 201) == 101);
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 200) !=
               layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 201));
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 999) == -1);
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 202) == -1);
        // walking up from an orphan terminates rather than looping.
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 203) == -1);
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 204) == 100);
        // a stamp naming another install's layer is not this install's session.
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 205) == -1);
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Studio, 206) == -1);
        // A Player session is never matched to a Studio layer.
        assert(layerProcessForSessionIn(sessRoot.string(), install, LaunchTarget::Player, 200) == -1);
    }

    {
        const fs::path macRoot = tmp / "proc_mac";
        fs::create_directories(macRoot);
        const std::string install = tmp.string();
        const std::string rosemary = (tmp / "runtime" / "prefix").string();
        const std::string macos = "/Applications/Roblox.app/Contents/MacOS";
        const std::string player = macos + "/RobloxPlayer";
        const std::string studio = "/Applications/RobloxStudio.app/Contents/MacOS/RobloxStudio";

        makeMacProcEntry(macRoot, "40", player, rosemary, true);
        makeMacProcEntry(macRoot, "41", player, rosemary, false);
        makeMacProcEntry(macRoot, "42", macos + "/RobloxMenuBar.app/Contents/MacOS/RobloxMenuBar",
                         rosemary, true);
        makeMacProcEntry(macRoot, "43", player, (tmp / "other" / "prefix").string(), true);
        makeMacProcEntry(macRoot, "44", studio, rosemary, true);
        makeMacProcEntry(macRoot, "45",
                         studio + ".app/Contents/MacOS/RobloxStudio", rosemary, true);

        makeMacProcEntry(macRoot, "46", "/Applications/Roblox.app", rosemary, true);
        makeMacProcEntry(macRoot, "47", macos + "/RobloxCrashHandler", rosemary, true);

        std::vector<int> macPlayerPids =
            macClientPidsIn(macRoot.string(), install, LaunchTarget::Player);
        std::sort(macPlayerPids.begin(), macPlayerPids.end());
        assert((macPlayerPids == std::vector<int>{40, 46}));
        assert((macClientPidsIn(macRoot.string(), install, LaunchTarget::Studio) ==
                std::vector<int>{44}));
        // A missing /proc root is "nothing running", not an error.
        assert(macClientPidsIn((tmp / "nope").string(), install, LaunchTarget::Player).empty());

        {
            const fs::path tree = tmp / "proc_mac_tree";
            fs::create_directories(tree);
            makeMacProcEntry(tree, "70", "/Applications/Roblox.app", rosemary, true, 1);
            makeMacProcEntry(tree, "71", player, rosemary, true, 70);
            assert((macClientPidsIn(tree.string(), install, LaunchTarget::Player) ==
                    std::vector<int>{71}));
        }

        makeProcEntry(macRoot, "46", "C:\\x\\RobloxPlayerBeta.exe", wanted);
        PrefixSessions both = installSessionsIn(macRoot.string(), install);
        assert(both.player == 2);
        assert(both.studio == 1);
        std::vector<int> playerPids = both.playerPids;
        std::sort(playerPids.begin(), playerPids.end());
        assert((playerPids == std::vector<int>{40, 46}));
        assert((both.studioPids == std::vector<int>{44}));
    }

    fs::remove_all(tmp);
    std::printf("prefix_session: all tests passed\n");
    return 0;
}
