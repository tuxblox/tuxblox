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

#include "ui_extract.h"
#include "i18n.h"
#include "atomic_dir.h"
#include "tar_extract.h"
#include "ui_cache.h"
#include "ui_payload.h"
#include "version.h"
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <unistd.h>

namespace fs = std::filesystem;

namespace tuxblox {

const char* const kPayloadSourceEnv = "TUXBLOX_INSTALLER_PAYLOAD";

namespace {
const char* const UiBinaryName = "TuxBloxInstaller-ui";
const char* const StackArchiveName = "ui-stack.tar.zst";
const char* const UiBinaryArchiveName = "ui-binary.tar.gz";

UiStackResult fail(const std::string& message, const std::string& detail = "") {
    UiStackResult r;
    r.errorMessage = message;
    r.errorDetail = detail;
    return r;
}

bool writeBlob(const unsigned char* data, size_t size, const fs::path& out, std::string& detail) {
    std::ofstream dst(out, std::ios::binary | std::ios::trunc);
    if (!dst) {
        detail = "could not open " + out.string() + " for writing";
        return false;
    }
    dst.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    dst.close();
    if (!dst) {
        detail = "ran out of space writing " + out.string();
        return false;
    }
    return true;
}

std::string writeStackArchive(const fs::path& dir, const UiStackPayload& payload, std::string& detail) {
    const fs::path archive = dir / StackArchiveName;
    if (!writeBlob(payload.stack, payload.stackSize, archive, detail)) return std::string();
    return archive.string();
}
} // namespace

UiStackResult ensureUiStack(const std::string& version) {
    const UiStackPayload& payload = uiStackPayload();
    if (!payload.hasStack()) {
        return fail(i18n::tr("This copy of the installer has no interface attached to it. Download TuxBlox again, or run this installer with --headless."));
    }

    std::string dir;
    try {
        dir = uiCacheDir(version, uiPayloadDigest(payload));
    } catch (const std::exception& e) {
        return fail(i18n::tr("TuxBlox could not work out where to unpack its interface. Run this installer with --headless instead."), e.what());
    }

    if (!payload.hasUiBinary()) {
        return fail(i18n::tr("This copy of the installer has no interface attached to it. Download TuxBlox again, or run this installer with --headless."));
    }

    const std::string digest = uiPayloadDigest(payload);
    if (uiCacheIsComplete(dir, digest)) {
        UiStackResult r;
        r.ok = true;
        r.uiBinaryPath = (fs::path(dir) / UiBinaryName).string();
        r.stackArchivePath = (fs::path(dir) / StackArchiveName).string();
        std::error_code ec;
        if (!fs::is_regular_file(r.stackArchivePath, ec)) {
            std::string detail;
            r.stackArchivePath = writeStackArchive(dir, payload, detail);
        }
        return r;
    }

    const fs::path partial = dir + ".partial-" + std::to_string(getpid());
    std::error_code ec;
    fs::remove_all(partial, ec);
    fs::create_directories(partial, ec);
    if (ec) {
        return fail(i18n::trf("TuxBlox could not create {0} to unpack its interface. Check that you are allowed to write there and that the disk is not full, or run this installer with --headless.",
                              {fs::path(dir).parent_path().string()}), ec.message());
    }

    if (!uiStackPayloadMatches(payload)) {
        fs::remove_all(partial, ec);
        return fail(i18n::tr("This copy of the installer is damaged: its interface does not match its own checksum. Download TuxBlox again, or run this installer with --headless."));
    }

    std::string detail;
    const std::string archive = writeStackArchive(partial, payload, detail);
    if (archive.empty()) {
        fs::remove_all(partial, ec);
        return fail(i18n::tr("TuxBlox could not unpack its interface. Check that the disk is not full, or run this installer with --headless."), detail);
    }

    try {
        extractTarZst(archive, partial.string());
    } catch (const std::exception& e) {
        fs::remove_all(partial, ec);
        return fail(i18n::tr("TuxBlox could not unpack its interface. Check that the disk is not full, or run this installer with --headless."), e.what());
    }

    const fs::path binaryArchive = partial / UiBinaryArchiveName;
    if (!writeBlob(payload.uiBinary, payload.uiBinarySize, binaryArchive, detail)) {
        fs::remove_all(partial, ec);
        return fail(i18n::tr("TuxBlox could not unpack its interface. Check that the disk is not full, or run this installer with --headless."), detail);
    }
    try {
        extractTarZst(binaryArchive.string(), partial.string());
    } catch (const std::exception& e) {
        fs::remove_all(partial, ec);
        return fail(i18n::tr("TuxBlox could not unpack its interface. Check that the disk is not full, or run this installer with --headless."), e.what());
    }
    fs::remove(binaryArchive, ec);

    const fs::path binary = partial / UiBinaryName;
    const fs::perms mode = fs::status(binary, ec).permissions();
    const bool runnable = fs::is_regular_file(binary, ec) && (mode & (fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec)) != fs::perms::none;
    if (!runnable) {
        fs::remove_all(partial, ec);
        return fail(i18n::tr("This copy of the installer is damaged: its interface is missing the program that should start it. Download TuxBlox again, or run this installer with --headless."));
    }
    uiCacheMarkComplete(partial.string(), digest);

    fs::rename(partial, dir, ec);
    if (ec) {
        const std::string renameError = ec.message();
        const bool winnerIsComplete = uiCacheIsComplete(dir, digest);
        fs::remove_all(partial, ec);
        if (winnerIsComplete) {
            UiStackResult r;
            r.ok = true;
            r.uiBinaryPath = (fs::path(dir) / UiBinaryName).string();
            r.stackArchivePath = (fs::path(dir) / StackArchiveName).string();
            return r;
        }
        return fail(i18n::tr("TuxBlox could not finish unpacking its interface. Run this installer with --headless instead."), renameError);
    }

    uiCachePruneOthers(dir);

    UiStackResult r;
    r.ok = true;
    r.uiBinaryPath = (fs::path(dir) / UiBinaryName).string();
    r.stackArchivePath = (fs::path(dir) / StackArchiveName).string();
    return r;
}

std::string installUiStack(const std::string& destDir) {
    const UiStackPayload& payload = uiStackPayload();
    std::string archive;
    if (payload.hasStack() && !uiStackPayloadMatches(payload)) {
        return i18n::tr("This copy of the installer is damaged: its interface libraries do not match its own checksum. Download TuxBlox again.");
    }
    if (!payload.hasStack()) {
        const char* named = std::getenv(kPayloadSourceEnv);
        if (named == nullptr || named[0] != '/') {
            return i18n::tr("This copy of the installer has no interface libraries attached to it. Download TuxBlox again.");
        }
        archive = named;
    }

    const fs::path staging = destDir + ".incoming";
    std::error_code ec;
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    if (ec) {
        return i18n::trf("TuxBlox could not create {0} to unpack its interface libraries: {1}", {staging.string(), ec.message()});
    }

    bool archiveIsOurs = false;
    if (archive.empty()) {
        std::string detail;
        archive = writeStackArchive(staging, payload, detail);
        if (archive.empty()) {
            fs::remove_all(staging, ec);
            return i18n::trf("TuxBlox could not read its interface libraries out of this installer: {0}", {detail});
        }
        archiveIsOurs = true;
    }

    try {
        extractTarZst(archive, staging.string());
    } catch (const std::exception& e) {
        fs::remove_all(staging, ec);
        return i18n::trf("Unpacking the interface libraries failed: {0}", {e.what()});
    }
    if (archiveIsOurs) fs::remove(archive, ec);

    if (!fs::is_directory(staging / "lib", ec) || !fs::exists(staging / "fonts" / "fonts.conf", ec)) {
        fs::remove_all(staging, ec);
        return i18n::tr("This copy of the installer is damaged: its interface libraries are incomplete. Download TuxBlox again.");
    }

    const std::string swapError = swapDirectoryInto(staging.string(), destDir);
    if (!swapError.empty()) {
        fs::remove_all(staging, ec);
        return i18n::trf("Putting the interface libraries in place failed: {0}", {swapError});
    }
    return "";
}

} // namespace tuxblox
