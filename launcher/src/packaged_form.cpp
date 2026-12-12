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

#include "packaged_form.h"
#include <cstdlib>
#include <cstring>

namespace tuxblox {

PackagedForm parsePackagedForm(const char* value) {
    if (!value) return PackagedForm::None;
    if (std::strcmp(value, "flatpak") == 0) return PackagedForm::Flatpak;
    if (std::strcmp(value, "appimage") == 0) return PackagedForm::AppImage;
    return PackagedForm::None;
}

PackagedForm packagedForm() {
    static const PackagedForm form = parsePackagedForm(std::getenv("TUXBLOX_PACKAGED_FORM"));
    return form;
}

bool isPackaged() { return packagedForm() != PackagedForm::None; }

bool isFlatpak() { return packagedForm() == PackagedForm::Flatpak; }

const char* packagedFormName() {
    switch (packagedForm()) {
    case PackagedForm::Flatpak: return "flatpak";
    case PackagedForm::AppImage: return "appimage";
    default: return "native";
    }
}

} // namespace tuxblox
