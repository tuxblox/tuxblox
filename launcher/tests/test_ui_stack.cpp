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
#include "checksum.h"
#include "ui_payload.h"
#include <archive.h>
#include <archive_entry.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace tuxblox;

static const unsigned char* bytes(const std::string& s) {
    return reinterpret_cast<const unsigned char*>(s.data());
}

static void addFile(struct archive* a, const char* name, const std::string& content) {
    struct archive_entry* entry = archive_entry_new();
    archive_entry_set_pathname(entry, name);
    archive_entry_set_size(entry, static_cast<int64_t>(content.size()));
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    archive_write_header(a, entry);
    archive_write_data(a, content.data(), content.size());
    archive_entry_free(entry);
}

static std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static void writeFile(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << content;
}

static std::string buildArchive(const fs::path& scratch, bool zstd, const char* name1, const std::string& c1,
                                const char* name2 = nullptr, const std::string& c2 = std::string()) {
    struct archive* a = archive_write_new();
    if (zstd) archive_write_add_filter_zstd(a);
    else archive_write_add_filter_gzip(a);
    archive_write_set_format_pax_restricted(a);
    archive_write_open_filename(a, scratch.c_str());
    addFile(a, name1, c1);
    if (name2) addFile(a, name2, c2);
    archive_write_close(a);
    archive_write_free(a);
    return readFile(scratch);
}

static int stagingCount(const fs::path& dir) {
    int n = 0;
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().filename().string().find(".incoming-") != std::string::npos) n++;
    return n;
}

int main() {
    const fs::path work = fs::temp_directory_path() / ("tuxblox-ui-stack-" + std::to_string(getpid()));
    fs::remove_all(work);
    fs::create_directories(work);

    const std::string stack = buildArchive(work / "stack.tar.zst", true, "lib/x86_64-linux-gnu/libgtk-4.so.1", "gtk",
                                           "fonts/fonts.conf", "<fontconfig/>\n");
    const std::string module = buildArchive(work / "module.tar.gz", false, "libtuxbloxui.so", "fresh module");
    UiStackPayload payload;
    payload.stack = bytes(stack);
    payload.stackSize = stack.size();
    payload.stackSha256 = sha256Bytes(bytes(stack), stack.size());
    payload.uiBinary = bytes(module);
    payload.uiBinarySize = module.size();
    payload.uiBinarySha256 = sha256Bytes(bytes(module), module.size());

    const fs::path root = work / "libtuxblox";
    const fs::path ui = root / "lib/x86_64-linux-gnu/libtuxbloxui.so";

    // A fresh root is created, both halves land, and the marker records the payload digest.
    assert(placeUiStack(payload, root.string()).empty());
    assert(fs::exists(ui));
    assert(fs::exists(root / "fonts/fonts.conf"));
    assert(readFile(root / ".payload") == uiPayloadDigest(payload));
    assert(stagingCount(work) == 0);

    // A tree already at this payload is left exactly as it is, which is what makes a normal start cheap.
    writeFile(root / "witness", "untouched");
    assert(placeUiStack(payload, root.string()).empty());
    assert(readFile(root / "witness") == "untouched");

    // Review Focus 1: an older release's tree is replaced wholesale, not merged into.
    fs::remove(root / ".payload");
    writeFile(ui, "stale module");
    writeFile(root / "lib/libQt6Core.so.6", "from a far older release");
    assert(placeUiStack(payload, root.string()).empty());
    assert(!fs::exists(root / "lib/libQt6Core.so.6"));
    assert(readFile(ui) != "stale module");

    // Review Focus 4: a marker that is not this digest is a mismatch, never a match.
    for (const char* junk : {"", "not a digest", "0123"}) {
        writeFile(root / ".payload", junk);
        fs::remove(ui);
        assert(placeUiStack(payload, root.string()).empty());
        assert(fs::exists(ui));
    }

    // A payload whose bytes do not match its own digest is refused, and nothing in place is disturbed.
    UiStackPayload tampered = payload;
    tampered.stackSha256 = std::string(64, 'a');
    assert(!placeUiStack(tampered, root.string()).empty());
    assert(fs::exists(root / "fonts/fonts.conf"));

    // A matching marker is trusted without hashing the payload bytes.
    {
        const fs::path markedRoot = work / "marked";
        fs::create_directories(markedRoot);
        writeFile(markedRoot / ".payload", uiPayloadDigest(tampered));
        assert(placeUiStack(tampered, markedRoot.string()).empty());
    }

    // A payload carrying nothing is refused rather than wiping the tree.
    assert(!placeUiStack(UiStackPayload{}, root.string()).empty());
    assert(fs::exists(root / "fonts/fonts.conf"));

    // A module with a malformed digest is refused rather than silently dropped.
    UiStackPayload halfModule = payload;
    halfModule.uiBinarySha256.pop_back();
    fs::remove(root / ".payload");
    assert(!placeUiStack(halfModule, root.string()).empty());
    assert(stagingCount(work) == 0);

    // A stack that is not an archive fails cleanly and leaves no staging behind.
    const std::string junk = "this is not a tarball";
    UiStackPayload broken = payload;
    broken.stack = bytes(junk);
    broken.stackSize = junk.size();
    broken.stackSha256 = sha256Bytes(bytes(junk), junk.size());
    fs::remove(root / ".payload");
    assert(!placeUiStack(broken, root.string()).empty());
    assert(fs::exists(root / "fonts/fonts.conf"));
    assert(stagingCount(work) == 0);

    // Review Focus 2: two placements at once both finish, and neither leaves staging behind.
    const fs::path raceRoot = work / "race" / "libtuxblox";
    fs::create_directories(raceRoot.parent_path());
    pid_t kids[2];
    for (pid_t& kid : kids) {
        kid = fork();
        assert(kid >= 0);
        if (kid == 0) _exit(placeUiStack(payload, raceRoot.string()).empty() ? 0 : 1);
    }
    for (pid_t kid : kids) {
        int status = 0;
        assert(waitpid(kid, &status, 0) == kid);
        assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    assert(fs::exists(raceRoot / "lib/x86_64-linux-gnu/libtuxbloxui.so"));
    assert(readFile(raceRoot / ".payload") == uiPayloadDigest(payload));
    assert(stagingCount(raceRoot.parent_path()) == 0);

    // Review Focus 5: no space to extract into leaves the tree already in place usable.
    if (geteuid() != 0) {
        const fs::path locked = work / "locked";
        fs::create_directories(locked);
        fs::permissions(locked, fs::perms::owner_read | fs::perms::owner_exec);
        assert(!placeUiStack(payload, (locked / "libtuxblox").string()).empty());
        assert(!fs::exists(locked / "libtuxblox"));
        fs::permissions(locked, fs::perms::owner_all);
    } else {
        std::puts("ui_stack: read-only destination skipped as root");
    }

    const std::string digest = uiPayloadDigest(payload);
    const fs::path writable = work / "writable";
    fs::create_directories(writable);
    // Beside the binary when that is writable, because that is where the dlopen looks first.
    assert(uiStackDestination((writable / "libtuxblox").string(), digest) == (writable / "libtuxblox").string());

    if (geteuid() != 0) {
        const char* oldCache = getenv("XDG_CACHE_HOME");
        const char* oldHome = getenv("HOME");
        const std::string savedCache = oldCache ? oldCache : "";
        const std::string savedHome = oldHome ? oldHome : "";
        const fs::path readOnlyInstall = work / "readonly";
        fs::create_directories(readOnlyInstall);
        fs::permissions(readOnlyInstall, fs::perms::owner_read | fs::perms::owner_exec);
        const std::string beside = (readOnlyInstall / "libtuxblox").string();

        // An install the user cannot write is supported, so the stack goes to their cache rather than nowhere.
        setenv("XDG_CACHE_HOME", (work / "cache").c_str(), 1);
        assert(uiStackDestination(beside, digest) == (work / "cache/tuxblox").string() + "/launcher-ui-" + digest.substr(0, 12));

        // Review Focus 3: no cache to fall back on says so rather than throwing out of main().
        unsetenv("XDG_CACHE_HOME");
        unsetenv("HOME");
        assert(uiStackDestination(beside, digest).empty());

        // A relative XDG_CACHE_HOME is not a cache directory, matching how the installer refuses one.
        setenv("XDG_CACHE_HOME", "relative/path", 1);
        assert(uiStackDestination(beside, digest).empty());

        fs::permissions(readOnlyInstall, fs::perms::owner_all);
        if (oldCache) setenv("XDG_CACHE_HOME", savedCache.c_str(), 1); else unsetenv("XDG_CACHE_HOME");
        if (oldHome) setenv("HOME", savedHome.c_str(), 1);
    }

    fs::remove_all(work);
    std::puts("ui_stack: ok");
    return 0;
}
