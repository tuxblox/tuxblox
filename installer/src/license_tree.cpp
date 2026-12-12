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

#include "license_tree.h"

#include "licenses_tar_gz.h"
#include "atomic_dir.h"
#include "tar_extract.h"

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace tuxblox {

bool writeLicenseTree(const std::string& installDir) {
    try {
        const fs::path destination = fs::path(installDir) / "licenses";
        const fs::path staged = fs::path(installDir) / ".licenses.tar.gz";
        fs::create_directories(fs::path(installDir));
        {
            std::ofstream file(staged, std::ios::binary);
            if (!file) return false;
            file.write(reinterpret_cast<const char*>(kLicensesTarGz),
                       static_cast<std::streamsize>(kLicensesTarGzLen));
            if (!file) return false;
        }
        std::error_code ec;
        const fs::path incoming = fs::path(installDir) / ".licenses.incoming";
        fs::remove_all(incoming, ec);
        extractTarZst(staged.string(), incoming.string());
        fs::remove(staged, ec);
        if (!swapDirectoryInto(incoming.string(), destination.string()).empty()) {
            fs::remove_all(incoming, ec);
            return false;
        }
        return fs::exists(destination);
    } catch (...) {
        return false;
    }
}

} // namespace tuxblox
