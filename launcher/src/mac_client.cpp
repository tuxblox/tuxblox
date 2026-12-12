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

#include "mac_client.h"

#include "checksum.h"
#include "install_paths.h"
#include "downloader.h"
#include "mac_signature.h"
#include "prefix_user.h"
#include "roblox_deploy.h"
#include "tar_extract.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
namespace tuxblox::macclient {

namespace {

struct Kind {
    const char* dir;
    const char* identifier;
    const char* installedApp;
    const char* zipApp;
    const char* exe;
    const char* zip;
    const char* binaryType;
};

constexpr Kind kPlayer{"player",        "com.roblox.RobloxPlayer", "Roblox.app", "RobloxPlayer.app",
                       "RobloxPlayer",  "RobloxPlayer.zip",        "MacPlayer"};
constexpr Kind kStudio{"studio",        "com.Roblox.RobloxStudio", "RobloxStudio.app",
                       "RobloxStudio.app", "RobloxStudio",         "RobloxStudioApp.zip",
                       "MacStudio"};

const Kind& kindFor(LaunchTarget target) {
    return target == LaunchTarget::Studio ? kStudio : kPlayer;
}

const std::array<const char*, 3> kSetupHosts = {{
    "https://setup.rbxcdn.com",
    "https://setup-aws.rbxcdn.com",
    "https://setup-ak.rbxcdn.com",
}};

std::string bundleVersion(const fs::path& app) {
    std::ifstream in(app / "Contents" / "Info.plist");
    std::string line;
    while (std::getline(in, line)) {
        if (line.find("CFBundleShortVersionString") == std::string::npos) continue;
        if (!std::getline(in, line)) break;
        const size_t open = line.find("<string>");
        const size_t close = line.rfind("</string>");
        if (open == std::string::npos || close == std::string::npos || close <= open + 8) break;
        return line.substr(open + 8, close - open - 8);
    }
    return std::string();
}

void writeAtomically(const fs::path& path, const std::string& contents) {
    const fs::path temp = path.string() + ".new";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write " + temp.string());
        out << contents;
        out.flush();
        if (!out) throw std::runtime_error("cannot write " + temp.string());
    }
    fs::rename(temp, path);
}

Build buildAt(const fs::path& root, const Kind& kind) {
    const fs::path app = root / kind.installedApp;
    const std::string version = bundleVersion(app);
    return Build{version, version, root.string(), app.string(),
                 (app / "Contents" / "MacOS" / kind.exe).string()};
}

// a version folder would strand the installer's update
void adoptOlderLayout(const fs::path& old, const fs::path& root, const Kind& kind) {
    std::error_code ec;
    if (fs::exists(root / kind.installedApp, ec) || !fs::is_directory(old, ec)) return;
    fs::directory_iterator dir(old, ec), end;
    if (ec) return;
    for (; dir != end; dir.increment(ec)) {
        if (ec) return;
        if (!validUpload(dir->path().filename().string())) continue;
        for (const char* name : {kind.installedApp, kind.zipApp}) {
            const fs::path app = dir->path() / name;
            if (!fs::is_regular_file(app / "Contents" / "MacOS" / kind.exe, ec) || ec) continue;
            fs::create_directories(root, ec);
            fs::rename(app, root / kind.installedApp, ec);
            if (ec) continue;
            fs::remove_all(old, ec);
            return;
        }
    }
}

} // namespace

bool servesTarget(LaunchTarget target) {
    return target == LaunchTarget::Player;
}

bool removeBuild(const std::string& installDir, const std::string&, LaunchTarget target) {
    const fs::path root(clientRoot(installDir, target));
    std::error_code ec;
    fs::remove_all(root / kindFor(target).installedApp, ec);
    return !ec;
}

std::string clientRoot(const std::string& installDir, LaunchTarget) {
    return (fs::path(installDir) / "runtime" / "prefix" / "root" / "Applications").string();
}

std::string recordedChannel(const std::string& installDir, LaunchTarget) {
    const fs::path plist = fs::path(installDir) / "runtime" / "prefix" / "root" / "Users" /
                           hostAccountName() / "Library" / "Preferences" /
                           "com.roblox.RobloxPlayerChannel.plist";
    std::ifstream in(plist);
    std::string line;
    while (std::getline(in, line)) {
        if (line.find("<key>www.roblox.com</key>") == std::string::npos) continue;
        if (!std::getline(in, line)) break;
        const size_t open = line.find("<string>");
        const size_t close = line.rfind("</string>");
        if (open == std::string::npos || close == std::string::npos || close < open + 8) break;
        return line.substr(open + 8, close - open - 8);
    }
    return std::string();
}

std::string guestBundle(LaunchTarget target) {
    return std::string("/Applications/") + kindFor(target).installedApp;
}

std::string guestExecutable(LaunchTarget target) {
    return guestBundle(target) + "/Contents/MacOS/" + kindFor(target).exe;
}


bool validUpload(const std::string& upload) {
    if (upload.rfind("version-", 0) != 0 || upload.size() <= 8) return false;
    return std::all_of(upload.begin() + 8, upload.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    });
}

std::string setupUrl(const std::string& host, const std::string& channel,
                     const std::string& upload, LaunchTarget target) {
    std::string base = host;
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (!channel.empty() && channel != "live" && channel != "production")
        base += "/channel/" + channel + "/common";
    return base + "/mac/" + upload + "-" + kindFor(target).zip;
}

bool installedBuild(const std::string& installDir, Build& out, LaunchTarget target) {
    const fs::path root(clientRoot(installDir, target));
    const Kind& kind = kindFor(target);
    adoptOlderLayout(fs::path(installDir) / "runtime" / kind.dir, root, kind);
    const Build build = buildAt(root, kind);
    std::error_code ec;
    if (!fs::is_regular_file(build.exe, ec) || ec) return false;
    out = build;
    return true;
}

bool hasInstalledClient(const std::string& installDir, LaunchTarget target) {
    Build build;
    return installedBuild(installDir, build, target);
}

// Roblox updates the bundle, so recorded hashes go stale
bool integrityIntact(const std::string& installDir, LaunchTarget target) {
    Build build;
    if (!installedBuild(installDir, build, target)) return false;
    return verifyAppSignature(build.app, kindFor(target).identifier).empty();
}

namespace {

bool fetchVersion(const std::string& channel, std::string& upload, std::string& version,
                  std::string& error, const Kind& kind) {
    try {
        const std::string json = fetchClientVersionJson(kind.binaryType, normalizeChannel(channel));
        upload = parseClientVersionHash(json);
        version = parseClientVersionNumber(json);
    } catch (const std::exception& e) {
        error = std::string("cannot get the current version: ") + e.what();
        return false;
    }
    if (!validUpload(upload)) {
        error = "Roblox returned an invalid version identifier";
        return false;
    }
    return true;
}

bool downloadZip(const fs::path& root, const std::string& channel, const std::string& upload,
                 const std::function<void(uint64_t, uint64_t)>& onProgress, std::string& error,
                 LaunchTarget target, const std::atomic<bool>* cancel) {
    const fs::path zip = root / (upload + ".zip");
    for (const char* host : kSetupHosts) {
        const DownloadOutcome outcome = downloadFile(
            setupUrl(host, normalizeChannel(channel), upload, target), zip.string(), onProgress,
            cancel);
        std::error_code ec;
        if (outcome.result == DownloadResult::Ok && fs::is_regular_file(zip, ec) &&
            fs::file_size(zip, ec) > 0)
            return true;
        if (cancel && cancel->load()) break;
    }
    error = "cannot download the Roblox client";
    return false;
}

bool stageAndVerify(const fs::path& root, const std::string& upload, const std::string& version,
                    Build& staged, std::string& error, const Kind& kind) {
    std::error_code ec;
    const fs::path staging = root / (upload + ".partial");
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    if (ec) {
        error = "cannot create the staging directory";
        return false;
    }
    try {
        extractZip((root / (upload + ".zip")).string(), staging.string());
    } catch (const std::exception& e) {
        fs::remove_all(staging, ec);
        error = std::string("cannot unpack the client: ") + e.what();
        return false;
    }

    const fs::path app = staging / kind.zipApp;
    staged = Build{upload, version, staging.string(), app.string(),
                   (app / "Contents" / "MacOS" / kind.exe).string()};
    auto refuse = [&](const std::string& why) {
        fs::remove_all(staging, ec);
        error = why;
        return false;
    };
    if (!fs::is_regular_file(app / "Contents" / "Info.plist"))
        return refuse("the downloaded bundle has no Info.plist");
    const std::string reason = verifyAppSignature(staged.app, kind.identifier);
    if (!reason.empty()) return refuse("client signature refused: " + reason);
    return true;
}

bool installVerified(const fs::path& root, const Build& staged, const Kind& kind,
                     std::string& error) {
    std::error_code ec;
    const fs::path dest = root / kind.installedApp;
    try {
        fs::create_directories(root, ec);
        fs::remove_all(dest, ec);
        fs::rename(staged.app, dest);
    } catch (const std::exception& e) {
        error = std::string("cannot install the verified client: ") + e.what();
        return false;
    }
    fs::remove_all(staged.dir, ec);
    return true;
}

} // namespace

EnsureResult ensureCurrent(const std::string& installDir, const std::string& channel,
                           const std::function<void(uint64_t, uint64_t)>& onProgress,
                           LaunchTarget target, bool force, const std::atomic<bool>* cancel) {
    EnsureResult result;
    const Kind& kind = kindFor(target);
    const fs::path root(clientRoot(installDir, target));
    std::string error;

    Build current;
    if (!force && installedBuild(installDir, current, target) &&
        integrityIntact(installDir, target)) {
        result.ok = true;
        result.build = current;
        return result;
    }
    std::string upload, version;
    if (!fetchVersion(channel, upload, version, error, kind)) {
        result.error = error;
        return result;
    }

    std::error_code ec;
    const fs::path stage = fs::path(installDir) / "runtime" / "client-download";
    fs::create_directories(stage, ec);
    if (ec) {
        result.error = "cannot create the download directory";
        return result;
    }

    if (!downloadZip(stage, channel, upload, onProgress, error, target, cancel)) {
        fs::remove_all(stage, ec);
        result.error = error;
        return result;
    }
    Build staged;
    if (!stageAndVerify(stage, upload, version, staged, error, kind)) {
        fs::remove_all(stage, ec);
        result.error = error;
        return result;
    }
    if (!installVerified(root, staged, kind, error)) {
        fs::remove_all(stage, ec);
        result.error = error;
        return result;
    }
    fs::remove_all(stage, ec);

    result.ok = true;
    result.build = buildAt(root, kind);
    return result;
}

std::string writeAppSettings(const Build& build, const std::string& settingsJson) {
    std::error_code ec;
    const fs::path dir = fs::path(build.exe).parent_path() / "ClientSettings";
    fs::create_directories(dir, ec);
    if (ec) return "cannot create ClientSettings";
    try {
        writeAtomically(dir / "ClientAppSettings.json", settingsJson);
    } catch (const std::exception& e) {
        return e.what();
    }
    return std::string();
}

std::string resolveRosemary(const std::string& installDir) {
    return compatDirUnder(installDir) + "/rosemary";
}

std::vector<std::string> clientLaunchArgs(const std::string& executable,
                                          const std::string& deepLink) {
    std::vector<std::string> args{"run", executable};
    if (deepLink.empty()) return args;
    if (deepLink.front() == '/') {
        args.push_back(deepLink);
        return args;
    }
    args.push_back("-protocolString");
    args.push_back(deepLink);
    return args;
}

std::string guestPathFor(const std::string& hostPath) {
    std::error_code ec;
    const fs::path canonical = fs::canonical(hostPath, ec);
    if (ec) return std::string();
    return "/Volumes/Host" + canonical.generic_string();
}

} // namespace tuxblox::macclient
