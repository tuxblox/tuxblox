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
#include "lnk_resolver.h"
#include "settings.h"

#include <optional>
#include <string>
#include <vector>

namespace tuxblox {

enum class EngineControl { Choice, Toggle, Slider };

struct EngineOption {
    std::string label;
    std::string value;
    std::vector<FastFlag> flags;
};

struct EngineSetting {
    std::string key;
    std::string section;
    std::string title;
    std::string subtitle;
    std::optional<LaunchTarget> only;
    EngineControl control = EngineControl::Choice;
    std::vector<EngineOption> options;
    std::string sliderFlag;
    int min = 0;
    int max = 100;
    std::string suffix;
};

const std::vector<EngineSetting> &engineSettings();

std::vector<std::string> engineFlagNames(const EngineSetting &setting);

std::vector<FastFlag> engineFlags(const EngineSetting &setting, const std::string &value);

std::string engineValue(const EngineSetting &setting, const std::vector<FastFlag> &flags);

void applyEngineSetting(std::vector<FastFlag> &flags, const EngineSetting &setting,
                        const std::string &value);

} // namespace tuxblox
