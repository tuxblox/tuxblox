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

#include "ui_stack.h"

#include "atomic_dir.h"
#include "checksum.h"
#include "install_paths.h"
#include "tar_extract.h"

#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <iterator>
#include <stdexcept>

#include <unistd.h>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

std::string readMarker(const fs::path& root) {
    std::ifstream in(root / kPayloadMarkerName, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeBlob(const fs::path& path, const unsigned char* data, size_t size) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.close();
    if (!out) throw std::runtime_error("could not write " + path.string());
}

const char* const kModuleRelPath = "lib/x86_64-linux-gnu/libtuxbloxui.so";

std::string besideRoot(const std::string& selfExePath) {
    return selfExePath.substr(0, selfExePath.rfind('/')) + "/libtuxblox";
}

void pruneOtherCacheStacks(const fs::path& keep) {
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(keep.parent_path(), ec)) {
        const std::string name = entry.path().filename().string();
        if (name.rfind("launcher-ui-", 0) != 0 || entry.path() == keep) continue;
        fs::remove_all(entry.path(), ec);
    }
}

} // namespace

std::string uiStackCacheDir(const std::string& digest) {
    if (digest.size() < 12) return std::string();
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    const char* home = std::getenv("HOME");
    fs::path base;
    if (xdg != nullptr && xdg[0] != '\0') {
        if (xdg[0] != '/') return std::string();
        base = xdg;
    } else if (home != nullptr && home[0] == '/') {
        base = fs::path(home) / ".cache";
    } else {
        return std::string();
    }
    return (base / "tuxblox" / ("launcher-ui-" + digest.substr(0, 12))).string();
}

std::string uiStackDestination(const std::string& beside, const std::string& digest) {
    const std::string parent = fs::path(beside).parent_path().string();
    if (!parent.empty() && access(parent.c_str(), W_OK) == 0) return beside;
    return uiStackCacheDir(digest);
}

std::string placeEmbeddedUiStack() {
    const UiStackPayload& payload = uiStackPayload();
    const std::string dest = uiStackDestination(besideRoot(selfExePath()), uiPayloadDigest(payload));
    if (dest.empty()) return "There is nowhere to place the interface libraries.";
    const std::string failure = placeUiStack(payload, dest);
    if (failure.empty() && dest == uiStackCacheDir(uiPayloadDigest(payload))) pruneOtherCacheStacks(dest);
    return failure;
}

std::string uiStackRoot(const std::string& selfExePath) {
    const std::string beside = besideRoot(selfExePath);
    const std::string cache = uiStackCacheDir(uiPayloadDigest(uiStackPayload()));
    if (cache.empty() || access((beside + "/" + kModuleRelPath).c_str(), F_OK) == 0) return beside;
    return access((cache + "/" + kModuleRelPath).c_str(), F_OK) == 0 ? cache : beside;
}

std::string uiModulePath(const std::string& selfExePath) {
    return selfExePath.empty() ? std::string() : uiStackRoot(selfExePath) + "/" + kModuleRelPath;
}

std::string interfaceStackRoot() { return uiStackRoot(selfExePath()); }

std::string placeUiStack(const UiStackPayload& payload, const std::string& stackRoot) {
    if (!payload.hasStack()) return "No interface libraries are built into this launcher.";
    if (payload.uiBinary != nullptr && !payload.hasUiBinary()) return "The interface module built into this launcher is incomplete.";

    const std::string digest = uiPayloadDigest(payload);
    // The marker check comes first so a normal start hashes nothing.
    if (readMarker(stackRoot) == digest) return std::string();
    if (!uiStackPayloadMatches(payload)) return "The interface libraries built into this launcher are corrupt.";

    // Pid-keyed because placement runs before the single-instance lock.
    const fs::path staging = stackRoot + ".incoming-" + std::to_string(getpid());
    const fs::path blob = staging.string() + ".blob";
    std::error_code ec;
    std::string failure;
    try {
        fs::remove_all(staging, ec);
        if (ec) throw std::runtime_error("could not clear " + staging.string());
        fs::create_directories(staging);
        writeBlob(blob, payload.stack, payload.stackSize);
        extractTarZst(blob.string(), staging.string());
        if (payload.hasUiBinary()) {
            writeBlob(blob, payload.uiBinary, payload.uiBinarySize);
            const fs::path libDir = staging / "lib" / "x86_64-linux-gnu";
            fs::create_directories(libDir);
            extractTarGz(blob.string(), libDir.string());
        }
        std::ofstream marker(staging / kPayloadMarkerName, std::ios::binary);
        marker << digest;
        marker.close();
        if (!marker) throw std::runtime_error("could not write the payload marker");
        failure = swapDirectoryInto(staging.string(), stackRoot);
    } catch (const std::exception& e) {
        failure = e.what();
    }
    fs::remove(blob, ec);
    fs::remove_all(staging, ec);
    // A concurrent placement may have landed the same payload first.
    if (!failure.empty() && readMarker(stackRoot) == digest) return std::string();
    return failure.empty() ? failure : "Could not place the interface libraries: " + failure;
}

} // namespace tuxblox
