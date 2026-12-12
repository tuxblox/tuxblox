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

#include "desktop_integration.h"
#include <cstdlib>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

bool claims(const std::vector<std::string>& schemes, const std::string& wanted) {
    return std::find(schemes.begin(), schemes.end(), wanted) != schemes.end();
}

} // namespace

int main(int argc, char** argv) {
    using namespace tuxblox;
    const std::string mount = "/tmp/.mount_TuxBlAbc123/usr/tuxblox/TuxBloxLauncher";
    if (argc > 1 && std::string(argv[1]) == "appimage") {
        setenv("TUXBLOX_PACKAGED_FORM", "appimage", 1);
        setenv("APPIMAGE", "/home/a/Downloads/TuxBlox.AppImage", 1);
        assert(launcherCommandPath(mount) == "/home/a/Downloads/TuxBlox.AppImage");
        unsetenv("APPIMAGE");
        assert(launcherCommandPath(mount) == mount);
        printf("  an AppImage names its own image file\n");
        return 0;
    }

    // The setting says whether TuxBlox asks at all, so whoever holds the type does not decide it.
    assert(shouldClaimAssociation(""));
    assert(shouldClaimAssociation("org.vinegarhq.Sober.desktop"));
    assert(shouldClaimAssociation("org.vinegarhq.Vinegar.desktop"));
    assert(shouldClaimAssociation("firefox.desktop"));
    assert(shouldClaimAssociation("tuxblox-player-handler.desktop"));

    // A development handler is put there by hand to test a build, so it outranks the installed one.
    assert(!shouldClaimAssociation("tuxblox-player-dev.desktop"));
    assert(!shouldClaimAssociation("tuxblox-studio-dev.desktop"));

    assert(handlerServesLaunch("tuxblox-player-handler.desktop", true));
    assert(handlerServesLaunch("tuxblox-player-handler.desktop", false));
    assert(handlerServesLaunch("tuxblox-studio-handler.desktop", true));
    assert(!handlerServesLaunch("tuxblox-studio-handler.desktop", false));

    {
        const std::string text =
            "[Added Associations]\n"
            "application/x-roblox-place=someone-else.desktop;\n"
            "\n"
            "[Default Applications]\n"
            "x-scheme-handler/roblox=other-roblox.desktop\n"
            "application/x-roblox-place=tuxblox-studio-place.desktop;fallback.desktop;\n"
            "text/xml=chromium.desktop\n";

        assert(explicitDefaultFor(text, "x-scheme-handler/roblox") == "other-roblox.desktop");
        assert(explicitDefaultFor(text, "application/x-roblox-place") == "tuxblox-studio-place.desktop");

        assert(explicitDefaultFor(text, "application/x-roblox-place+xml").empty());
        assert(explicitDefaultFor(text, "application/x-roblox-model").empty());

        assert(explicitDefaultFor("[Added Associations]\napplication/x-roblox-place=a.desktop\n",
                                  "application/x-roblox-place")
                   .empty());

        assert(explicitDefaultFor("[Default Applications]\napplication/x-roblox-place+xml=a.desktop\n",
                                  "application/x-roblox-place")
                   .empty());
    }

    assert(explicitDefaultFor("", "application/x-roblox-place").empty());
    assert(explicitDefaultFor("not an ini file at all", "application/x-roblox-place").empty());
    assert(explicitDefaultFor("[Default Applications]\napplication/x-roblox-place=\n",
                              "application/x-roblox-place")
               .empty());

    {
        assert(schemesToClaim(false, false).empty());
        assert(!shouldClaimPlaceFiles(false));
    }
    // A Player claims roblox:// and roblox-player:// only.
    {
        const std::vector<std::string> schemes = schemesToClaim(true, false);
        assert(schemes.size() == 2);
        assert(claims(schemes, "x-scheme-handler/roblox"));
        assert(claims(schemes, "x-scheme-handler/roblox-player"));
        assert(!claims(schemes, "x-scheme-handler/roblox-studio"));
        assert(!shouldClaimPlaceFiles(false));
    }
    {
        const std::vector<std::string> schemes = schemesToClaim(false, true);
        assert(schemes.size() == 2);
        assert(claims(schemes, "x-scheme-handler/roblox-studio"));
        assert(claims(schemes, "x-scheme-handler/roblox-studio-auth"));
        assert(!claims(schemes, "x-scheme-handler/roblox"));
        assert(shouldClaimPlaceFiles(true));
    }
    // both installed: all four.
    {
        assert(schemesToClaim(true, true).size() == 4);
    }

    {
        const auto there = [](const std::string&) { return true; };
        const auto gone = [](const std::string&) { return false; };
        const std::string installed =
            "[Desktop Entry]\nName=TuxBlox\nExec=\"/home/a/.tuxblox/TuxBloxLauncher\" %u\n";

        assert(launcherNamedByEntry("Exec=\"/home/a/.tuxblox/TuxBloxLauncher\" %u") ==
               "/home/a/.tuxblox/TuxBloxLauncher");
        assert(launcherNamedByEntry("Exec=/home/a/.tuxblox/TuxBloxLauncher --launch-studio") ==
               "/home/a/.tuxblox/TuxBloxLauncher");
        assert(launcherNamedByEntry("Exec=").empty());

        // A build tree's launcher leaves the installed one's entries alone.
        assert(entriesOwnedByAnother(installed, "/home/a/src/build/TuxBloxLauncher", there));
        // the installed one still maintains its own.
        assert(!entriesOwnedByAnother(installed, "/home/a/.tuxblox/TuxBloxLauncher", there));
        assert(!entriesOwnedByAnother(installed, "/home/a/src/build/TuxBloxLauncher", gone));
        // nothing written yet is nobody's.
        assert(!entriesOwnedByAnother("", "/home/a/src/build/TuxBloxLauncher", there));
        assert(!entriesOwnedByAnother("[Desktop Entry]\nName=TuxBlox\n",
                                      "/home/a/src/build/TuxBloxLauncher", there));
        printf("  entries stay with the launcher that owns them\n");
    }

    {
        setenv("APPIMAGE", "/home/a/Downloads/TuxBlox.AppImage", 1);
        assert(launcherCommandPath(mount) == mount);
        unsetenv("APPIMAGE");
        printf("  a native install names the binary it runs\n");
    }

    printf("desktop_integration: all tests passed\n");
    return 0;
}
