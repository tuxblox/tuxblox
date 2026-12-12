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
#include <string>
#include <vector>

namespace tuxblox {

enum class BlockKind { Paragraph, Heading, ListItem, Code, Quote, Rule, Table };

struct Span {
    std::string text;
    bool strong = false;
    bool em = false;
    bool code = false;
    std::string href;
    std::string imageSrc;
};

struct Block {
    BlockKind kind = BlockKind::Paragraph;
    int level = 0;
    int indent = 0;
    bool ordered = false;
    std::vector<Span> spans;
    std::vector<std::vector<std::vector<Span>>> rows;
    std::vector<int> align;
};

std::vector<Block> parseMarkdown(const std::string& text);

} // namespace tuxblox
