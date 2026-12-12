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

#include "atomic_dir.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <string>

#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

// glibc 2.31 declares renameat2, but go through the syscall so an older header cannot drop it.
int exchange(const char* a, const char* b) {
#ifdef SYS_renameat2
    return static_cast<int>(syscall(SYS_renameat2, AT_FDCWD, a, AT_FDCWD, b, RENAME_EXCHANGE));
#else
    errno = ENOSYS;
    return -1;
#endif
}

} // namespace

std::string swapDirectoryInto(const std::string& staged, const std::string& destDir) {
    std::error_code ec;
    if (!fs::exists(destDir, ec)) {
        fs::rename(staged, destDir, ec);
        return ec ? ec.message() : std::string();
    }

    if (exchange(staged.c_str(), destDir.c_str()) == 0) {
        fs::remove_all(staged, ec);
        return std::string();
    }
    const int swapError = errno;

    // No RENAME_EXCHANGE here, so the old tree goes first and a reader can see it missing.
    const fs::path previous = destDir + ".previous";
    fs::remove_all(previous, ec);
    fs::rename(destDir, previous, ec);
    fs::rename(staged, destDir, ec);
    if (ec) {
        const std::string why = ec.message();
        fs::rename(previous, destDir, ec);
        return why + " (after exchange failed: " + std::strerror(swapError) + ")";
    }
    fs::remove_all(previous, ec);
    return std::string();
}

} // namespace tuxblox
