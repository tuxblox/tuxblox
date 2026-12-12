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

#include "roblox_registry.h"

#include <fstream>
#include <string>

namespace tuxblox {

namespace {

std::string userRegPath(const std::string &installDir) {
    return installDir + "/runtime/pfx/user.reg";
}

std::string sectionHeader(const std::string &key) {
    std::string out = "[";
    for (char c : key) {
        out += c;
        if (c == '\\') out += '\\';
    }
    return out + "]";
}

std::string unescape(const std::string &text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            out += text[i];
            continue;
        }
        out += text[i];
    }
    return out;
}

std::string valueOnLine(const std::string &line, const std::string &name) {
    const std::string prefix = "\"" + name + "\"=\"";
    if (line.rfind(prefix, 0) != 0) return std::string();
    const size_t start = prefix.size();
    size_t end = line.size();
    while (end > start && line[end - 1] != '"') --end;
    if (end <= start) return std::string();
    return unescape(line.substr(start, end - 1 - start));
}

const char *environmentKey(LaunchTarget target) {
    return target == LaunchTarget::Player ? "Software\\ROBLOX Corporation\\Environments\\roblox-player"
                                          : "Software\\ROBLOX Corporation\\Environments\\roblox-studio";
}

const char *channelKey(LaunchTarget target) {
    return target == LaunchTarget::Player ? "Software\\ROBLOX Corporation\\Environments\\RobloxPlayer\\Channel"
                                          : "Software\\ROBLOX Corporation\\Environments\\RobloxStudio\\Channel";
}

} // namespace

std::string registryValue(const std::string &regFilePath, const std::string &key, const std::string &name) {
    std::ifstream file(regFilePath);
    if (!file) return std::string();

    const std::string header = sectionHeader(key);
    std::string line;
    bool inSection = false;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.front() == '[') {
            if (inSection) return std::string();
            inSection = line.rfind(header, 0) == 0;
            continue;
        }
        if (!inSection) continue;
        const std::string value = valueOnLine(line, name);
        if (!value.empty()) return value;
    }
    return std::string();
}

const char *robloxEnvironmentKey(LaunchTarget target) {
    return environmentKey(target);
}

std::string robloxRecordedVersion(const std::string &installDir, LaunchTarget target) {
    return registryValue(userRegPath(installDir), environmentKey(target), "version");
}

std::string robloxRecordedChannel(const std::string &installDir, LaunchTarget target) {
    const std::string host = registryValue(userRegPath(installDir), environmentKey(target), "baseHost");
    if (host.empty()) return std::string();
    return registryValue(userRegPath(installDir), channelKey(target), host);
}

} // namespace tuxblox
