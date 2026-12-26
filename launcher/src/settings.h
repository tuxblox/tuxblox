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


struct Settings {
    std::string envVars;
    bool sendCrashReports = false;
    std::string channel = "stable";
    bool autoUpdate = false;
    std::string gpu;
    std::string directxRuntime = "dxvk";
    bool discordRpc = false;
    bool serverRegionNotify = false;
    bool discordJoinButton = true;
    bool discordGameStatus = true;
    bool webviewGpu = true;
    bool noRollback = false;
    bool virtualDesktop = false;
    bool wineFileDialog = false;
    bool debugLogging = false;
    // Off, because switching it on pins DXVK to strict FIFO over whatever Roblox itself asked for,
    // and that costs queued frames of input latency on a compositor that syncs again after us.
    bool vsync = false;
    bool parallelShaderCompile = true;
    bool minimizeToBackground = false;
    bool setDefaultHandler = true;
    std::string theme = "system";
    // the welcome tour is shown once; absent means unseen.
    bool welcomeSeen = false;
    std::string lastVersion;
    std::string language = "system";
    FastFlagSet fastFlags;
};

Settings loadSettings(const std::string& installDir);
void saveSettings(const std::string& installDir, const Settings& settings);

std::vector<std::string> parseEnvPairs(const std::string& text);

std::string joinEnvPairs(const std::vector<std::string>& pairs);

std::vector<std::string> launchEnvPairs(const Settings& settings);

std::vector<std::string> exportedEnvPairs(const Settings& settings);

// whether a launch runs on Wine's Direct3D rather than DXVK.
bool runsWineD3D(const Settings& settings);

// restores a variable the user has removed
void applyExportedEnv(const Settings& settings);

} // namespace tuxblox
