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

#include "ui_adw/home_card_state.h"

#include <cassert>
#include <cstdio>

int main() {
    using namespace tuxblox;

    {
        CardState starting = cardState(LaunchTarget::Studio, false, 0, false, true);
        assert(starting.launchLabel == "Installing\xE2\x80\xA6");
        assert(starting.launchDisabled);
        assert(!starting.launchStops);
    }
    {
        CardState started = cardState(LaunchTarget::Studio, true, 0, false, true);
        assert(started.launchLabel == "Starting\xE2\x80\xA6");
        assert(started.launchDisabled);
    }
    {
        CardState live = cardState(LaunchTarget::Studio, true, 1, false, false);
        assert(!live.launchDisabled);
    }
    {
        CardState player = cardState(LaunchTarget::Player, true, 1, false, false);
        assert(player.launchStops);
    }

    CardState fresh = cardState(LaunchTarget::Player, false, 0, false, false);
    assert(fresh.launchLabel == "Install & Launch");
    assert(!fresh.launchStops);

    // installed and idle.
    CardState idlePlayer = cardState(LaunchTarget::Player, true, 0, false, false);
    assert(idlePlayer.launchLabel == "Launch");
    assert(!idlePlayer.launchStops);

    CardState idleStudio = cardState(LaunchTarget::Studio, true, 0, false, false);
    assert(idleStudio.launchLabel == "Launch");
    assert(!idleStudio.launchStops);

    CardState livePlayer = cardState(LaunchTarget::Player, true, 1, false, false);
    assert(livePlayer.launchLabel == "Stop");
    assert(livePlayer.launchStops);

    CardState stoppingPlayer = cardState(LaunchTarget::Player, true, 1, true, false);
    assert(stoppingPlayer.launchLabel == "Stopping\xE2\x80\xA6");
    assert(stoppingPlayer.launchStops);

    for (int sessions : {1, 2, 12}) {
        CardState studio = cardState(LaunchTarget::Studio, true, sessions, false, false);
        assert(studio.launchLabel == "Launch");
        assert(!studio.launchStops);
        assert(!studio.launchDisabled);
    }

    CardState stoppingStudio = cardState(LaunchTarget::Studio, true, 3, true, false);
    assert(stoppingStudio.launchLabel == "Launch");
    assert(!stoppingStudio.launchStops);

    CardState orphan = cardState(LaunchTarget::Studio, false, 1, false, false);
    assert(orphan.launchLabel == "Install & Launch");
    assert(!orphan.launchStops);

    // A running Player is stoppable.
    {
        CardState running = cardState(LaunchTarget::Player, true, 1, false, false);
        assert(running.launchStops);
        assert(!running.launchDisabled);
        assert(running.launchLabel == "Stop");
    }
    // an idle Player offers a launch.
    {
        CardState on = cardState(LaunchTarget::Player, true, 0, false, false);
        assert(on.launchLabel == "Launch");
        assert(!on.launchDisabled);
    }

    std::printf("home_card_state: all tests passed\n");
    return 0;
}
