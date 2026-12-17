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

#include "FlagManager.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
    using namespace tuxblox;

    {
        assert(isFlagName("tuxbloxEnableChristmasTheme"));
        assert(isFlagName("tuxbloxMacMenuBar"));
        assert(isFlagName("tuxbloxEnableChristmasTheme"));   // still read, for published sets
        assert(!isFlagName("somethingElse"));
        assert(!isFlagName("tuxblox"));   // a prefix and nothing else is not a name
        assert(!isFlagName(""));
    }

    {
        const FlagTable both = parseFlagJson(R"({"tuxbloxA":"yes","tuxbloxB":4})", false);
        assert(both.size() == 2);
        assert(both.at("tuxbloxA").type == FlagType::String);
        assert(both.at("tuxbloxB").type == FlagType::Int);
        assert(parseFlagJson(R"({"tuxbloxB":true})", false).at("tuxbloxB").type == FlagType::Bool);
    }

    {
        assert(parseFlagJson(R"({"tuxbloxB":4.5})", false).empty());      // not an integer
        // Past int64: nlohmann parses this as UNSIGNED, is_number_integer() is true, and
        // get<int64_t>() wraps it to a large negative. A flag set large and positive
        // would arrive at every install as its negative twin, so it is refused instead.
        assert(parseFlagJson(R"({"tuxbloxB":9223372036854775808})", false).empty());
        assert(parseFlagJson(R"({"tuxbloxB":18446744073709551615})", false).empty());
        assert(parseFlagJson(R"({"tuxbloxB":1e300})", false).empty());
        // The edges themselves still work.
        assert(parseFlagJson(R"({"tuxbloxB":9223372036854775807})", false)
                   .at("tuxbloxB").integer == 9223372036854775807LL);
        assert(parseFlagJson(R"({"unknownPrefix":true})", false).empty());
        assert(parseFlagJson(R"({"tuxbloxA":{"nested":true}})", false).empty());
        assert(parseFlagJson(R"({"tuxbloxA":[true]})", false).empty());
        assert(parseFlagJson(R"({"tuxbloxA":null})", false).empty());
    }

    // Not a flat object at all. Every one of these leaves the lower sources alone.
    {
        assert(parseFlagJson("[1,2,3]", false).empty());
        assert(parseFlagJson("\"a string\"", false).empty());
        assert(parseFlagJson("42", false).empty());
        assert(parseFlagJson("null", false).empty());
        assert(parseFlagJson("not json at all", false).empty());
        assert(parseFlagJson("", false).empty());
        assert(parseFlagJson("{", false).empty());
    }

    // The client enforces the local-only list; the server is not trusted to respect it.
    // corrected by updating, because updating is what it stops.
    {
        assert(isLocalOnlyFlag("tuxbloxDisableUpdater"));
        // Read before any route has loaded the flags, so a value from the server could not be seen anyway.
        assert(isLocalOnlyFlag("tuxbloxBypassSystemRequirements"));
        assert(!isLocalOnlyFlag("tuxbloxEnableChristmasTheme"));
        assert(parseFlagJson(R"({"tuxbloxDisableUpdater":true})", true).empty());
        assert(parseFlagJson(R"({"tuxbloxDisableUpdater":true})", false).size() == 1);
        // The rest of a server answer survives its presence.
        assert(parseFlagJson(R"({"tuxbloxDisableUpdater":true,"tuxbloxA":true})", true).size() == 1);
    }

    // Values round-trip with their type.
    {
        const FlagTable t = parseFlagJson(
            R"({"tuxbloxA":true,"tuxbloxStringB":"2026-10-16","tuxbloxIntC":6})", false);
        assert(t.size() == 3);
        assert(t.at("tuxbloxA").boolean == true);
        assert(t.at("tuxbloxStringB").text == "2026-10-16");
        assert(t.at("tuxbloxIntC").integer == 6);
        // A negative and a large integer survive as themselves.
        const FlagTable big = parseFlagJson(R"({"tuxbloxIntA":-1,"tuxbloxB":9007199254740993})", false);
        assert(big.at("tuxbloxIntA").integer == -1);
        assert(big.at("tuxbloxB").integer == 9007199254740993LL);
    }

    // Merge is per key: a key the higher source does not set is left alone, and a key
    // only the higher source has is added -- which is how a flag is introduced ahead of
    // the release that reads it.
    {
        FlagTable base = parseFlagJson(R"({"tuxbloxA":false,"tuxbloxB":1})", false);
        const FlagTable higher = parseFlagJson(R"({"tuxbloxA":true,"tuxbloxStringC":"x"})", false);
        mergeFlagsOver(base, higher);
        assert(base.size() == 3);
        assert(base.at("tuxbloxA").boolean == true);   // overridden
        assert(base.at("tuxbloxB").integer == 1);       // untouched
        assert(base.at("tuxbloxStringC").text == "x");     // introduced
    }

    // Merging an empty table changes nothing -- which is what a failed fetch looks like.
    {
        FlagTable base = parseFlagJson(R"({"tuxbloxA":true})", false);
        mergeFlagsOver(base, FlagTable{});
        assert(base.size() == 1 && base.at("tuxbloxA").boolean == true);
    }

    printf("flag_table: all tests passed\n");
    return 0;
}
