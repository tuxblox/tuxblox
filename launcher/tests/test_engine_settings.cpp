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


#include "engine_settings.h"

#include <cassert>
#include <cstdio>
#include <string>

using namespace tuxblox;

namespace {

const EngineSetting &byKey(const std::string &key) {
    for (const EngineSetting &setting : engineSettings()) {
        if (setting.key == key) return setting;
    }
    assert(false && "no such engine setting");
    return engineSettings().front();
}

std::string valueOf(const std::vector<FastFlag> &flags, const std::string &name) {
    for (const FastFlag &flag : flags) {
        if (flag.name == name) return flag.value;
    }
    return std::string();
}

void automaticWritesNothing() {
    assert(engineFlags(byKey("grey-sky"), "").empty());
    assert(engineFlags(byKey("anti-aliasing"), "").empty());
    assert(engineFlags(byKey("grass-movement"), "").empty());
}

void aChoiceWritesItsFlags() {
    const std::vector<FastFlag> flags = engineFlags(byKey("anti-aliasing"), "4");
    assert(flags.size() == 1);
    assert(flags.front().name == "FIntDebugForceMSAASamples");
    assert(flags.front().value == "4");

    const std::vector<FastFlag> texture = engineFlags(byKey("texture-quality"), "2");
    assert(valueOf(texture, "DFFlagTextureQualityOverrideEnabled") == "True");
    assert(valueOf(texture, "DFIntTextureQualityOverride") == "2");
}

void aSliderWritesItsNumber() {
    const std::vector<FastFlag> flags = engineFlags(byKey("grass-movement"), "40");
    assert(flags.size() == 1);
    assert(flags.front().name == "FIntGrassMovementReducedMotionFactor");
    assert(flags.front().value == "40");
}

void aValueIsReadBack() {
    std::vector<FastFlag> flags;
    applyEngineSetting(flags, byKey("anti-aliasing"), "2");
    assert(engineValue(byKey("anti-aliasing"), flags) == "2");
    applyEngineSetting(flags, byKey("grass-movement"), "70");
    assert(engineValue(byKey("grass-movement"), flags) == "70");
    applyEngineSetting(flags, byKey("grey-sky"), "on");
    assert(engineValue(byKey("grey-sky"), flags) == "on");
}

void anUnsetSettingReadsAsAutomatic() {
    const std::vector<FastFlag> flags{{"FFlagSomethingElse", "True"}};
    assert(engineValue(byKey("anti-aliasing"), flags).empty());
    assert(engineValue(byKey("grey-sky"), flags).empty());
}

void applyingReplacesRatherThanRepeats() {
    std::vector<FastFlag> flags;
    applyEngineSetting(flags, byKey("anti-aliasing"), "4");
    applyEngineSetting(flags, byKey("anti-aliasing"), "2");
    assert(flags.size() == 1);
    assert(flags.front().value == "2");

    applyEngineSetting(flags, byKey("anti-aliasing"), "");
    assert(flags.empty());
}

void applyingLeavesOtherFlagsAlone() {
    std::vector<FastFlag> flags{{"FFlagSomethingElse", "True"}};
    applyEngineSetting(flags, byKey("grey-sky"), "on");
    assert(flags.size() == 2);
    applyEngineSetting(flags, byKey("grey-sky"), "");
    assert(flags.size() == 1);
    assert(flags.front().name == "FFlagSomethingElse");
}

// A setting that writes several flags has to clear all of them, or a stale half stays behind and wins.
void clearingDropsEveryFlagTheSettingOwns() {
    std::vector<FastFlag> flags;
    applyEngineSetting(flags, byKey("texture-quality"), "3");
    assert(flags.size() == 2);
    applyEngineSetting(flags, byKey("texture-quality"), "");
    assert(flags.empty());
}

void noTwoSettingsShareAFlag() {
    for (const EngineSetting &a : engineSettings()) {
        for (const EngineSetting &b : engineSettings()) {
            if (a.key == b.key) continue;
            // one app's flags are a different file from the other's
            if (a.only && b.only && *a.only != *b.only) continue;
            for (const std::string &name : engineFlagNames(a)) {
                for (const std::string &other : engineFlagNames(b)) {
                    assert(name != other);
                }
            }
        }
    }
}

void everySettingHasATitleAndASection() {
    assert(!engineSettings().empty());
    for (const EngineSetting &setting : engineSettings()) {
        assert(!setting.key.empty());
        assert(!setting.title.empty());
        assert(!setting.section.empty());
        if (setting.control == EngineControl::Slider) {
            assert(setting.max > setting.min);
            assert(!setting.sliderFlag.empty());
        } else {
            assert(setting.options.size() >= 2);
            assert(setting.options.front().value.empty());
        }
    }
}

} // namespace

int main() {
    automaticWritesNothing();
    aChoiceWritesItsFlags();
    aSliderWritesItsNumber();
    aValueIsReadBack();
    anUnsetSettingReadsAsAutomatic();
    applyingReplacesRatherThanRepeats();
    applyingLeavesOtherFlagsAlone();
    clearingDropsEveryFlagTheSettingOwns();
    noTwoSettingsShareAFlag();
    everySettingHasATitleAndASection();
    std::printf("engine_settings: all tests passed\n");
    return 0;
}
