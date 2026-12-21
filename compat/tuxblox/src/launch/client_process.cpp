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

#include "launch/client_process.h"

#include <system_error>

namespace tuxblox {

std::filesystem::path clientProcessPath(const std::filesystem::path& runtime,
                                        const std::string& bundle) {
    const std::filesystem::path name = std::filesystem::path(bundle).filename();
    if (name.empty()) return runtime;

    const std::filesystem::path named = runtime.parent_path() / name;
    std::error_code error;
    if (std::filesystem::equivalent(named, runtime, error)) return named;

    // an update leaves a link to the replaced runtime
    std::filesystem::remove(named, error);
    std::filesystem::create_hard_link(runtime, named, error);
    return error ? runtime : named;
}

} // namespace tuxblox
