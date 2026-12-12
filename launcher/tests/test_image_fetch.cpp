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

#include "image_fetch.h"

#include <cassert>
#include <cstdio>
#include <string>

using namespace tuxblox;

namespace {

void only_https_is_allowed() {
    assert(imageUrlAllowed("https://tuxblox.net/a.png"));
    assert(!imageUrlAllowed("http://tuxblox.net/a.png"));
    assert(!imageUrlAllowed("HTTPS://tuxblox.net/a.png"));
    assert(!imageUrlAllowed("file:///etc/passwd"));
    assert(!imageUrlAllowed("ftp://tuxblox.net/a.png"));
    assert(!imageUrlAllowed("//tuxblox.net/a.png"));
    assert(!imageUrlAllowed("tuxblox.net/a.png"));
    assert(!imageUrlAllowed(""));
    assert(!imageUrlAllowed("https://"));
}

void a_whitespace_or_control_character_is_refused() {
    assert(!imageUrlAllowed("https://tuxblox.net/a b.png"));
    assert(!imageUrlAllowed("https://tuxblox.net/a\nb.png"));
    assert(!imageUrlAllowed("https://tuxblox.net/a\rb.png"));
    assert(!imageUrlAllowed(std::string("https://tuxblox.net/a\0b.png", 27)));
}

void an_absurdly_long_address_is_refused() {
    assert(!imageUrlAllowed("https://tuxblox.net/" + std::string(4000, 'a')));
}

void a_refused_address_never_reaches_the_network() {
    assert(fetchImage("http://127.0.0.1:1/a.png").empty());
    assert(fetchImage("file:///etc/passwd").empty());
}

void the_cap_abandons_rather_than_truncates() {
    std::string body;
    assert(appendCapped(body, "1234", 4, 8));
    assert(body == "1234");
    assert(appendCapped(body, "5678", 4, 8));
    assert(body == "12345678");

    assert(!appendCapped(body, "9", 1, 8));
    assert(body == "12345678");
}

void a_single_chunk_larger_than_the_cap_is_refused() {
    std::string body;
    assert(!appendCapped(body, "123456789", 9, 8));
    assert(body.empty());
}

void the_cap_arithmetic_does_not_wrap() {
    std::string body(8, 'x');
    assert(!appendCapped(body, "y", 1, 8));
    std::string empty;
    assert(!appendCapped(empty, "y", 1, 0));
}

void a_zero_cap_fetches_nothing() {
    assert(fetchImage("https://tuxblox.net/a.png", 0).empty());
}

void only_real_image_bytes_are_accepted() {
    assert(imageBytes(std::string("\x89PNG\r\n\x1a\n", 8) + "rest"));
    assert(imageBytes(std::string("\xff\xd8\xff", 3) + "rest"));
    assert(imageBytes("GIF89a and the rest"));
    assert(imageBytes("RIFF\x01\x02\x03\x04WEBPVP8 "));

    assert(!imageBytes("<!DOCTYPE html><html>not an image</html>"));
    assert(!imageBytes("#!/bin/sh\nrm -rf /\n"));
    assert(!imageBytes("RIFF\x01\x02\x03\x04WAVEfmt "));
    assert(!imageBytes("GIF"));
    assert(!imageBytes(""));
}

} // namespace

int main() {
    only_https_is_allowed();
    a_whitespace_or_control_character_is_refused();
    an_absurdly_long_address_is_refused();
    a_refused_address_never_reaches_the_network();
    the_cap_abandons_rather_than_truncates();
    a_single_chunk_larger_than_the_cap_is_refused();
    the_cap_arithmetic_does_not_wrap();
    a_zero_cap_fetches_nothing();
    only_real_image_bytes_are_accepted();
    std::printf("image_fetch: all tests passed\n");
    return 0;
}
