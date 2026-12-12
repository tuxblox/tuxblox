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

#pragma once
#include <cstddef>
#include <string>

namespace tuxblox {

constexpr std::size_t kImageByteCap = 4u * 1024u * 1024u;

bool imageUrlAllowed(const std::string& url);

bool appendCapped(std::string& into, const char* data, std::size_t size, std::size_t cap);

bool imageBytes(const std::string& body);

std::string fetchImage(const std::string& url, std::size_t cap = kImageByteCap);

} // namespace tuxblox
