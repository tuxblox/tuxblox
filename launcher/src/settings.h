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

#pragma once
#include <string>
#include <vector>

namespace tuxblox {

struct FastFlag {
    std::string name;
    std::string value;
};

struct FastFlagSet {
    std::vector<FastFlag> player;
    std::vector<FastFlag> studio;
};

inline constexpr const char* kGraphicsChoices[] = {"automatic", "d3d11", "vulkan", "opengl"};

struct Settings {
    std::string envVars;
    bool sendCrashReports = false;
    std::string channel = "stable";
    bool autoUpdate = false;
    std::string gpu;
    bool discordRpc = false;
    bool serverRegionNotify = false;
    bool discordJoinButton = true;
    bool discordGameStatus = true;
    bool haptics = true;
    bool webviewGpu = true;
    bool noRollback = false;
    bool virtualDesktop = false;
    bool debugLogging = false;
    bool vsync = true;
    bool parallelShaderCompile = true;
    bool minimizeToBackground = false;
    bool autoUpdateRoblox = true;
    bool setDefaultHandler = true;
    std::string theme = "system";
    // the welcome tour is shown once; absent means unseen.
    bool welcomeSeen = false;
    std::string language = "system";
    FastFlagSet fastFlags;
    std::string graphics = "automatic";
};

Settings loadSettings(const std::string& installDir);
void saveSettings(const std::string& installDir, const Settings& settings);

std::vector<std::string> parseEnvPairs(const std::string& text);

std::vector<std::string> launchEnvPairs(const Settings& settings);

std::vector<std::string> exportedEnvPairs(const Settings& settings);

} // namespace tuxblox
