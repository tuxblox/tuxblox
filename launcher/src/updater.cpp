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

#include "updater.h"
#include "i18n.h"
#include "checksum.h"
#include "tar_extract.h"
#include "downloader.h"
#include "install_paths.h"
#include "manifest.h"
#include "release_file.h"
#include "update_decision.h"
#include "release_stamp.h"
#include "version.h"
#include "settings.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

std::string resolveInstallDir(const std::string& override) {
    return override.empty() ? installDir() : override;
}

} // namespace

double downloadProgressFraction(uint64_t now, uint64_t total, uint64_t manifestSize) {
    uint64_t effectiveTotal = total > 0 ? total : manifestSize;
    return effectiveTotal > 0 ? static_cast<double>(now) / static_cast<double>(effectiveTotal) : 0.0;
}

ReplaceAppImageResult replaceRunningAppImage(const ReleaseFile& release, const std::string& baseUrl,
                                              const std::atomic<bool>* cancel,
                                              const UpdateProgressFn& onProgress) {
    auto report = [&](UpdatePhase phase, double fraction, const std::string& err = "") {
        if (onProgress) onProgress({phase, fraction, err});
    };

    const char* image = std::getenv("APPIMAGE");
    if (image == nullptr || image[0] == '\0') return {false, true, ""};

    const fs::path imagePath(image);
    const fs::path holder = imagePath.parent_path();
    if (::access(holder.c_str(), W_OK) != 0) return {false, true, ""};

    // Anyone who can write the directory could swap the staging file for a symlink between the
    // download and the rename, so a directory shared with other accounts is not self-updated.
    struct stat holderStat {};
    if (::stat(holder.c_str(), &holderStat) != 0) return {false, true, ""};
    if (holderStat.st_uid != ::getuid() || (holderStat.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        return {false, true, ""};
    }

    const auto entry = release.components.find("appimage");
    if (entry == release.components.end() || !entry->second.x86_64.has_value()) {
        const std::string err = i18n::trf("Release {0} publishes no AppImage to update to.", {release.release});
        report(UpdatePhase::Error, 0.0, err);
        return {false, false, err};
    }
    const ComponentBytes& wanted = *entry->second.x86_64;

    std::error_code ec;
    if (fs::exists(imagePath, ec) && !ec) {
        try {
            if (sha256File(imagePath.string()) == wanted.sha256) {
                report(UpdatePhase::UpToDate, 1.0);
                return {true, false, ""};
            }
        } catch (const std::exception&) {
            // unreadable, so treat it as needing replacement
        }
    }

    report(UpdatePhase::PreparingUpdater, 0.0);
    const std::string newPath = imagePath.string() + ".new";

    // O_EXCL and O_NOFOLLOW so the download cannot be aimed somewhere else through a planted link.
    fs::remove(newPath, ec);
    const int staged = ::open(newPath.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
    if (staged < 0) {
        const std::string err = i18n::trf("Could not make room for the update: {0}", {std::strerror(errno)});
        report(UpdatePhase::Error, 0.0, err);
        return {false, false, err};
    }
    ::close(staged);

    // The release's own path, never an address built from the component layout: a packaged form is
    // not in that table and asking it to build one throws.
    std::vector<std::string> urls;
    for (const std::string& base : componentBaseUrls(baseUrl)) {
        const std::string said = publishedUrl(base, wanted.path);
        if (!said.empty()) urls.push_back(said);
    }
    if (urls.empty()) {
        const std::string err = i18n::trf("Release {0} does not say where its AppImage is.", {release.release});
        report(UpdatePhase::Error, 0.0, err);
        return {false, false, err};
    }

    DownloadOutcome outcome;
    for (const std::string& from : urls) {
        outcome = downloadFile(from, newPath, [&](uint64_t now, uint64_t total) {
            report(UpdatePhase::PreparingUpdater, downloadProgressFraction(now, total, wanted.size));
        }, cancel);
        if (outcome.result != DownloadResult::Failed) break;
    }
    if (outcome.result == DownloadResult::Cancelled) {
        fs::remove(newPath, ec);
        report(UpdatePhase::Idle, 0.0);
        return {};
    }
    if (outcome.result == DownloadResult::Failed) {
        fs::remove(newPath, ec);
        const std::string err = i18n::trf("Downloading the update failed: {0}", {outcome.errorMessage});
        report(UpdatePhase::Error, 0.0, err);
        return {false, false, err};
    }

    if (sha256File(newPath) != wanted.sha256) {
        fs::remove(newPath, ec);
        const std::string err = i18n::tr("Update checksum mismatch");
        report(UpdatePhase::Error, 0.0, err);
        return {false, false, err};
    }

    chmod(newPath.c_str(), 0755);
    fs::rename(newPath, imagePath, ec);
    if (ec) {
        fs::remove(newPath, ec);
        const std::string err = i18n::trf("Replacing TuxBlox failed: {0}", {ec.message()});
        report(UpdatePhase::Error, 0.0, err);
        return {false, false, err};
    }

    report(UpdatePhase::UpToDate, 1.0);
    return {true, false, ""};
}

bool flatpakBundleBehind(const ReleaseFile& release, const std::string& installDir) {
    for (const char* name : {"launcher", "studio-mcp", "compat"}) {
        const auto entry = release.components.find(name);
        if (entry == release.components.end()) continue;
        const std::optional<std::string> have = readComponentVersion(componentsDir(installDir), name);
        if (!have.has_value()) continue;
        if (compareDottedVersions(*have, entry->second.version) < 0) return true;
    }
    return false;
}

EnsureInstallerResult ensureInstallerBinary(const ReleaseFile& release, const std::string& baseUrl,
                                             const std::string& dir,
                                             const std::atomic<bool>* cancel,
                                             const UpdateProgressFn& onProgress) {
    auto report = [&](UpdatePhase phase, double fraction, const std::string& err = "") {
        if (onProgress) onProgress({phase, fraction, err});
    };

    const auto entry = release.components.find("installer");
    if (entry == release.components.end() || !entry->second.x86_64.has_value()) {
        const std::string err = i18n::trf("Release {0} publishes no updater to hand over to.", {release.release});
        report(UpdatePhase::Error, 0.0, err);
        return {false, "", err};
    }
    const ComponentBytes& wanted = *entry->second.x86_64;

    report(UpdatePhase::PreparingUpdater, 0.0);
    const std::string installerPath = dir + "/TuxBloxInstaller";

    // Re-fetch the installer only if it's missing or stale relative to the
    // manifest -- a bare "is it there" check isn't enough, since the
    // installer artifact itself can change independently of requiredVersion
    // (a re-upload of the same release's installer binary, for instance).
    bool needsFetch = true;
    if (fs::exists(installerPath)) {
        try {
            needsFetch = (sha256File(installerPath) != wanted.sha256);
        } catch (const std::exception&) {
            needsFetch = true; // unreadable/corrupt -- treat as missing
        }
    }

    if (needsFetch) {
        const std::string newPath = installerPath + ".new";
        auto download = [&](const std::string& from) {
            return downloadFile(from, newPath, [&](uint64_t now, uint64_t total) {
                // Some CDN configurations (chunked responses) don't report a
                // Content-Length, leaving curl's `total` at 0 for the whole
                // transfer -- fall back to the manifest's declared size
                // (fetched and verified before this step runs) so the bar
                // still advances instead of sitting at 0% until it jumps to
                // 100%.
                report(UpdatePhase::PreparingUpdater, downloadProgressFraction(now, total, wanted.size));
            }, cancel);
        };

        DownloadOutcome dlOutcome;
        for (const std::string& from : componentUrls(componentBaseUrls(baseUrl), release, "installer", hostArch())) {
            dlOutcome = download(from);
            if (dlOutcome.result != DownloadResult::Failed) break;
        }

        if (dlOutcome.result == DownloadResult::Cancelled) {
            report(UpdatePhase::Idle, 0.0);
            return {};
        }
        if (dlOutcome.result == DownloadResult::Failed) {
            std::string err = i18n::trf("Downloading updater failed: {0}", {dlOutcome.errorMessage});
            report(UpdatePhase::Error, 0.0, err);
            return {false, "", err};
        }

        std::string actualSha = sha256File(newPath);
        if (actualSha != wanted.sha256) {
            fs::remove(newPath);
            const std::string err = i18n::tr("Updater checksum mismatch");
            report(UpdatePhase::Error, 0.0, err);
            return {false, "", err};
        }

        chmod(newPath.c_str(), 0755);
        std::error_code renameEc;
        fs::rename(newPath, installerPath, renameEc);
        if (renameEc) {
            fs::remove(newPath);
            std::string err = i18n::trf("Failed to install updater: {0}", {renameEc.message()});
            report(UpdatePhase::Error, 0.0, err);
            return {false, "", err};
        }
    } else {
        chmod(installerPath.c_str(), 0755);
    }

    return {true, installerPath, ""};
}

std::vector<ComponentVersion> readComponentVersions(const std::string& installDir) {
    const std::string componentsRoot = componentsDir(installDir);
    std::vector<ComponentVersion> components;
    for (const std::string& name : componentNames()) {
        // The launcher is the one asking; runUpdateCheck() supplies its entry, because which
        // binary answers for it depends on which install is being judged.
        if (name == "launcher") continue;
        components.push_back({name, componentLayout(name)->displayName, "",
                               readComponentIdentity(componentsRoot, name).value_or("")});
    }
    return components;
}

std::string writeReleaseHandoff(const std::string& installDir, const std::string& releaseJson) {
    const std::string path = installDir + "/.release-incoming.json";
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return i18n::tr("TuxBlox could not write to its own folder");
    out << releaseJson;
    out.flush();
    if (!out) return i18n::tr("writing the update details failed, which usually means the disk is full");
    return "";
}

UpdateResult runUpdateCheck(const std::string& baseUrl,
                             const std::string& channel,
                             const std::string& namedRelease,
                             const UpdateProgressFn& onProgress,
                             const std::atomic<bool>* cancel,
                             const std::string& installDirOverride) {
    auto report = [&](UpdatePhase phase, double fraction, const std::string& err = "") {
        if (onProgress) onProgress({phase, fraction, err});
    };

    report(UpdatePhase::CheckingManifest, 0.0);

    UpdateResult result;
    try {
        try {
            result.releaseJson = fetchManifestJson(releaseFileUrl(baseUrl, channel, namedRelease), cancel);
        } catch (const std::exception&) {
            // Including a 404: the edge not having a release file is not evidence the release does
            // not exist, only that the edge could not produce it.
            if (baseUrl != releasesEdgeUrl()) throw;
            fprintf(stderr, "TuxBlox: %s did not serve release %s; asking %s instead\n",
                    baseUrl.c_str(), namedRelease.c_str(), releasesOriginUrl().c_str());
            result.releaseJson = fetchManifestJson(
                releaseFileUrl(releasesOriginUrl(), channel, namedRelease), cancel);
        }
        result.release = parseReleaseFile(result.releaseJson);
    } catch (const std::exception& e) {
        // A pointer naming a release whose file is not there is a broken CDN, not a reason to
        // replace a working install.
        report(UpdatePhase::Error, 0.0, e.what());
        return {};
    }

    const std::string dir = resolveInstallDir(installDirOverride);
    // Read once: two reads could disagree if the file changed in between, and this decides whether
    // the install is replaced.
    const Settings settings = loadSettings(dir);

    InstallState state;
    const std::vector<ComponentVersion> installed = readComponentVersions(dir);
    for (const ComponentVersion& component : installed) {
        if (!component.version.empty()) state.installedIdentities[component.component] = component.version;
    }
    // The install being judged is the one at `dir`, which is not always the one running:
    // $TUXBLOX_ROOT points this launcher at another install, and judging that install by the
    // version of the binary that happens to be executing made every such launch read as
    // incoherent -- a forced repair that repaired nothing and re-exec'd a different binary, on
    // every launch. Asking the running binary is only a shortcut for the case where it IS the
    // one installed there.
    const std::string self = selfExePath();
    const bool runningFromThisInstall =
        !self.empty() && fs::path(self).parent_path() == fs::path(dir);
    const std::optional<std::string> launcherVersion =
        runningFromThisInstall ? std::optional<std::string>(reportedVersion(kTuxBloxVersion))
                                : readComponentIdentity(componentsDir(dir), "launcher");
    if (launcherVersion.has_value()) state.installedIdentities["launcher"] = *launcherVersion;
    // The install's own launcher is what it says it is, and every other component is checked
    // against that. There is nothing else to check against: the release lives inside the
    // components themselves rather than in a file beside them.
    state.installedRelease = launcherVersion.value_or("");
    // What each component says its own version is, against what the channel publishes for it.
    for (const std::string& name : componentNames()) {
        // Not the installer: it is a tool fetched to apply an update rather than part of the
        // install, ensureInstallerBinary() identifies it by its hash, and a copy left behind by a
        // newer release would otherwise read as an install that is ahead of its own channel.
        if (name == "installer") continue;
        const std::optional<std::string> own = readComponentVersion(componentsDir(dir), name);
        if (own.has_value()) state.installedVersions[name] = *own;
        const auto published = result.release.components.find(name);
        if (published != result.release.components.end()) {
            state.publishedVersions[name] = published->second.version;
        }
    }

    // Nothing installed at all is a first run, not a broken install -- and it is the layer being
    // there that makes the rest of the pieces overdue, since one release places them all together.
    const bool compatMissing = state.installedIdentities.count("compat") == 0;

    const UpdateDecision decision = decideUpdate(state, namedRelease, settings.noRollback);

    // Says what it saw either way, so an install standing still on purpose does not look like one
    // that failed to notice.
    if (!decision.reason.empty()) {
        fprintf(stderr, "TuxBlox: %s\n", decision.reason.c_str());
    }

    if (!decision.update && !compatMissing) {
        report(UpdatePhase::UpToDate, 1.0);
        UpdateResult quiet;
        quiet.internal = decision.internal;
        return quiet;
    }

    result.needsHandoff = true;
    result.forced = decision.forced;
    result.internal = decision.internal;
    result.compatMissing = compatMissing;
    std::map<std::string, std::string> namedVersions;
    for (const auto& [name, component] : result.release.components) namedVersions[name] = component.version;
    // Component versions on both sides: what is changing in an update is which components moved,
    // and every one of them answers with the release otherwise, which is one number for all five.
    std::map<std::string, std::string> installedVersions;
    for (const std::string& name : componentNames()) {
        const std::optional<std::string> version = readComponentVersion(componentsDir(dir), name);
        if (version.has_value() && !version->empty()) installedVersions[name] = *version;
    }
    result.changes = updateChanges(installedVersions, namedVersions);
    return result;
}

} // namespace tuxblox
