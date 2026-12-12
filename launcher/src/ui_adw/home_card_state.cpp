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

#include "home_card_state.h"
#include "i18n.h"

namespace tuxblox {

CardState cardState(LaunchTarget target, bool installed, int sessions, bool stopping,
                     bool launchPending) {
    CardState state;
    const bool playerRunning = target == LaunchTarget::Player && sessions > 0;
    if (playerRunning) {
        state.launchLabel = stopping ? i18n::tr("Stopping…") : i18n::tr("Stop");
        state.launchStops = true;
        return state;
    }

    if (!installed) {
        state.launchLabel = i18n::tr("Install & Launch");
    } else {
        state.launchLabel = i18n::tr("Launch");
    }

    if (launchPending && !state.launchStops) {
        state.launchLabel = installed ? i18n::tr("Starting…") : i18n::tr("Installing…");
        state.launchDisabled = true;
    }
    return state;
}

} // namespace tuxblox
