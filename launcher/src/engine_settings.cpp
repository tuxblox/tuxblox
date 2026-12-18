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
#include "system_requirements.h"
#include "i18n.h"

#include <algorithm>

namespace tuxblox {

namespace {

EngineOption automatic() { return {i18n::tr("Automatic"), "", {}}; }

EngineOption samples(const char *pLabel, const char *pValue) {
    return {pLabel, pValue, {{"FIntDebugForceMSAASamples", pValue}}};
}

EngineOption textureLevel(const char *pValue) {
    return {i18n::trf("Level {0}", {pValue}),
            pValue,
            {{"DFFlagTextureQualityOverrideEnabled", "True"}, {"DFIntTextureQualityOverride", pValue}}};
}

EngineOption qualityLevel(const char *pValue) {
    return {i18n::trf("Level {0}", {pValue}), pValue, {{"DFIntDebugFRMQualityLevelOverride", pValue}}};
}

EngineOption toggled(const char *pFlag) { return {i18n::tr("On"), "on", {{pFlag, "True"}}}; }

EngineOption studs(const char *pFlag, const char *pValue) {
    return {i18n::trf("{0} studs", {pValue}), pValue, {{pFlag, pValue}}};
}

std::vector<EngineSetting> build() {
    const std::string rendering = i18n::tr("Rendering");
    const std::string geometry = i18n::tr("Geometry");
    std::vector<EngineSetting> list;

    const bool vulkanUsable = vulkanRunsDxvk() || bypassesSystemRequirements();

    const EngineOption vulkan{"Vulkan", "vulkan", {{"FFlagDebugGraphicsPreferVulkan", "True"}}};
    const EngineOption openGl{"OpenGL", "opengl", {{"FFlagDebugGraphicsPreferOpenGL", "True"}}};

    EngineSetting playerApi;
    playerApi.key = "graphics-api-player";
    playerApi.section = rendering;
    playerApi.title = i18n::tr("Graphics API");
    playerApi.only = LaunchTarget::Player;
    playerApi.options = vulkanUsable ? std::vector<EngineOption>{automatic(), vulkan, openGl,
                         {"Metal", "metal", {{"FFlagDebugGraphicsPreferMetal", "True"}}}}
                                     : std::vector<EngineOption>{openGl};
    list.push_back(playerApi);

    EngineSetting studioApi;
    studioApi.key = "graphics-api-studio";
    studioApi.section = rendering;
    studioApi.title = i18n::tr("Graphics API");
    studioApi.only = LaunchTarget::Studio;
    studioApi.options = vulkanUsable ? std::vector<EngineOption>{automatic(), vulkan, openGl,
                         {"DirectX 11", "d3d11", {{"FFlagDebugGraphicsPreferD3D11", "True"}}}}
                                     : std::vector<EngineOption>{openGl};
    list.push_back(studioApi);

    EngineSetting msaa;
    msaa.key = "anti-aliasing";
    msaa.section = rendering;
    msaa.title = i18n::tr("Anti-aliasing");
    msaa.options = {automatic(), samples(i18n::tr("Off"), "0"), samples("2x", "2"), samples("4x", "4"),
                    samples("8x", "8")};
    list.push_back(msaa);

    EngineSetting texture;
    texture.key = "texture-quality";
    texture.section = rendering;
    texture.title = i18n::tr("Texture quality");
    texture.options = {automatic(), textureLevel("0"), textureLevel("1"), textureLevel("2"),
                       textureLevel("3")};
    list.push_back(texture);

    EngineSetting quality;
    quality.key = "quality-level";
    quality.section = rendering;
    quality.title = i18n::tr("Graphics quality level");
    quality.options = {automatic()};
    for (const char *pLevel : {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"}) {
        quality.options.push_back(qualityLevel(pLevel));
    }
    list.push_back(quality);

    const struct {
        const char *pKey;
        const char *pTitle;
        const char *pSubtitle;
        const char *pFlag;
    } Switches[] = {
        {"ignore-dpi", "Ignore display scaling", "Renders at full resolution on scaled displays",
         "DFFlagDisableDPIScale"},
        {"alt-enter", "Handle Alt+Enter in Roblox", "Lets Roblox switch to full screen itself",
         "FFlagHandleAltEnterFullscreenManually"},
        {"grey-sky", "Disable the skybox", nullptr, "FFlagDebugSkyGray"},
        {"pause-voxel", "Pause voxel lighting", "Stops lighting updates for better performance",
         "DFFlagDebugPauseVoxelizer"},
    };
    for (const auto &entry : Switches) {
        EngineSetting setting;
        setting.key = entry.pKey;
        setting.section = rendering;
        setting.title = i18n::tr(entry.pTitle);
        if (entry.pSubtitle != nullptr) setting.subtitle = i18n::tr(entry.pSubtitle);
        setting.control = EngineControl::Toggle;
        setting.options = {{i18n::tr("Off"), "", {}}, toggled(entry.pFlag)};
        list.push_back(setting);
    }

    EngineSetting occlusion;
    occlusion.key = "occlusion-threads";
    occlusion.section = rendering;
    occlusion.title = i18n::tr("Occlusion worker threads");
    occlusion.only = LaunchTarget::Studio;
    occlusion.options = {automatic()};
    for (const char *pCount : {"1", "2", "4", "8"}) {
        occlusion.options.push_back({pCount, pCount, {{"FIntOcclusionWorkerThreadCount", pCount}}});
    }
    list.push_back(occlusion);

    EngineSetting mesh;
    mesh.key = "mesh-detail";
    mesh.section = geometry;
    mesh.title = i18n::tr("Solid model detail distance");
    mesh.subtitle = i18n::tr("How far away solid-model parts switch to lower detail");
    mesh.options = {automatic()};
    for (const char *pDistance : {"100", "250", "500", "1000"}) {
        mesh.options.push_back(studs("DFIntCSGLevelOfDetailSwitchingDistance", pDistance));
    }
    list.push_back(mesh);

    EngineSetting grass;
    grass.key = "grass-distance";
    grass.section = geometry;
    grass.title = i18n::tr("Grass distance");
    grass.options = {automatic(),
                     {i18n::tr("Off"),
                      "0",
                      {{"FIntFRMMinGrassDistance", "0"}, {"FIntFRMMaxGrassDistance", "0"}}}};
    for (const char *pDistance : {"100", "250", "500"}) {
        grass.options.push_back(studs("FIntFRMMaxGrassDistance", pDistance));
    }
    list.push_back(grass);

    EngineSetting movement;
    movement.key = "grass-movement";
    movement.section = geometry;
    movement.title = i18n::tr("Grass movement");
    movement.control = EngineControl::Slider;
    movement.sliderFlag = "FIntGrassMovementReducedMotionFactor";
    movement.min = 0;
    movement.max = 100;
    movement.suffix = "%";
    list.push_back(movement);

    const std::string interfaceSection = i18n::tr("Interface");

    EngineSetting menu;
    menu.key = "luau-system-menu";
    menu.section = interfaceSection;
    menu.title = i18n::tr("Luau system menu");
    menu.subtitle = i18n::tr("Studio draws its own menu bar instead of asking the system for one");
    menu.only = LaunchTarget::Studio;
    menu.control = EngineControl::Toggle;
    menu.options = {{i18n::tr("Off"), "", {}},
                    {i18n::tr("On"),
                     "on",
                     {{"FFlagEnableLuauSystemMenu", "True"}, {"FFlagEnableSystemMenuController4", "True"}}}};
    list.push_back(menu);

    EngineSetting dialogs;
    dialogs.key = "new-place-dialogs";
    dialogs.section = interfaceSection;
    dialogs.title = i18n::tr("New Open and Save dialogs");
    dialogs.only = LaunchTarget::Studio;
    dialogs.control = EngineControl::Toggle;
    dialogs.options = {
        {i18n::tr("Off"), "", {}},
        {i18n::tr("On"), "on", {{"FFlagNewOpenPlaceDialog2", "True"}, {"FFlagNewSavePlaceDialog2", "True"}}}};
    list.push_back(dialogs);

    return list;
}

} // namespace

const std::vector<EngineSetting> &engineSettings() {
    static const std::vector<EngineSetting> list = build();
    return list;
}

std::vector<std::string> engineFlagNames(const EngineSetting &setting) {
    std::vector<std::string> names;
    if (!setting.sliderFlag.empty()) names.push_back(setting.sliderFlag);
    for (const EngineOption &option : setting.options) {
        for (const FastFlag &flag : option.flags) {
            if (std::find(names.begin(), names.end(), flag.name) == names.end()) {
                names.push_back(flag.name);
            }
        }
    }
    return names;
}

std::vector<FastFlag> engineFlags(const EngineSetting &setting, const std::string &value) {
    if (value.empty()) return {};
    if (setting.control == EngineControl::Slider) return {{setting.sliderFlag, value}};
    for (const EngineOption &option : setting.options) {
        if (option.value == value) return option.flags;
    }
    return {};
}

std::string engineValue(const EngineSetting &setting, const std::vector<FastFlag> &flags) {
    auto valueOf = [&flags](const std::string &name) {
        for (const FastFlag &flag : flags) {
            if (flag.name == name) return flag.value;
        }
        return std::string();
    };

    if (setting.control == EngineControl::Slider) return valueOf(setting.sliderFlag);

    for (const EngineOption &option : setting.options) {
        if (option.flags.empty()) continue;
        bool matches = true;
        for (const FastFlag &flag : option.flags) {
            if (valueOf(flag.name) != flag.value) matches = false;
        }
        if (matches) return option.value;
    }
    return std::string();
}

void applyEngineSetting(std::vector<FastFlag> &flags, const EngineSetting &setting,
                        const std::string &value) {
    const std::vector<std::string> owned = engineFlagNames(setting);
    flags.erase(std::remove_if(flags.begin(), flags.end(),
                               [&owned](const FastFlag &flag) {
                                   return std::find(owned.begin(), owned.end(), flag.name) != owned.end();
                               }),
                flags.end());
    for (const FastFlag &flag : engineFlags(setting, value)) flags.push_back(flag);
}

} // namespace tuxblox
