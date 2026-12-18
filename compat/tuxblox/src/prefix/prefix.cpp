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
//
// Portions derived from Proton's proton.py:
// Copyright (c) 2018-2022, Valve Corporation. All rights reserved.
// Licensed under the 3-clause BSD license; see
// third_party_licenses/proton/LICENSE.proton for the full text.

#include "prefix/prefix.h"
#include "prefix/registry.h"
#include "prefix/webview_mode.h"
#include "support/account_name.h"
#include "support/host_folders.h"
#include "FlagManager.h"
#include "shared_paths/windows_paths.h"
#include "embedded_data.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <algorithm>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <vector>

#include <cerrno>
#include <fcntl.h>
#include <fnmatch.h>
#include <sys/wait.h>
#include <unistd.h>

// third Parties
#include "third_party/json.hpp"

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

const std::string DefaultDllCopyPatterns =
    "d3dcompiler_*.dll,d3dx*.dll,"
    "atl.dll,atl1*.dll,concrt*.dll,"
    "msvcp1*.dll,msvcp6*.dll,msvcp7*.dll,msvcp_win.dll,"
    "msvcr1*.dll,msvcr7*.dll,msvcrt*.dll,"
    "vcamp1*.dll,vccorlib1*.dll,vcomp1*.dll,vcruntime1*.dll,ucrtbase.dll,"
    // comctl32 exists twice, in system32 and as comctl32_v6 in winsxs.
    "comctl32.dll,"
    // Roblox's anti-tamper loads the official loader.
    "vulkan-1.dll";

std::string envOrEmpty(const char *pName) {
    const char *pValue = std::getenv(pName);
    return pValue != nullptr ? std::string(pValue) : std::string();
}

std::string runHostCmd(const std::vector<std::string>& command) {
    int pipeFds[2];
    if (::pipe(pipeFds) != 0) {
        return "";
    }

    const pid_t child = ::fork();
    if (child < 0) {
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        return "";
    }
    if (child == 0) {
        ::dup2(pipeFds[1], STDOUT_FILENO);
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        const int devNull = ::open("/dev/null", O_WRONLY);
        if (devNull >= 0) {
            ::dup2(devNull, STDERR_FILENO);
        }
        ::unsetenv("LD_LIBRARY_PATH");
        ::unsetenv("LD_PRELOAD");

        std::vector<std::string> storage = command;
        std::vector<char *> argv;
        for (std::string& entry : storage) {
            argv.push_back(entry.data());
        }
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }

    ::close(pipeFds[1]);
    std::string output;
    char buffer[512];
    ssize_t got = 0;
    while ((got = ::read(pipeFds[0], buffer, sizeof(buffer))) > 0) {
        output.append(buffer, static_cast<size_t>(got));
    }
    ::close(pipeFds[0]);

    int status = 0;
    while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return "";
    }
    return output;
}

std::string trimmed(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r\n'");
    if (first == std::string::npos) {
        return "";
    }
    const size_t last = text.find_last_not_of(" \t\r\n'");
    return text.substr(first, last - first + 1);
}

bool matchesAnyPattern(const std::string& name, const std::vector<std::string>& patterns) {
    for (const std::string& pattern : patterns) {
        if (::fnmatch(pattern.c_str(), name.c_str(), 0) == 0) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> splitCommas(const std::string& text) {
    std::vector<std::string> parts;
    std::stringstream stream(text);
    std::string part;
    while (std::getline(stream, part, ',')) {
        if (!part.empty()) {
            parts.push_back(part);
        }
    }
    return parts;
}

bool isInside(const fs::path& root, const fs::path& candidate) {
    const fs::path relative = candidate.lexically_relative(root);
    if (relative.empty() || relative == ".") {
        return false;
    }
    return *relative.begin() != "..";
}

std::string makeUuid() {
    std::random_device source;
    std::uniform_int_distribution<int> hexDigit(0, 15);
    static const char *pHex = "0123456789abcdef";

    std::string uuid;
    for (int position = 0; position < 36; position++) {
        if (position == 8 || position == 13 || position == 18 || position == 23) {
            uuid += '-';
        } else if (position == 14) {
            uuid += '4';
        } else {
            uuid += pHex[hexDigit(source)];
        }
    }
    return uuid;
}

} // namespace

std::string detectHostColorScheme() {
    const std::string portal = runHostCmd({"gdbus", "call", "--session",
            "--dest", "org.freedesktop.portal.Desktop",
            "--object-path", "/org/freedesktop/portal/desktop",
            "--method", "org.freedesktop.portal.Settings.Read",
            "org.freedesktop.appearance", "color-scheme"});

    const size_t at = portal.find("uint32 ");
    if (at != std::string::npos) {
        const std::string rest = portal.substr(at + 7);
        const std::string value = trimmed(rest.substr(0, rest.find('>')));
        if (value == "1") {
            return "dark";
        }
        if (value == "2") {
            return "light";
        }
    }

    const std::string gsettings =
        runHostCmd({"gsettings", "get", "org.gnome.desktop.interface", "color-scheme"});
    if (!gsettings.empty()) {
        const std::string value = trimmed(gsettings);
        if (value == "prefer-dark") {
            return "dark";
        }
        if (value == "prefer-light") {
            return "light";
        }
    }

    // last resort for desktops running neither: GTK's own settings file.
    std::string configHome = envOrEmpty("XDG_CONFIG_HOME");
    if (configHome.empty()) {
        configHome = envOrEmpty("HOME") + "/.config";
    }
    for (const std::string gtkDir : {"gtk-4.0", "gtk-3.0"}) {
        std::ifstream settings(configHome + "/" + gtkDir + "/settings.ini");
        if (!settings) {
            continue;
        }
        std::string line;
        while (std::getline(settings, line)) {
            const std::string stripped = trimmed(line);
            if (stripped.rfind("gtk-application-prefer-dark-theme", 0) != 0) {
                continue;
            }
            std::string value = trimmed(stripped.substr(stripped.find('=') + 1));
            for (char& c : value) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (value == "1" || value == "true") {
                return "dark";
            }
            if (value == "0" || value == "false") {
                return "light";
            }
        }
    }

    return "";
}

Prefix::Prefix(Proton& protonDist, fs::path base, std::string version)
    : prefixDir(base / "pfx"),
      proton(protonDist),
      baseDir(std::move(base)),
      prefixVersion(std::move(version)),
      versionFile(baseDir / "version"),
      configInfoFile(baseDir / "config_info"),
      trackedFilesFile(baseDir / "tracked_files"),
      creationGuard(prefixDir / "creation_sync_guard"),
      prefixLock(baseDir / "pfx.lock") {
    makeDirs(baseDir);
}

fs::path Prefix::path(const std::string& relative) const {
    return prefixDir / relative;
}

std::string Prefix::readVersion() const {
    std::ifstream in(versionFile);
    if (!in) {
        return "";
    }
    std::string version;
    std::getline(in, version);
    while (!version.empty() && (version.back() == '\r' || version.back() == ' ')) {
        version.pop_back();
    }
    return version;
}

void Prefix::writeVersion() const {
    std::ofstream out(versionFile);
    if (out) {
        out << prefixVersion << "\n";
    }
}

static bool holdsAccumulatedState(const std::string& relative) {
    return relative == "system.reg" || relative == "user.reg" || relative == "userdef.reg";
}

void Prefix::removeTrackedFiles(Removal removal) {
    std::ifstream tracked(trackedFilesFile);
    if (!tracked) {
        log("Prefix has no tracked_files??");
        return;
    }

    std::error_code error;
    std::vector<fs::path> directories;
    std::string entry;
    while (std::getline(tracked, entry)) {
        while (!entry.empty() && (entry.back() == '\r' || entry.back() == '\n')) {
            entry.pop_back();
        }
        if (entry.empty()) {
            continue;
        }
        if (removal == Removal::KeepAccumulatedState && holdsAccumulatedState(entry)) {
            continue;
        }
        const fs::path target = prefixDir / entry;
        if (!fileExists(target, false)) {
            continue;
        }
        if (fs::is_directory(fs::symlink_status(target, error))) {
            directories.push_back(target);
        } else {
            fs::remove(target, error);
        }
    }
    tracked.close();

    std::sort(directories.begin(), directories.end(),
              [](const fs::path& a, const fs::path& b) {
                  return a.string().size() > b.string().size();
              });
    for (const fs::path& directory : directories) {
        // fails harmlessly when the user left something inside.
        fs::remove(directory, error);
    }

    if (removal == Removal::All) {
        fs::remove(trackedFilesFile, error);
        fs::remove(versionFile, error);
    }
}

void Prefix::rebuildTrackedFiles() {
    FileLock::Guard held(prefixLock);

    removeTrackedFiles(Removal::KeepAccumulatedState);
    copyTemplatePrefix();
}

void Prefix::copyTemplateEntry(const fs::path& src, const fs::path& dst, bool dllCopy) {
    std::error_code error;
    if (isSymlink(src)) {
        fs::path target = fs::read_symlink(src, error);
        if (error) {
            log("Could not read \"" + src.string() + "\": " + error.message());
            return;
        }
        if (fileIsWineBuiltinDll(src) && target.is_relative()) {
            target = (src.parent_path() / target).lexically_normal();
        }
        if (dllCopy) {
            tryCopyFile(src, dst);
            return;
        }
        fs::create_symlink(target, dst, error);
        if (error) {
            log("Could not link \"" + dst.string() + "\" -> \"" + target.string() +
                "\": " + error.message());
        }
        return;
    }
    tryCopyFile(src, dst);
}

void Prefix::copyTemplatePrefix() {
    std::ofstream tracked(trackedFilesFile);
    std::error_code error;

    const fs::path templateDir = proton.defaultPfxDir;
    fs::recursive_directory_iterator walk(templateDir, error);
    if (error) {
        log("Template prefix is missing at \"" + templateDir.string() + "\"");
        return;
    }

    makeDirs(prefixDir);
    for (const fs::directory_entry& entry : walk) {
        const fs::path relative = entry.path().lexically_relative(templateDir);
        if (relative.empty()) {
            continue;
        }
        const fs::path destination = prefixDir / relative;
        if (!isInside(prefixDir, destination)) {
            log("Refusing to write outside the prefix: \"" + destination.string() + "\"");
            continue;
        }

        if (entry.is_directory(error) && !entry.is_symlink(error)) {
            if (!fileExists(destination, true)) {
                makeDirs(destination);
                tracked << relative.string() << "/\n";
            }
            continue;
        }
        if (fileExists(destination, true)) {
            if (holdsAccumulatedState(relative.generic_string())) {
                tracked << relative.string() << "\n";
            }
            continue;
        }
        copyTemplateEntry(entry.path(), destination, false);
        tracked << relative.string() << "\n";
    }

    std::ofstream stamp(prefixDir / ".update-timestamp");
    if (stamp) {
        stamp << getMtimeStr(proton.wineInf) << "\n";
    }
}

void Prefix::updateBuiltinLibs(const std::string& copyPatterns) {
    const std::vector<std::string> patterns = splitCommas(copyPatterns);

    std::set<std::string> alreadyTracked;
    {
        std::ifstream in(trackedFilesFile);
        std::string entry;
        while (std::getline(in, entry)) {
            alreadyTracked.insert(entry);
        }
    }

    std::ofstream tracked(trackedFilesFile, std::ios::app);
    std::error_code error;
    const fs::path templateDir = proton.defaultPfxDir;

    fs::recursive_directory_iterator walk(templateDir, error);
    if (error) {
        return;
    }

    for (const fs::directory_entry& entry : walk) {
        if (entry.is_directory(error)) {
            continue;
        }
        const fs::path relative = entry.path().lexically_relative(templateDir);
        if (relative.empty()) {
            continue;
        }
        const fs::path destination = prefixDir / relative;
        if (!isInside(prefixDir, destination)) {
            log("Refusing to write outside the prefix: \"" + destination.string() + "\"");
            continue;
        }

        if (!fileIsWineBuiltinDll(entry.path())) {
            continue;
        }
        if (fileIsWineBuiltinDll(destination)) {
            fs::remove(destination, error);
        } else if (fileExists(destination, false)) {
            continue;
        } else {
            makeDirs(destination.parent_path());
        }

        const bool dllCopy = matchesAnyPattern(relative.filename().string(), patterns);
        copyTemplateEntry(entry.path(), destination, dllCopy);

        if (alreadyTracked.find(relative.string()) == alreadyTracked.end()) {
            tracked << relative.string() << "\n";
        }
    }
}

void Prefix::createFontSymlinks() {
    const fs::path windowsFonts = prefixDir / "drive_c" / "windows" / "Fonts";
    makeDirs(windowsFonts);

    std::error_code error;
    for (const fs::path& fontsDir : {proton.fontsDir, proton.wineFontsDir}) {
        fs::directory_iterator fonts(fontsDir, error);
        if (error) {
            continue;
        }
        for (const fs::directory_entry& font : fonts) {
            const std::string extension = font.path().extension().string();
            if (extension != ".ttf" && extension != ".ttc") {
                continue;
            }
            const fs::path link = windowsFonts / font.path().filename();
            if (isSymlink(link)) {
                fs::remove(link, error);
            } else if (fileExists(link, false)) {
                continue;
            }
            fs::create_symlink(font.path(), link, error);
        }
    }
}

void Prefix::installGraphicsFiles(const GraphicsConfig& graphics) {
    const GraphicsFiles files = graphicsFiles(graphics);

    std::ofstream tracked(trackedFilesFile, std::ios::app);

    CopyOptions options;
    options.prefix = prefixDir.string();
    options.pTrackFile = &tracked;
    options.linkDebug = true;

    for (const std::string& name : files.wined3d) {
        copyPath(proton.defaultPfxDir / "drive_c/windows/system32" / (name + ".dll"),
                 "drive_c/windows/system32", options);
        copyPath(proton.defaultPfxDir / "drive_c/windows/syswow64" / (name + ".dll"),
                 "drive_c/windows/syswow64", options);
    }

    for (const std::string& name : files.dxvk) {
        copyPath(proton.archPeDir("wine/dxvk", false) / (name + ".dll"),
                 "drive_c/windows/system32", options);
        copyPath(proton.archPeDir("wine/dxvk", true) / (name + ".dll"),
                 "drive_c/windows/syswow64", options);
    }

    if (files.nvapi) {
        copyPath(proton.archPeDir("wine/nvapi", false) / "nvapi64.dll",
                 "drive_c/windows/system32", options);
        copyPath(proton.archPeDir("wine/nvapi", true) / "nvapi.dll",
                 "drive_c/windows/syswow64", options);
    } else {
        std::error_code error;
        fs::remove(prefixDir / "drive_c/windows/system32/nvapi64.dll", error);
        fs::remove(prefixDir / "drive_c/windows/syswow64/nvapi.dll", error);
    }
}

// Windows programs fill Temp, and the drive never clears it.
void Prefix::linkTempDir() {
    const std::string cache = robloxCacheDir("studio", envOrEmpty("HOME"));
    if (cache.empty()) {
        return; // no home folder: the drive keeps its own
    }

    const fs::path temp = prefixDir / "drive_c/users" / accountFolder() / "AppData/Local/Temp";
    makeDirs(temp.parent_path());
    moveFolderAndLink(temp, cache);
}

void Prefix::linkHostUserFolders() {
    const std::string home = envOrEmpty("HOME");
    if (home.empty()) {
        return;
    }

    const fs::path account = prefixDir / "drive_c/users" / accountFolder();

    if (!removeLegacyBridgeRoot(account / "Documents")) {
        log("Could not remove the old \"TuxBlox Files\" folder; leaving it where it is.");
    }

    for (const HostFolder& folder : hostFolderMappings()) {
        const std::string hostPath = hostFolderPath(folder.xdgKey, folder.windowsName, home);
        if (hostPath.empty()) {
            continue;
        }
        switch (linkHostFolder(account / folder.windowsName, hostPath)) {
        case HostFolderLink::Kept:
            log("Keeping the drive's own \"" + folder.windowsName +
                "\" folder: something in it could not be moved to " + hostPath);
            break;
        case HostFolderLink::Linked:
        case HostFolderLink::AlreadyLinked:
        case HostFolderLink::NoHostFolder:
            break;
        }
    }
}

std::string utcStamp() {
    const std::time_t now = std::time(nullptr);
    struct tm utc = {};
    if (::gmtime_r(&now, &utc) == nullptr) return "unknown";

    char text[20];
    const size_t length = std::strftime(text, sizeof(text), "%Y%m%dT%H%M%SZ", &utc);
    return length == 0 ? "unknown" : std::string(text, length);
}

bool Prefix::moveFolderAndLink(const fs::path& from, const fs::path& to) {
    std::error_code error;
    const bool spare = !fileExists(to, false) ||
                       (fs::is_directory(to, error) && fs::is_empty(to, error));
    if (spare && !isSymlink(from) && fs::is_directory(from, error)) {
        makeDirs(to.parent_path());
        fs::remove(to, error);
        fs::rename(from, to, error);
    }
    makeDirs(to);
    return linkHostFolder(from, to) != HostFolderLink::Kept;
}

// drained newest first; the live copy claims contested names
void Prefix::gatherRobloxData(const fs::path& robloxData, const fs::path& dataDir,
                              const fs::path& legacy) {
    std::error_code error;
    const bool linked = isSymlink(robloxData);
    const fs::path live = linked ? fs::path() : robloxData;
    const fs::path linkTarget = linked ? fs::read_symlink(robloxData, error) : fs::path();

    for (const fs::path& from : {live, linkTarget, legacy}) {
        std::error_code probe;
        if (from.empty() || from == dataDir || !fs::is_directory(from, probe) || probe) continue;

        if (drainInto(from, dataDir) == 0) {
            fs::remove(from, probe);
            continue;
        }
        if (from == live) continue; // relinked in a moment, so parking it would duplicate the data

        const fs::path parked = dataDir.parent_path() / ("RobloxStudio.superseded-" + utcStamp());
        fs::rename(from, parked, probe);
        if (probe) continue;
        log("Found an older copy of Roblox's files and kept it as " + parked.string() +
            ". Nothing was deleted; remove it yourself once nothing is missing.");
    }
}

void Prefix::linkRobloxData() {
    const fs::path robloxData =
        prefixDir / "drive_c/users" / accountFolder() / "AppData/Local/Roblox";

    std::error_code error;
    const fs::path installRoot = fs::weakly_canonical(baseDir.parent_path(), error);
    if (error || !installRoot.is_absolute()) {
        makeDirs(robloxData);
        return; // without a dependable path outside the drive the data stays inside it
    }

    const fs::path dataDir = installRoot / "RobloxStudio";
    makeDirs(dataDir);
    makeDirs(robloxData.parent_path());

    gatherRobloxData(robloxData, dataDir, installRoot / "roblox");

    if (isSymlink(robloxData) && fs::read_symlink(robloxData, error) != dataDir) {
        fs::remove(robloxData, error);
    }
    if (!fileExists(robloxData, false)) {
        fs::create_directory_symlink(dataDir, robloxData, error);
    }
    if (!isSymlink(robloxData)) {
        makeDirs(robloxData);
        log("Keeping Roblox's data inside the virtual drive: these names are already in " +
            dataDir.string());
    }
}
std::string Prefix::accountFolder() const {
    const std::string wanted = accountName();
    const std::string found = prefixAccountName(prefixDir, wanted);
    return found.empty() ? wanted : found;
}

// wineboot builds a second profile when the registry spells the folder canonically
void Prefix::mergeStrayUsersFolder() {
    const fs::path real = prefixDir / "drive_c/users";
    const fs::path stray = prefixDir / "drive_c/Users";

    std::error_code error;
    if (!fs::is_directory(stray, error) || error) return;
    if (fs::equivalent(real, stray, error) || error) return;

    if (!fs::is_directory(real, error) || error) {
        fs::rename(stray, real, error);
        if (!error) log("Corrected the capitalisation of the virtual drive's profile folder");
        return;
    }

    for (const fs::directory_entry& entry : fs::directory_iterator(stray, error)) {
        const fs::path target = real / entry.path().filename();
        if (fileExists(target, false)) continue;
        fs::rename(entry.path(), target, error);
    }

    // Emptied by the move unless something was already there under that name
    fs::remove(stray, error);
    if (!fs::is_directory(stray, error)) {
        log("Removed a second profile folder the virtual drive had grown");
        return;
    }

    const fs::path kept = stray.string() + ".superseded-" + utcStamp();
    fs::rename(stray, kept, error);
    log("Kept what a second profile folder still held as " + kept.string() +
        ". Nothing was deleted; remove it yourself once nothing is missing.");
}

void Prefix::migrateAccountFolder() {
    const std::string wanted = accountName();
    switch (tuxblox::migrateAccountFolder(prefixDir, wanted)) {
    case AccountFolderMigration::Renamed:
        log("Renamed the virtual drive's account folder from \"user\" to \"" + wanted + "\".");
        break;
    case AccountFolderMigration::Failed:
        log("Could not rename the account folder to \"" + wanted + "\", keeping \"user\".");
        break;
    case AccountFolderMigration::RegistryIncomplete:
        log("Renamed the virtual drive's account folder to \"" + wanted +
            "\", but could not update every setting that records the old path.");
        break;
    case AccountFolderMigration::NotNeeded:
        break;
    }
}

void Prefix::restoreWebViewRuntime() {
    const fs::path runtime = fs::path(WebView2ApplicationDir) / kWebView2RuntimeVersion;
    for (const std::string& relative : WebView2RuntimeDlls) {
        const fs::path source = proton.defaultPfxDir / runtime / relative;
        const fs::path destination = prefixDir / runtime / relative;
        if (fileExists(destination, false) || !fileExists(source, true)) {
            continue;
        }
        makeDirs(destination.parent_path());
        copyTemplateEntry(source, destination, false);
    }
}

void Prefix::syncWebViewVersionKeys(bool microsoft) {
    if (syncWebViewValues(prefixDir, microsoft)) {
        log("The virtual drive already has a Microsoft browser runtime; leaving it alone, so programs that go "
            "looking for one will use Microsoft's rather than TuxBlox's.");
    }
}

void Prefix::recordShortcutTranslation() {
    setRegKeyValues(prefixDir / "user.reg", "Software\\\\TuxBlox",
                    {{"TranslateWindowsShortcuts",
                      flagBool("tuxbloxTranslateWindowsShortcuts") ? "\"Y\"" : "\"N\""}});
}

void Prefix::recordWebViewMode() {
    const bool microsoft = useMicrosoftWebView();
    setRegKeyValues(prefixDir / "user.reg", "Software\\\\TuxBlox",
                    {{"WebView2", "\"" + webViewModeName() + "\""}});

    if (!microsoft) {
        restoreWebViewRuntime();
        syncWebViewVersionKeys(false);
        return;
    }

    if (!removeFakeWebViewRuntime(prefixDir)) {
        log("Leaving the WebView2 runtime in the virtual drive alone: it is not the one TuxBlox put there.");
        return;
    }
    syncWebViewVersionKeys(true);
}

void Prefix::migrateUserPaths() {
    const std::string account = "drive_c/users/" + accountFolder() + "/";
    const std::array<std::array<std::string, 2>, 3> links = {{
        {account + "Local Settings/Application Data", "../AppData/Local"},
        {account + "Application Data", "./AppData/Roaming"},
        {account + "My Documents", "./Documents"}
    }};

    std::error_code error;
    for (const auto& [relative, target] : links) {
        const fs::path link = prefixDir / relative;
        if (fileExists(link, false)) {
            if (!isSymlink(link)) {
                continue;
            }
            if (fs::read_symlink(link, error) == fs::path(target)) {
                continue;
            }
            fs::remove(link, error);
        }
        makeDirs(link.parent_path());
        fs::create_symlink(target, link, error);
    }
}

void Prefix::canonicaliseRegistryPaths() {
    bool changed = false;
    for (const char* file : {"user.reg", "system.reg", "userdef.reg"}) {
        changed |= canonicaliseRegFile(prefixDir / file);
    }

    if (changed) {
        log("Corrected the capitalisation of the virtual drive's Windows folders");
    }
}

const char *const kPlayStationPads[] = {
    "054C/05C4", // DualShock 4 [CUH-ZCT1x]
    "054C/09CC", // DualShock 4 [CUH-ZCT2x]
    "054C/0BA0", // DualShock 4 wireless adaptor
    "054C/0CE6", // DualSense
    "054C/0DF2", // DualSense Edge
};

// X resources cannot move inside one launch
const std::string& hostResources() {
    static const std::string resources = runHostCmd({"xrdb", "-query"});
    return resources;
}

std::string detectHostSubpixel() {
    std::istringstream lines(hostResources());
    std::string line;
    while (std::getline(lines, line)) {
        if (line.rfind("Xft.rgba:", 0) == 0) {
            return trimmed(line.substr(line.find(':') + 1));
        }
    }
    return "";
}

constexpr int kUnscaledDpi = 96;

int detectHostDpi() {
    std::istringstream lines(hostResources());
    std::string line;
    while (std::getline(lines, line)) {
        if (line.rfind("Xft.dpi:", 0) == 0) {
            const int dpi = std::atoi(trimmed(line.substr(line.find(':') + 1)).c_str());
            if (dpi > 0) {
                return dpi;
            }
        }
    }

    const std::string factor = trimmed(runHostCmd({"gsettings", "get",
            "org.gnome.desktop.interface", "text-scaling-factor"}));
    if (!factor.empty()) {
        const double scale = std::atof(factor.c_str());
        if (scale > 0.0) {
            return static_cast<int>(kUnscaledDpi * scale + 0.5);
        }
    }

    const char* gdkScale = std::getenv("GDK_SCALE");
    if (gdkScale != nullptr) {
        const int scale = std::atoi(gdkScale);
        if (scale > 0) {
            return kUnscaledDpi * scale;
        }
    }
    return 0;
}

std::string logFontValue(const std::string& family, int points) {
    std::array<unsigned char, 92> blob{};

    const int height = -((points * kUnscaledDpi + 36) / 72);
    const unsigned int cellHeight = static_cast<unsigned int>(height);
    const unsigned int weight = 400;
    for (int byte = 0; byte < 4; byte++) {
        blob[byte] = static_cast<unsigned char>((cellHeight >> (byte * 8)) & 0xff);
        blob[16 + byte] = static_cast<unsigned char>((weight >> (byte * 8)) & 0xff);
    }
    blob[23] = 1; // DEFAULT_CHARSET

    for (size_t index = 0; index < family.size() && index < 31; index++) {
        blob[28 + index * 2] = static_cast<unsigned char>(family[index]);
    }

    std::string hex = "hex:";
    char pair[4];
    for (size_t index = 0; index < blob.size(); index++) {
        std::snprintf(pair, sizeof(pair), "%02x", blob[index]);
        hex += pair;
        if (index + 1 < blob.size()) {
            hex += ",";
        }
    }
    return hex;
}

void Prefix::syncHostDpi() {
    const int detected = detectHostDpi();

    if (detected <= kUnscaledDpi) {
        return;
    }

    const int dpi = detected > 480 ? 480 : detected;
    char value[24];
    std::snprintf(value, sizeof(value), "dword:%08x", static_cast<unsigned int>(dpi));

    const bool changed = setRegKeyValues(prefixDir / "user.reg",
            "Control Panel\\\\Desktop", {{"LogPixels", value}});

    if (changed) {
        log("Synced prefix to host interface scale, " + std::to_string(dpi) + " DPI");
    }
}

constexpr const char* kStudioUiFont = "Source Sans Pro";
constexpr int kStudioUiPoints = 9;

void Prefix::syncHostFont() {
    const std::string font = logFontValue(kStudioUiFont, kStudioUiPoints);
    const fs::path userReg = prefixDir / "user.reg";

    bool changed = setRegKeyValues(userReg,
            "Control Panel\\\\Desktop\\\\WindowMetrics",
            {{"MessageFont", font}, {"MenuFont", font}, {"StatusFont", font},
             {"CaptionFont", font}, {"SmCaptionFont", font}, {"IconFont", font}});

    changed |= setRegKeyValues(userReg, "Software\\\\TuxBlox\\\\Fonts\\\\Replacements",
            {{"Segoe UI", "\"Selawik\""}, {"Segoe UI Semibold", "\"Selawik Semibold\""}});

    if (changed) {
        log(std::string("Synced prefix to Studio's interface font, ") + kStudioUiFont);
    }
}

void Prefix::syncFontSmoothing() {
    const std::string layout = detectHostSubpixel();

    const bool striped = layout.empty() || layout == "rgb" || layout == "bgr";
    const std::string type = striped ? "dword:00000002" : "dword:00000001";
    const std::string orientation = (layout == "bgr") ? "dword:00000000" : "dword:00000001";

    const bool changed = setRegKeyValues(prefixDir / "user.reg",
            "Control Panel\\\\Desktop",
            {{"FontSmoothingType", type}, {"FontSmoothingOrientation", orientation}});

    if (changed) {
        log("Synced prefix to host text smoothing " + (layout.empty() ? "rgb" : layout));
    }
}

void Prefix::syncResizeBorder() {
    const bool changed = setRegKeyValues(prefixDir / "user.reg",
            "Control Panel\\\\Desktop\\\\WindowMetrics", {{"PaddedBorderWidth", "\"-120\""}});

    if (changed) {
        log("Widened the prefix window resize border to 8 pixels");
    }
}

void Prefix::syncHaptics() {
    const std::string hidraw = "dword:00000000";

    const fs::path systemReg = prefixDir / "system.reg";
    bool changed = false;
    for (const char *pPad : kPlayStationPads) {
        const std::string key =
                std::string("System\\\\ControlSet001\\\\Services\\\\winebus\\\\Devices\\\\") + pPad;
        if (getRegValue(systemReg, key, "Hidraw") == hidraw) continue;
        changed |= setRegKeyValues(systemReg, key, {{"Hidraw", hidraw}});
    }

    if (changed) {
        log("Enabled controller vibration");
    }
}

void Prefix::syncHostTheme() {
    const std::string scheme = detectHostColorScheme();
    if (scheme.empty()) {
        return;
    }

    if (getRegValue(prefixDir / "user.reg", "Software\\\\TuxBlox\\\\Theme", "Applied") ==
        "\"" + scheme + "\"") {
        return;
    }

    nlohmann::json colors;
    try {
        colors = nlohmann::json::parse(tuxblox_data::find("syscolors.json"));
    } catch (const nlohmann::json::exception& failure) {
        log(std::string("Could not read system colours: ") + failure.what());
        return;
    }
    if (!colors.contains(scheme)) {
        return;
    }

    const fs::path userReg = prefixDir / "user.reg";
    const std::string lightTheme = (scheme == "light") ? "dword:00000001" : "dword:00000000";

    bool changed = setRegKeyValues(userReg,
            "Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Themes\\\\Personalize",
            {{"AppsUseLightTheme", lightTheme}, {"SystemUsesLightTheme", lightTheme}});

    std::map<std::string, std::string> colorValues;
    for (const auto& [name, value] : colors[scheme].items()) {
        colorValues[name] = "\"" + value.get<std::string>() + "\"";
    }

    changed |= setRegKeyValues(userReg, "Control Panel\\\\Colors", colorValues);

    changed |= setRegKeyValues(userReg,
            "Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\ThemeManager\\\\Control Panel\\\\Colors",
            colorValues);

    changed |= setRegKeyValues(userReg,
            "Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\ThemeManager",
            {{"ThemeActive", scheme == "light" ? "\"1\"" : "\"0\""}});

    setRegKeyValues(userReg, "Software\\\\TuxBlox\\\\Theme", {{"Applied", "\"" + scheme + "\""}});

    if (changed) {
        log("Synced prefix to host " + scheme + " theme");
    }
}

void Prefix::setup(Session& session) {
    FileLock::Guard held(prefixLock);

    const std::string oldVersion = readVersion();
    const bool upgraded = !oldVersion.empty() && oldVersion != prefixVersion;

    if (upgraded) {
        log("Prefix was built by TuxBlox " + oldVersion + ", updating it for " + prefixVersion);
        removeTrackedFiles(Removal::KeepAccumulatedState);
        copyTemplatePrefix();
    }

    const bool created = !fileExists(creationGuard, false);
    if (created) {
        makeDirs(prefixDir / "drive_c");
        setDirCasefoldBit(prefixDir / "drive_c");

        copyTemplatePrefix();

        replaceRegValue(prefixDir / "system.reg",
                        "Software\\\\Microsoft\\\\Cryptography", "MachineGuid",
                        "\"" + makeUuid() + "\"");
        ::sync();

        std::ofstream guard(creationGuard);
        guard.close();
        ::sync();
    }

    mergeStrayUsersFolder();
    migrateAccountFolder();
    migrateUserPaths();
    // shortcut: only the template brings lower-case paths
    if (created || upgraded) {
        canonicaliseRegistryPaths();
    }
    linkHostUserFolders();
    linkRobloxData();
    linkTempDir();
    syncHostTheme();
    syncHostDpi();
    syncHostFont();
    syncFontSmoothing();
    syncResizeBorder();
    syncHaptics();

    std::error_code error;
    const fs::path driveC = prefixDir / "dosdevices" / "c:";
    if (!fileExists(driveC, false)) {
        makeDirs(prefixDir / "dosdevices");
        fs::create_symlink("../drive_c", driveC, error);
    }


    const std::string dllCopyPatterns = []() {
        const std::string override = envOrEmpty("TUXBLOX_DLL_COPY");
        return override.empty() ? DefaultDllCopyPatterns : override;
    }();

    std::string configInfo = prefixVersion;
    configInfo += "\n" + proton.fontsDir.string();
    configInfo += "\n" + proton.libDir.string();
    configInfo += "\n" + proton.defaultPfxDir.string();
    configInfo += "\n" + getMtimeStr(proton.defaultPfxDir / "system.reg");
    configInfo += "\n" + std::string(session.graphics.useWineD3D ? "1" : "0");
    configInfo += "\n" + std::string(session.graphics.useDxvkDxgi ? "1" : "0");
    configInfo += "\n" + std::string(session.graphics.useNvapi ? "1" : "0");
    configInfo += "\n" + dllCopyPatterns;

    std::string oldConfigInfo;
    {
        std::ifstream in(configInfoFile);
        if (in) {
            std::stringstream buffer;
            buffer << in.rdbuf();
            oldConfigInfo = buffer.str();
        }
    }

    if (oldVersion != prefixVersion || oldConfigInfo != configInfo) {
        updateBuiltinLibs(dllCopyPatterns);
        std::ofstream out(configInfoFile);
        if (out) {
            out << configInfo;
        }
    }

    recordWebViewMode();
    recordShortcutTranslation();

    writeVersion();
    createFontSymlinks();
    installGraphicsFiles(session.graphics);
}

} // namespace tuxblox
