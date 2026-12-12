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
#include "ui_payload.h"
#include "ui_cache.h"
#include "checksum.h"
#include <archive.h>
#include <archive_entry.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

static const unsigned char* bytes(const std::string& s) {
    return reinterpret_cast<const unsigned char*>(s.data());
}

static void addFile(struct archive* a, const char* name, const std::string& content, int perm) {
    struct archive_entry* entry = archive_entry_new();
    archive_entry_set_pathname(entry, name);
    archive_entry_set_size(entry, static_cast<int64_t>(content.size()));
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, perm);
    archive_write_header(a, entry);
    archive_write_data(a, content.data(), content.size());
    archive_entry_free(entry);
}

static std::string readWhole(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static std::string buildStack(const fs::path& scratch) {
    struct archive* a = archive_write_new();
    archive_write_add_filter_zstd(a);
    archive_write_set_format_pax_restricted(a);
    archive_write_open_filename(a, scratch.c_str());
    addFile(a, "lib/x86_64-linux-gnu/libgtk-4.so.1", "gtk", 0644);
    addFile(a, "fonts/fonts.conf", "<fontconfig/>\n", 0644);
    archive_write_close(a);
    archive_write_free(a);
    return readWhole(scratch);
}

static std::string buildUiBinary(const fs::path& scratch) {
    struct archive* a = archive_write_new();
    archive_write_add_filter_zstd(a);
    archive_write_set_format_pax_restricted(a);
    archive_write_open_filename(a, scratch.c_str());
    addFile(a, "TuxBloxInstaller-ui", "#!/bin/sh\necho interface\n", 0755);
    archive_write_close(a);
    archive_write_free(a);
    return readWhole(scratch);
}

static tuxblox::UiStackPayload payloadFor(const std::string& stack, const std::string& uiBinary) {
    tuxblox::UiStackPayload p;
    p.stack = bytes(stack);
    p.stackSize = stack.size();
    p.stackSha256 = tuxblox::sha256Bytes(bytes(stack), stack.size());
    if (!uiBinary.empty()) {
        p.uiBinary = bytes(uiBinary);
        p.uiBinarySize = uiBinary.size();
        p.uiBinarySha256 = tuxblox::sha256Bytes(bytes(uiBinary), uiBinary.size());
    }
    return p;
}

static int countPartials() {
    int partials = 0;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(fs::path(tuxblox::uiCacheRoot()), ec)) {
        if (e.path().filename().string().find(".partial-") != std::string::npos) ++partials;
    }
    return partials;
}

int main() {
    using namespace tuxblox;

    fs::path work = fs::temp_directory_path() / "tuxblox_test_ui_extract";
    fs::remove_all(work);
    fs::create_directories(work);
    setenv("XDG_CACHE_HOME", (work / "xdg").c_str(), 1);

    const std::string stack = buildStack(work / "stack.tar.zst");
    const std::string uiBinary = buildUiBinary(work / "uibinary.tar.zst");

    {
        setUiStackPayload(UiStackPayload());
        auto r = ensureUiStack("2.9.0");
        assert(!r.ok);
        assert(r.errorMessage.find("no interface") != std::string::npos);
    }

    {
        setUiStackPayload(payloadFor(stack, ""));
        auto r = ensureUiStack("2.9.0");
        assert(!r.ok);
        assert(r.errorMessage.find("no interface") != std::string::npos);
    }

    {
        UiStackPayload p = payloadFor(stack, uiBinary);
        p.stackSha256 = std::string(64, 'f');
        setUiStackPayload(p);
        auto r = ensureUiStack("2.9.0");
        assert(!r.ok);
        assert(r.errorMessage.find("damaged") != std::string::npos);
        assert(countPartials() == 0);
    }

    {
        fs::path locked = work / "locked";
        fs::create_directories(locked);
        fs::permissions(locked, fs::perms::owner_read | fs::perms::owner_exec);
        setenv("XDG_CACHE_HOME", locked.c_str(), 1);
        setUiStackPayload(payloadFor(stack, uiBinary));
        auto r = ensureUiStack("2.9.0");
        assert(!r.ok);
        assert(!r.errorMessage.empty());
        fs::permissions(locked, fs::perms::owner_all);
        setenv("XDG_CACHE_HOME", (work / "xdg").c_str(), 1);
    }

    const UiStackPayload full = payloadFor(stack, uiBinary);
    const std::string digest = uiPayloadDigest(full);
    {
        fs::remove_all(uiCacheRoot());
        setUiStackPayload(full);
        auto first = ensureUiStack("2.9.0");
        assert(first.ok);
        const fs::path dir = uiCacheDir("2.9.0", digest);
        assert(first.uiBinaryPath == (dir / "TuxBloxInstaller-ui").string());
        assert(fs::exists(first.uiBinaryPath));
        assert((fs::status(first.uiBinaryPath).permissions() & fs::perms::owner_exec) != fs::perms::none);
        assert(fs::exists(dir / "lib" / "x86_64-linux-gnu" / "libgtk-4.so.1"));
        assert(fs::exists(dir / "fonts" / "fonts.conf"));
        assert(uiCacheIsComplete(dir.string(), digest));
        assert(first.stackArchivePath == (dir / "ui-stack.tar.zst").string());
        assert(fs::exists(first.stackArchivePath));
        assert(countPartials() == 0);

        auto second = ensureUiStack("2.9.0");
        assert(second.ok);
        assert(second.uiBinaryPath == first.uiBinaryPath);
        assert(countPartials() == 0);

        fs::remove(first.stackArchivePath);
        auto third = ensureUiStack("2.9.0");
        assert(third.ok);
        assert(fs::exists(third.stackArchivePath));
    }

    {
        fs::remove_all(uiCacheRoot());
        const std::string otherDir = uiCacheDir("2.9.0", std::string(64, '0'));
        fs::create_directories(otherDir);
        uiCacheMarkComplete(otherDir, std::string(64, '0'));
        setUiStackPayload(full);
        auto r = ensureUiStack("2.9.0");
        assert(r.ok);
        assert(r.uiBinaryPath.find(otherDir) == std::string::npos);
        assert(!fs::exists(otherDir));
    }

    {
        fs::path dest = work / "install" / "libtuxblox";
        fs::create_directories(dest);
        { std::ofstream out(dest / "stale.so"); out << "a library from the release before"; }
        setUiStackPayload(full);
        assert(installUiStack(dest.string()).empty());
        assert(fs::exists(dest / "lib" / "x86_64-linux-gnu" / "libgtk-4.so.1"));
        assert(fs::exists(dest / "fonts" / "fonts.conf"));
        assert(!fs::exists(dest / "stale.so"));
        assert(!fs::exists(dest / "TuxBloxInstaller-ui"));
        assert(!fs::exists(dest / "ui-stack.tar.zst"));
        assert(!fs::exists(dest.string() + ".incoming"));
    }

    {
        fs::remove_all(uiCacheRoot());
        setUiStackPayload(full);
        auto stackResult = ensureUiStack("2.9.0");
        assert(stackResult.ok);

        setUiStackPayload(UiStackPayload());
        setenv(kPayloadSourceEnv, stackResult.stackArchivePath.c_str(), 1);
        const fs::path dest = work / "install" / "fromcache";
        assert(installUiStack(dest.string()).empty());
        assert(fs::exists(dest / "lib" / "x86_64-linux-gnu" / "libgtk-4.so.1"));
        assert(fs::exists(stackResult.stackArchivePath));

        unsetenv(kPayloadSourceEnv);
        const std::string failure = installUiStack((work / "install" / "second").string());
        assert(failure.find("no interface libraries") != std::string::npos);
        assert(!fs::exists(work / "install" / "second"));
    }

    setUiStackPayload(UiStackPayload());
    fs::remove_all(work);
    printf("ui_extract: all tests passed\n");
    return 0;
}
