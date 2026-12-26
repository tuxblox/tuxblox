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

#include "settings.h"
#include "i18n.h"
#include "json.hpp"
#include "release_stamp.h"
#include "system_info.h"
#include "system_requirements.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace tuxblox {

namespace {

std::string settingsFilePath(const std::string& installDir) {
    return installDir + "/settings.json";
}

bool isKnownTheme(const std::string& theme) {
    return theme == "system" || theme == "grey" || theme == "light";
}

// the two that went were both dark, so they land on the one that stayed
std::string migrateTheme(const std::string& theme) {
    if (theme == "dark" || theme == "christmas") return "grey";
    return theme;
}

bool isKnownDirectxRuntime(const std::string& runtime) {
    return runtime == "dxvk" || runtime == "wined3d";
}

bool isKnownChannel(const std::string& channel) {
    return channel == "stable" || channel == "canary" || channel == "experimental";
}

std::string migrateChannel(const std::string& channel) {
    return channel == "dev" ? "experimental" : channel;
}

// What this build came from, so an install that has never been told a channel stays on the one it
// was downloaded from instead of being read as an experimental build sitting on stable.
const std::string& defaultChannel() {
    static const std::string resolved = [] {
        const std::string& stamped = releaseChannel();
        return isKnownChannel(stamped) ? stamped : std::string("stable");
    }();
    return resolved;
}

std::string mergeLegacyEnvVars(const nlohmann::json& j) {
    std::string proton = j.value("proton_env_vars", std::string());
    std::string global = j.value("global_env_vars", std::string());
    if (proton.empty()) return global;
    if (global.empty()) return proton;
    return proton + " " + global;
}

std::vector<FastFlag> fastFlagsFromJson(const nlohmann::json& j) {
    std::vector<FastFlag> flags;
    if (!j.is_array()) return flags;
    for (const auto& entry : j) {
        if (!entry.is_object()) continue;
        FastFlag flag;
        flag.name = entry.value("name", std::string());
        flag.value = entry.value("value", std::string());
        if (flag.name.empty()) continue;
        flags.push_back(std::move(flag));
    }
    return flags;
}

std::vector<FastFlag> fastFlagsForTarget(const nlohmann::json& parent, const char* key) {
    if (!parent.is_object()) return {};
    const auto it = parent.find(key);
    if (it == parent.end()) return {};
    return fastFlagsFromJson(*it);
}

nlohmann::json fastFlagsToJson(const std::vector<FastFlag>& flags) {
    nlohmann::json array = nlohmann::json::array();
    for (const auto& flag : flags) {
        if (flag.name.empty()) continue;
        array.push_back({{"name", flag.name}, {"value", flag.value}});
    }
    return array;
}

} // namespace

Settings loadSettings(const std::string& installDir) {
    Settings settings;
    settings.channel = defaultChannel();
    try {
        std::ifstream file(settingsFilePath(installDir));
        if (!file) return settings;

        nlohmann::json j;
        file >> j;

        settings.envVars = j.contains("env_vars") ? j.at("env_vars").get<std::string>()
                                                   : mergeLegacyEnvVars(j);
        settings.sendCrashReports = j.at("send_crash_reports").get<bool>();
        std::string channel = migrateChannel(j.value("channel", defaultChannel()));
        settings.channel = isKnownChannel(channel) ? channel : defaultChannel();
        // read leniently, same reasoning as "channel" above.
        settings.autoUpdate = j.value("auto_update", false);
        settings.webviewGpu = j.value("webview_gpu", true);
        settings.noRollback = j.value("norollback", false);
        settings.virtualDesktop = j.value("virtual_desktop", false);
        settings.wineFileDialog = j.value("wine_file_dialog", false);
        settings.debugLogging = j.value("debug_logging", false);
        settings.vsync = j.value("vsync", false);
        settings.parallelShaderCompile = j.value("parallel_shader_compile", true);
        settings.minimizeToBackground = j.value("minimize_to_background", false);
        settings.setDefaultHandler = j.value("set_default_handler", true);
        settings.gpu = j.value("gpu", std::string(""));
        const std::string directx = j.value("directx_runtime", std::string("dxvk"));
        settings.directxRuntime = isKnownDirectxRuntime(directx) ? directx : "dxvk";
        settings.discordRpc = j.value("discord_rpc", false);
        settings.serverRegionNotify = j.value("server_region_notify", false);
        settings.discordJoinButton = j.value("discord_join_button", true);
        settings.discordGameStatus = j.value("discord_game_status", true);
        const std::string theme = migrateTheme(j.value("theme", std::string("system")));
        settings.theme = isKnownTheme(theme) ? theme : "system";
        settings.language = i18n::normalizeLanguageSetting(
            j.value("language", std::string("system")));
        const auto welcome = j.find("welcome_seen");
        settings.welcomeSeen = welcome != j.end() && welcome->is_boolean() && welcome->get<bool>();
        const auto last = j.find("last_version");
        settings.lastVersion = last != j.end() && last->is_string() ? last->get<std::string>() : std::string();

        const auto fastFlags = j.find("fast_flags");
        if (fastFlags != j.end()) {
            settings.fastFlags.player = fastFlagsForTarget(*fastFlags, "player");
            settings.fastFlags.studio = fastFlagsForTarget(*fastFlags, "studio");
        }
        return settings;
    } catch (...) {
        return Settings{};
    }
}

void saveSettings(const std::string& installDir, const Settings& settings) {
    try {
        std::error_code ec;
        fs::create_directories(installDir, ec);

        nlohmann::json j;
        j["env_vars"] = settings.envVars;
        j["send_crash_reports"] = settings.sendCrashReports;
        j["channel"] = settings.channel;
        j["auto_update"] = settings.autoUpdate;
        j["webview_gpu"] = settings.webviewGpu;
        j["norollback"] = settings.noRollback;
        j["virtual_desktop"] = settings.virtualDesktop;
        j["wine_file_dialog"] = settings.wineFileDialog;
        j["debug_logging"] = settings.debugLogging;
        j["vsync"] = settings.vsync;
        j["parallel_shader_compile"] = settings.parallelShaderCompile;
        j["minimize_to_background"] = settings.minimizeToBackground;
        j["set_default_handler"] = settings.setDefaultHandler;
        j["gpu"] = settings.gpu;
        j["directx_runtime"] = settings.directxRuntime;
        j["discord_rpc"] = settings.discordRpc;
        j["server_region_notify"] = settings.serverRegionNotify;
        j["discord_join_button"] = settings.discordJoinButton;
        j["discord_game_status"] = settings.discordGameStatus;
        j["theme"] = settings.theme;
        j["language"] = settings.language;
        j["welcome_seen"] = settings.welcomeSeen;
        j["last_version"] = settings.lastVersion;
        j["fast_flags"] = {{"player", fastFlagsToJson(settings.fastFlags.player)},
                            {"studio", fastFlagsToJson(settings.fastFlags.studio)}};

        std::ofstream file(settingsFilePath(installDir), std::ios::binary);
        if (!file) return;
        file << j.dump(2);
    } catch (...) {
    }
}

std::vector<std::string> parseEnvPairs(const std::string& text) {
    std::vector<std::string> pairs;
    std::istringstream stream(text);
    std::string token;
    while (stream >> token) {
        if (token.find('=') != std::string::npos) {
            pairs.push_back(token);
        }
    }
    return pairs;
}

std::string joinEnvPairs(const std::vector<std::string>& pairs) {
    std::string text;
    for (const std::string& pair : pairs) {
        if (pair.empty()) continue;
        if (!text.empty()) text += " ";
        text += pair;
    }
    return text;
}

bool runsWineD3D(const Settings& settings) {
    if (settings.directxRuntime == "wined3d") return true;
    // DXVK needs a Vulkan 1.3 device
    return !vulkanRunsDxvk() && !bypassesSystemRequirements();
}

std::vector<std::string> launchEnvPairs(const Settings& settings) {
    std::vector<std::string> pairs;
    if (!settings.gpu.empty()) {
        pairs = gpuEnvForSelection(settings.gpu, enumerateGpus("/sys/class/drm"));
    }

    pairs.push_back(settings.webviewGpu ? "TUXBLOX_WEBVIEW_GPU=1" : "TUXBLOX_WEBVIEW_GPU=0");

    if (settings.virtualDesktop) {
        pairs.push_back("TUXBLOX_VIRTUAL_DESKTOP=1");
    }

    if (settings.wineFileDialog) {
        pairs.push_back("TUXBLOX_USE_WINE_FILE_DIALOG=1");
    }

    if (settings.debugLogging) {
        pairs.push_back("TUXBLOX_DEBUG=1");
    }

    if (runsWineD3D(settings)) {
        pairs.push_back("TUXBLOX_USE_WINED3D=1");
    }

    for (auto& pair : exportedEnvPairs(settings)) {
        pairs.push_back(std::move(pair));
    }
    return pairs;
}

std::vector<std::string> exportedEnvPairs(const Settings& settings) {
    return parseEnvPairs(settings.envVars);
}

void applyExportedEnv(const Settings& settings) {
    static std::map<std::string, std::optional<std::string>> inherited;

    std::set<std::string> wanted;
    for (const std::string& pair : exportedEnvPairs(settings)) {
        const size_t equals = pair.find('=');
        const std::string name = pair.substr(0, equals);
        if (name.empty()) continue;
        if (inherited.find(name) == inherited.end()) {
            const char* before = std::getenv(name.c_str());
            inherited[name] = before != nullptr ? std::optional<std::string>(before) : std::nullopt;
        }
        setenv(name.c_str(), pair.substr(equals + 1).c_str(), 1);
        wanted.insert(name);
    }

    for (auto it = inherited.begin(); it != inherited.end();) {
        if (wanted.count(it->first) != 0) {
            ++it;
            continue;
        }
        if (it->second.has_value()) {
            setenv(it->first.c_str(), it->second->c_str(), 1);
        } else {
            unsetenv(it->first.c_str());
        }
        it = inherited.erase(it);
    }
}

} // namespace tuxblox
