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

#include "lnk_resolver.h"
#include "prefix_user.h"
#include "roblox_registry.h"
#include <cctype>
#include <filesystem>
#include <sys/stat.h>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

bool isPrintableAscii(unsigned char c) {
    return c >= 0x20 && c <= 0x7E;
}

char toLowerChar(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

std::string toLowerStr(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = toLowerChar(c);
    return out;
}

size_t findCaseInsensitive(const std::string& haystack, const std::string& needle) {
    if (needle.empty() || haystack.size() < needle.size()) return std::string::npos;
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (toLowerChar(haystack[i + j]) != toLowerChar(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return i;
    }
    return std::string::npos;
}

std::string matchPathInRun(const std::string& run, const std::string& targetExeName) {
    size_t exePos = findCaseInsensitive(run, targetExeName);
    if (exePos == std::string::npos) return "";

    for (size_t start = exePos; start > 0; ) {
        --start;
        if (start + 2 < run.size() &&
            std::isalpha(static_cast<unsigned char>(run[start])) &&
            run[start + 1] == ':' && run[start + 2] == '\\') {
            std::string path = run.substr(start, exePos + targetExeName.size() - start);
            std::string normalized = path.substr(2); // drop "<letter>:"
            for (char& c : normalized) {
                if (c == '\\') c = '/';
            }
            return normalized;
        }
    }
    return "";
}

std::vector<std::string> extractAsciiRuns(const std::vector<unsigned char>& bytes, size_t minLen) {
    std::vector<std::string> runs;
    std::string current;
    for (unsigned char b : bytes) {
        if (isPrintableAscii(b)) {
            current.push_back(static_cast<char>(b));
        } else {
            if (current.size() >= minLen) runs.push_back(current);
            current.clear();
        }
    }
    if (current.size() >= minLen) runs.push_back(current);
    return runs;
}

std::vector<std::string> extractUtf16LeRuns(const std::vector<unsigned char>& bytes, size_t minLen) {
    std::vector<std::string> runs;
    std::string current;
    size_t i = 0;
    while (i + 1 < bytes.size()) {
        unsigned char lo = bytes[i];
        unsigned char hi = bytes[i + 1];
        if (hi == 0x00 && isPrintableAscii(lo)) {
            current.push_back(static_cast<char>(lo));
            i += 2;
        } else {
            if (current.size() >= minLen) runs.push_back(current);
            current.clear();
            i += 1;
        }
    }
    if (current.size() >= minLen) runs.push_back(current);
    return runs;
}

} // namespace

const char* targetExeName(LaunchTarget target) {
    return target == LaunchTarget::Player ? "RobloxPlayerBeta.exe" : "RobloxStudioBeta.exe";
}

std::string targetLnkRelPath(LaunchTarget target, const std::string& driveCDir) {
    const char *pName = target == LaunchTarget::Player ? "Roblox Player.lnk" : "Roblox Studio.lnk";
    return "users/" + prefixUserName(driveCDir) + "/Desktop/" + pName;
}

std::string extractExeRelPathFromLnkBytes(const std::vector<unsigned char>& lnkBytes,
                                           const std::string& targetExeName) {
    for (const auto& run : extractAsciiRuns(lnkBytes, 4)) {
        std::string match = matchPathInRun(run, targetExeName);
        if (!match.empty()) return match;
    }
    for (const auto& run : extractUtf16LeRuns(lnkBytes, 4)) {
        std::string match = matchPathInRun(run, targetExeName);
        if (!match.empty()) return match;
    }
    return "";
}

std::string resolveExePath(LaunchTarget target, const std::string& driveCRoot) {
    const fs::path userReg = fs::path(driveCRoot).parent_path() / "user.reg";
    std::string recorded = registryValue(userReg.string(), robloxEnvironmentKey(target), "clientExe");
    const size_t drive = recorded.find(":\\");
    if (drive != std::string::npos) {
        recorded = recorded.substr(drive + 2);
        for (char& c : recorded) {
            if (c == '\\') c = '/';
        }
        const std::string wantSuffix = toLowerStr(recorded);
        std::error_code ec;
        fs::recursive_directory_iterator it(
            driveCRoot, fs::directory_options::skip_permission_denied, ec);
        fs::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            std::error_code fileEc;
            if (!it->is_regular_file(fileEc) || fileEc) continue;
            std::string full = toLowerStr(it->path().string());
            if (full.size() >= wantSuffix.size() &&
                full.compare(full.size() - wantSuffix.size(), wantSuffix.size(), wantSuffix) == 0) {
                return it->path().string();
            }
        }
    }

    return "";
}

} // namespace tuxblox
