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

#include "ui_payload.h"
#include "checksum.h"
#include <cassert>
#include <cstdio>
#include <string>

static const unsigned char* bytes(const std::string& s) {
    return reinterpret_cast<const unsigned char*>(s.data());
}

int main() {
    using namespace tuxblox;

    const std::string stack = "pretend this is a tarball";
    const std::string uiBinary = "pretend this is a program";
    const std::string stackSha = sha256Bytes(bytes(stack), stack.size());
    const std::string uiSha = sha256Bytes(bytes(uiBinary), uiBinary.size());

    {
        UiStackPayload empty;
        assert(!empty.hasStack());
        assert(!empty.hasUiBinary());
        assert(uiPayloadDigest(empty).empty());
        assert(!uiStackPayloadMatches(empty));
    }

    {
        UiStackPayload p;
        p.stack = bytes(stack);
        p.stackSize = stack.size();
        p.stackSha256 = stackSha;
        assert(p.hasStack());
        assert(!p.hasUiBinary());
        assert(uiStackPayloadMatches(p));
        assert(uiPayloadDigest(p) == stackSha);
    }

    UiStackPayload full;
    full.stack = bytes(stack);
    full.stackSize = stack.size();
    full.stackSha256 = stackSha;
    full.uiBinary = bytes(uiBinary);
    full.uiBinarySize = uiBinary.size();
    full.uiBinarySha256 = uiSha;
    assert(full.hasStack() && full.hasUiBinary());
    assert(uiStackPayloadMatches(full));
    assert(uiPayloadDigest(full).size() == 64);
    assert(uiPayloadDigest(full) != stackSha);
    {
        UiStackPayload other = full;
        other.uiBinarySha256 = sha256Bytes(bytes(stack), stack.size());
        assert(uiPayloadDigest(other) != uiPayloadDigest(full));
    }

    {
        UiStackPayload p = full;
        p.stackSha256 = std::string(64, 'f');
        assert(!uiStackPayloadMatches(p));
    }
    {
        UiStackPayload p = full;
        p.uiBinarySha256 = std::string(64, 'f');
        assert(!uiStackPayloadMatches(p));
    }

    {
        UiStackPayload p = full;
        p.stackSha256 = "short";
        assert(!p.hasStack());
        assert(!uiStackPayloadMatches(p));
    }

    assert(!uiStackPayload().hasStack());
    setUiStackPayload(full);
    assert(uiStackPayload().hasStack());
    assert(uiStackPayload().stackSha256 == stackSha);
    setUiStackPayload(UiStackPayload());
    assert(!uiStackPayload().hasStack());

    printf("ui_payload: all tests passed\n");
    return 0;
}
