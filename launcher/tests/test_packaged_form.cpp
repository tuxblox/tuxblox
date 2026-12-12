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
#include <cassert>
#include <cstdlib>
#include <cstring>

int main() {
    using namespace tuxblox;

    assert(parsePackagedForm(nullptr) == PackagedForm::None);
    assert(parsePackagedForm("") == PackagedForm::None);
    assert(parsePackagedForm("native") == PackagedForm::None);
    assert(parsePackagedForm("snap") == PackagedForm::None);
    assert(parsePackagedForm("FLATPAK") == PackagedForm::None);
    assert(parsePackagedForm("flatpak") == PackagedForm::Flatpak);
    assert(parsePackagedForm("appimage") == PackagedForm::AppImage);

    setenv("TUXBLOX_PACKAGED_FORM", "flatpak", 1);
    assert(isPackaged() && isFlatpak());
    assert(std::strcmp(packagedFormName(), "flatpak") == 0);
    return 0;
}
