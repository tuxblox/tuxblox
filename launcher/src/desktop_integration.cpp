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

#include "desktop_integration.h"
#include "tuxblox_logo_png.h" // generated at build time: kTuxbloxLogoPng[], kTuxbloxLogoPngLen
#include "container_env.h"
#include "install_paths.h"
#include "settings.h"
#include "packaged_form.h"
#include "version.h"
#include "versions_manifest.h"
#include "wine_shortcut_export.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <sys/wait.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

std::vector<std::string> xdgDirList(const char* pVariable, const std::string& fallback) {
    const char* value = std::getenv(pVariable);
    const std::string dirs = (value != nullptr && value[0] != '\0') ? value : fallback;

    std::vector<std::string> out;
    size_t at = 0;
    while (at <= dirs.size()) {
        const size_t colon = dirs.find(':', at);
        const std::string dir = dirs.substr(at, colon == std::string::npos ? std::string::npos : colon - at);
        if (!dir.empty()) out.push_back(dir);
        if (colon == std::string::npos) break;
        at = colon + 1;
    }
    return out;
}

std::string xdgHomeDir(const char* pVariable, const char* pDefaultSuffix) {
    const char* value = std::getenv(pVariable);
    if (value != nullptr && value[0] != '\0') return value;
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') return "";
    return std::string(home) + pDefaultSuffix;
}

std::vector<std::string> mimeappsCandidatePaths() {
    std::vector<std::string> paths;

    std::vector<std::string> prefixes;
    for (const std::string& desktop : xdgDirList("XDG_CURRENT_DESKTOP", "")) {
        std::string lowered = desktop;
        for (char& c : lowered) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        prefixes.push_back(lowered + "-");
    }
    prefixes.push_back("");

    const std::string configHome = xdgHomeDir("XDG_CONFIG_HOME", "/.config");
    const std::string dataHome = xdgHomeDir("XDG_DATA_HOME", "/.local/share");
    for (const std::string& prefix : prefixes) {
        if (!configHome.empty()) paths.push_back(configHome + "/" + prefix + "mimeapps.list");
        if (!dataHome.empty()) paths.push_back(dataHome + "/applications/" + prefix + "mimeapps.list");
    }
    for (const std::string& prefix : prefixes) {
        for (const std::string& dir : xdgDirList("XDG_CONFIG_DIRS", "/etc/xdg")) {
            paths.push_back(dir + "/" + prefix + "mimeapps.list");
        }
        for (const std::string& dir : xdgDirList("XDG_DATA_DIRS", "/usr/local/share:/usr/share")) {
            paths.push_back(dir + "/applications/" + prefix + "mimeapps.list");
        }
    }
    return paths;
}

std::string readWholeFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return "";
    std::ostringstream out;
    out << file.rdbuf();
    return out.str();
}

struct SchemeHandler {
    const char* desktopId;
    const char* name;
    const char* mimeTypeLine;
    std::vector<const char*> schemes;
};

const std::vector<SchemeHandler>& installedHandlers() {
    static const std::vector<SchemeHandler> handlers = {
        {"tuxblox-player-handler.desktop", "TuxBlox Player",
         "x-scheme-handler/roblox;x-scheme-handler/roblox-player;",
         {"x-scheme-handler/roblox", "x-scheme-handler/roblox-player"}},
        {"tuxblox-studio-handler.desktop", "TuxBlox Studio",
         "x-scheme-handler/roblox-studio;x-scheme-handler/roblox-studio-auth;",
         {"x-scheme-handler/roblox-studio", "x-scheme-handler/roblox-studio-auth"}},
    };
    return handlers;
}

void runCommandBestEffort(const std::vector<std::string>& argv) {
    std::vector<char*> cargv;
    cargv.reserve(argv.size() + 1);
    for (const auto& a : argv) cargv.push_back(const_cast<char*>(a.c_str()));
    cargv.push_back(nullptr);

    int devnull = open("/dev/null", O_WRONLY | O_CLOEXEC);

    pid_t pid = fork();
    if (pid < 0) {
        if (devnull >= 0) close(devnull);
        return;
    }
    if (pid == 0) {
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
        }
        execvp(cargv[0], cargv.data());
        _exit(127);
    }
    if (devnull >= 0) close(devnull);
    std::chrono::milliseconds waited{0};
    std::chrono::milliseconds step{1};
    while (waited < std::chrono::milliseconds(3000)) {
        int status = 0;
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid || r < 0) return;
        std::this_thread::sleep_for(step);
        waited += step;
        step = std::min(step * 2, std::chrono::milliseconds(100));
    }
}

std::string effectiveDefaultFor(const std::string& mimeType) {
    for (const std::string& path : mimeappsCandidatePaths()) {
        const std::string current = explicitDefaultFor(readWholeFile(path), mimeType);
        if (!current.empty()) return current;
    }
    return std::string();
}

class AssociationClaims {
public:
    void want(const std::string& mimeType, const std::string& desktopId) {
        const std::string current = effectiveDefaultFor(mimeType);
        if (current == desktopId) return;
        if (!shouldClaimAssociation(current)) return;
        pending_[desktopId].push_back(mimeType);
    }

    void apply() {
        for (const auto& [desktopId, types] : pending_) {
            std::vector<std::string> argv = {"xdg-mime", "default", desktopId};
            argv.insert(argv.end(), types.begin(), types.end());
            runCommandBestEffort(argv);
        }
        pending_.clear();
    }

private:
    std::map<std::string, std::vector<std::string>> pending_;
};

const std::vector<const char*>& placeFileMimeTypes() {
    static const std::vector<const char*> types = {
        "application/x-roblox-place",      // .rbxl
        "application/x-roblox-place+xml",  // .rbxlx
        "application/x-roblox-model",      // .rbxm and .rbxmx
        "application/x-roblox-archive",    // .rbx
    };
    return types;
}

const char kPlaceFileMimeTypeLine[] =
    "application/x-roblox-place;application/x-roblox-place+xml;"
    "application/x-roblox-model;application/x-roblox-archive;";

} // namespace

std::string explicitDefaultFor(const std::string& mimeappsText, const std::string& mimeType) {
    bool inDefaults = false;
    size_t at = 0;
    while (at < mimeappsText.size()) {
        const size_t eol = mimeappsText.find('\n', at);
        std::string line = mimeappsText.substr(at, eol == std::string::npos ? std::string::npos : eol - at);
        at = eol == std::string::npos ? mimeappsText.size() : eol + 1;

        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line.front() == '#') continue;

        if (line.front() == '[') {
            inDefaults = line == "[Default Applications]";
            continue;
        }
        if (!inDefaults) continue;

        const size_t equals = line.find('=');
        if (equals == std::string::npos || line.compare(0, equals, mimeType) != 0) continue;

        std::string value = line.substr(equals + 1);
        const size_t semicolon = value.find(';');
        if (semicolon != std::string::npos) value = value.substr(0, semicolon);
        while (!value.empty() && value.front() == ' ') value.erase(value.begin());
        while (!value.empty() && value.back() == ' ') value.pop_back();
        if (!value.empty()) return value;
    }
    return "";
}

std::vector<std::string> schemesToClaim(bool playerInstalled, bool studioInstalled) {
    std::vector<std::string> wanted;
    for (const auto& handler : installedHandlers()) {
        const bool player = std::string(handler.desktopId) == "tuxblox-player-handler.desktop";
        if (player ? !playerInstalled : !studioInstalled) continue;
        for (const char* scheme : handler.schemes) wanted.push_back(scheme);
    }
    return wanted;
}

bool shouldClaimPlaceFiles(bool studioInstalled) {
    return studioInstalled;
}

bool shouldClaimAssociation(const std::string& currentDefault) {
    return currentDefault != "tuxblox-player-dev.desktop" &&
           currentDefault != "tuxblox-studio-dev.desktop";
}

bool handlerServesLaunch(const std::string& desktopId, bool studioLaunch) {
    if (desktopId == "tuxblox-player-handler.desktop") return true;
    return studioLaunch;
}

std::string launcherNamedByEntry(const std::string& execLine) {
    const size_t equals = execLine.find('=');
    std::string value = equals == std::string::npos ? execLine : execLine.substr(equals + 1);
    while (!value.empty() && value.front() == ' ') value.erase(0, 1);
    if (value.empty()) return std::string();

    if (value.front() == '"') {
        const size_t close = value.find('"', 1);
        return close == std::string::npos ? std::string() : value.substr(1, close - 1);
    }
    const size_t space = value.find(' ');
    return space == std::string::npos ? value : value.substr(0, space);
}

bool entriesOwnedByAnother(const std::string& entryText, const std::string& launcherExePath,
                           const std::function<bool(const std::string&)>& exists) {
    if (launcherExePath.empty()) return false;

    size_t at = 0;
    while (at < entryText.size()) {
        const size_t eol = entryText.find('\n', at);
        const std::string line = entryText.substr(at, eol == std::string::npos ? std::string::npos : eol - at);
        at = eol == std::string::npos ? entryText.size() : eol + 1;
        if (line.compare(0, 5, "Exec=") != 0) continue;

        const std::string named = launcherNamedByEntry(line);
        if (named.empty() || named == launcherExePath) return false;
        return exists(named);
    }
    return false;
}

static bool anotherInstallOwnsEntries(const std::string& launcherExePath) {
    const char *home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') return false;
    const std::string entry =
        readWholeFile(std::string(home) + "/.local/share/applications/tuxblox-launcher.desktop");
    return entriesOwnedByAnother(entry, launcherCommandPath(launcherExePath), [](const std::string& path) {
        std::error_code error;
        return fs::exists(path, error) && !error;
    });
}

std::string launcherCommandPath(const std::string& launcherExePath) {
    if (packagedForm() != PackagedForm::AppImage) return launcherExePath;
    const char* image = std::getenv("APPIMAGE");
    return image != nullptr && image[0] != '\0' ? std::string(image) : launcherExePath;
}

static bool runningFromInstall(const std::string& launcherExePath) {
    if (packagedForm() == PackagedForm::AppImage) return true; // its mount never equals its root
    if (launcherExePath.empty()) return true; // nothing to compare against, behave as before

    try {
        std::error_code error;
        const std::filesystem::path own = std::filesystem::path(launcherExePath).parent_path();
        const std::filesystem::path root = installDir(); // throws only if it can read neither /proc/self/exe nor HOME
        if (own.empty() || root.empty()) return true;
        if (own == root) return true;

        const bool same = std::filesystem::equivalent(own, root, error);
        return !error && same;
    } catch (const std::exception&) {
        return true; // this step is best-effort, and an unanswerable question is not a reason to skip it
    }
}

void writeDesktopEntries(const std::string& launcherExePath) {
    if (!runningFromInstall(launcherExePath) || anotherInstallOwnsEntries(launcherExePath)) return;
    const std::string command = launcherCommandPath(launcherExePath);
    try {
        const char* home = std::getenv("HOME");
        if (!home || home[0] == '\0') return;
        const std::string appsDir = std::string(home) + "/.local/share/applications";

        static const char* kIconSizes[] = {"16x16", "24x24", "32x32", "48x48",
                                            "64x64", "96x96", "128x128", "256x256"};
        for (const char* size : kIconSizes) {
            const std::string iconThemeDir =
                std::string(home) + "/.local/share/icons/hicolor/" + size + "/apps";
            std::error_code ec;
            fs::create_directories(iconThemeDir, ec);
            if (ec) return;
            std::ofstream iconFile(iconThemeDir + "/tuxblox.png", std::ios::binary);
            if (!iconFile) return;
            iconFile.write(reinterpret_cast<const char*>(kTuxbloxLogoPng),
                            static_cast<std::streamsize>(kTuxbloxLogoPngLen));
            if (!iconFile) return;
        }

        std::error_code ec;
        fs::create_directories(appsDir, ec);
        if (ec) return;

        // main entry, with quick-launch/documentation Desktop Actions.
        {
            std::ofstream f(appsDir + "/tuxblox-launcher.desktop");
            if (!f) return;
            f <<
                "[Desktop Entry]\n"
                "Type=Application\n"
                "Name=TuxBlox\n"
                "Comment=Roblox on Linux\n"
                "GenericName=Roblox Client\n"
                "Keywords=Roblox;Player;Studio;Game;Wine;\n"
                "Exec=\"" << command << "\"\n"
                "Icon=tuxblox\n"
                "Terminal=false\n"
                "StartupWMClass=tuxblox-launcher\n"
                "Categories=Game;\n"
                "Actions=Documentation;\n"
                "\n"
                "[Desktop Action Documentation]\n"
                "Name=Documentation\n"
                "Exec=xdg-open https://tuxblox.net/docs\n";
        }

        // URL-scheme handler entries (not shown in app grids).
        for (const auto& h : installedHandlers()) {
            std::ofstream f(appsDir + "/" + h.desktopId);
            if (!f) return;
            f <<
                "[Desktop Entry]\n"
                "Type=Application\n"
                "Name=" << h.name << "\n"
                "Exec=\"" << command << "\" %u\n"
                "Icon=tuxblox\n"
                "NoDisplay=true\n"
                "Terminal=false\n"
                "MimeType=" << h.mimeTypeLine << "\n";
        }

        {
            const std::string mimePackagesDir = std::string(home) + "/.local/share/mime/packages";
            std::error_code mimeEc;
            fs::create_directories(mimePackagesDir, mimeEc);
            if (!mimeEc) {
                std::ofstream f(mimePackagesDir + "/tuxblox-roblox-place.xml");
                if (f) {
                    f <<
                        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        "<mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">\n"
                        "  <mime-type type=\"application/x-roblox-place\">\n"
                        "    <comment>Roblox Place</comment>\n"
                        "    <icon name=\"tuxblox-roblox-studio\"/>\n"
                        "    <generic-icon name=\"tuxblox\"/>\n"
                        "    <glob pattern=\"*.rbxl\"/>\n"
                        "  </mime-type>\n"
                        "  <mime-type type=\"application/x-roblox-place+xml\">\n"
                        "    <comment>Roblox Place (XML)</comment>\n"
                        "    <icon name=\"tuxblox-roblox-studio\"/>\n"
                        "    <generic-icon name=\"tuxblox\"/>\n"
                        "    <sub-class-of type=\"text/xml\"/>\n"
                        "    <glob pattern=\"*.rbxlx\"/>\n"
                        "  </mime-type>\n"
                        "  <mime-type type=\"application/x-roblox-model\">\n"
                        "    <comment>Roblox Model</comment>\n"
                        "    <icon name=\"tuxblox-roblox-studio\"/>\n"
                        "    <generic-icon name=\"tuxblox\"/>\n"
                        "    <glob pattern=\"*.rbxm\"/>\n"
                        "    <glob pattern=\"*.rbxmx\"/>\n"
                        "  </mime-type>\n"
                        "  <mime-type type=\"application/x-roblox-archive\">\n"
                        "    <comment>Roblox Archive</comment>\n"
                        "    <icon name=\"tuxblox-roblox-studio\"/>\n"
                        "    <generic-icon name=\"tuxblox\"/>\n"
                        "    <sub-class-of type=\"application/zip\"/>\n"
                        "    <glob pattern=\"*.rbx\"/>\n"
                        "  </mime-type>\n"
                        "</mime-info>\n";
                }
            }
        }

        {
            std::ofstream f(appsDir + "/tuxblox-studio-place.desktop");
            if (!f) return;
            f <<
                "[Desktop Entry]\n"
                "Type=Application\n"
                "Name=Roblox Studio\n"
                "Comment=via TuxBlox\n"
                "Exec=\"" << command << "\" --open-file %f\n"
                "Icon=tuxblox\n"
                "NoDisplay=true\n"
                "Terminal=false\n"
                "MimeType=" << kPlaceFileMimeTypeLine << "\n";
        }

        {
            std::error_code rmEc;
            fs::remove(appsDir + "/tuxblox-url-handler.desktop", rmEc);
            fs::remove(appsDir + "/tuxblox-roblox-handler.desktop", rmEc);
        }
    } catch (...) {
        // best-effort -- must never fail an otherwise-working launch.
    }
}

void claimLaunchAssociations(const std::string& installDir, LaunchTarget target) {
    if (isFlatpak()) return;
    if (std::getenv("TUXBLOX_SKIP_XDG_MIME")) return;
    if (!loadSettings(installDir).setDefaultHandler) return;

    try {
        AssociationClaims claims;
        for (const auto& h : installedHandlers()) {
            if (!handlerServesLaunch(h.desktopId, target == LaunchTarget::Studio)) continue;
            for (const char* scheme : h.schemes) claims.want(scheme, h.desktopId);
        }
        if (target == LaunchTarget::Studio) {
            for (const char* mimeType : placeFileMimeTypes()) {
                claims.want(mimeType, "tuxblox-studio-place.desktop");
            }
        }
        claims.apply();
    } catch (...) {
        // best-effort -- must never fail an otherwise-working launch.
    }
}

void ensureDesktopIntegration(const std::string& launcherExePath, const std::string& installDir) {
    if (isFlatpak()) return;
    if (!runningFromInstall(launcherExePath) || anotherInstallOwnsEntries(launcherExePath)) return;
    writeDesktopEntries(launcherExePath);

    try {
        const char* home = std::getenv("HOME");
        if (!home || home[0] == '\0') return;
        const std::string appsDir = std::string(home) + "/.local/share/applications";

        exportPrefixShortcuts(installDir, launcherExePath);

        if (!std::getenv("TUXBLOX_SKIP_XDG_MIME")) { // escape hatch for sandboxed test/CI runs
            AssociationClaims claims;
            if (loadSettings(installDir).setDefaultHandler) {
                const VersionsManifest versions = loadInstalledVersions(installDir);
                const std::vector<std::string> wanted = schemesToClaim(
                    !versions.player.installed.empty(), !versions.studio.installed.empty());
                for (const auto& h : installedHandlers()) {
                    for (const char* scheme : h.schemes) {
                        if (std::find(wanted.begin(), wanted.end(), scheme) == wanted.end()) continue;
                        claims.want(scheme, h.desktopId);
                    }
                }
                if (shouldClaimPlaceFiles(!versions.studio.installed.empty())) {
                    for (const char* mimeType : placeFileMimeTypes()) {
                        claims.want(mimeType, "tuxblox-studio-place.desktop");
                    }
                }
            }

            // The types have to be in the database before anything can be made their default, and
            // the file icons need them there whether or not TuxBlox asks to open them.
            runCommandBestEffort({"update-mime-database", std::string(home) + "/.local/share/mime"});
            claims.apply();
            runCommandBestEffort({"update-desktop-database", appsDir});

            runCommandBestEffort({"gtk-update-icon-cache", std::string(home) + "/.local/share/icons/hicolor"});
        }

        if (isInsideDistrobox()) {
            runCommandBestEffort({"distrobox-export", "--app", "tuxblox-launcher"});
            for (const auto& h : installedHandlers()) {
                std::string exportId = h.desktopId;
                exportId.erase(exportId.size() - std::string(".desktop").size());
                runCommandBestEffort({"distrobox-export", "--app", exportId});
            }

            for (const char* exportId :
                 {"tuxblox-roblox-studio", "tuxblox-roblox-player", "tuxblox-studio-place"}) {
                runCommandBestEffort({"distrobox-export", "--app", exportId});
            }
        }
    } catch (...) {
        // best-effort -- must never fail an otherwise-working launch.
    }
}

} // namespace tuxblox
