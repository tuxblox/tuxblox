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

#include "markdown.h"

#include <string>
#include <vector>

namespace tuxblox {

namespace {

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::string line;
    for (const char c : text) {
        if (c == '\n') {
            lines.push_back(line);
            line.clear();
            continue;
        }
        if (c != '\r') line += c;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

bool blank(const std::string& line) {
    return line.find_first_not_of(" \t") == std::string::npos;
}

std::string trimmed(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t");
    if (first == std::string::npos) return std::string();
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

size_t leadingSpaces(const std::string& line) {
    size_t spaces = 0;
    for (const char c : line) {
        if (c == ' ') ++spaces;
        else if (c == '\t') spaces += 4;
        else break;
    }
    return spaces;
}

void push(std::vector<Span>& spans, Span span) {
    if (span.text.empty() && span.imageSrc.empty()) return;
    spans.push_back(std::move(span));
}

size_t runLength(const std::string& text, size_t at, char marker) {
    size_t length = 0;
    while (at + length < text.size() && text[at + length] == marker) ++length;
    return length;
}

bool parseTarget(const std::string& text, size_t open, std::string& label, std::string& target,
                 size_t& end) {
    const size_t close = text.find(']', open);
    if (close == std::string::npos || close + 1 >= text.size() || text[close + 1] != '(')
        return false;
    const size_t targetEnd = text.find(')', close + 2);
    if (targetEnd == std::string::npos) return false;
    label = text.substr(open + 1, close - open - 1);
    target = trimmed(text.substr(close + 2, targetEnd - close - 2));
    end = targetEnd + 1;
    return true;
}

std::vector<Span> parseInline(const std::string& text);

bool parseEmphasis(const std::string& text, size_t at, char marker, std::vector<Span>& out,
                   std::string& plain, size_t& end) {
    const size_t opening = runLength(text, at, marker);
    const size_t width = opening >= 2 ? 2 : 1;
    const std::string fence(width, marker);
    const size_t from = at + width;
    if (from >= text.size()) return false;

    size_t close = text.find(fence, from);
    while (close != std::string::npos && close == from) {
        close = text.find(fence, close + width);
    }
    if (close == std::string::npos) return false;

    const std::string inner = text.substr(from, close - from);
    if (trimmed(inner).empty()) return false;

    push(out, {plain, false, false, false, "", ""});
    plain.clear();
    for (Span span : parseInline(inner)) {
        if (width == 2) span.strong = true;
        else span.em = true;
        push(out, std::move(span));
    }
    end = close + width;
    return true;
}

std::vector<Span> parseInline(const std::string& text) {
    std::vector<Span> out;
    std::string plain;

    for (size_t i = 0; i < text.size();) {
        const char c = text[i];

        if (c == '\\' && i + 1 < text.size()) {
            plain += text[i + 1];
            i += 2;
            continue;
        }

        if (c == '`') {
            const size_t close = text.find('`', i + 1);
            if (close != std::string::npos) {
                push(out, {plain, false, false, false, "", ""});
                plain.clear();
                push(out, {text.substr(i + 1, close - i - 1), false, false, true, "", ""});
                i = close + 1;
                continue;
            }
        }

        if (c == '!' && i + 1 < text.size() && text[i + 1] == '[') {
            std::string alt, src;
            size_t end = 0;
            if (parseTarget(text, i + 1, alt, src, end)) {
                push(out, {plain, false, false, false, "", ""});
                plain.clear();
                out.push_back({alt, false, false, false, "", src});
                i = end;
                continue;
            }
        }

        if (c == '[') {
            std::string label, href;
            size_t end = 0;
            if (parseTarget(text, i, label, href, end)) {
                push(out, {plain, false, false, false, "", ""});
                plain.clear();
                for (Span span : parseInline(label)) {
                    if (span.href.empty()) span.href = href;
                    push(out, std::move(span));
                }
                i = end;
                continue;
            }
        }

        if (c == '*' || c == '_') {
            size_t end = 0;
            if (parseEmphasis(text, i, c, out, plain, end)) {
                i = end;
                continue;
            }
        }

        plain += c;
        ++i;
    }

    push(out, {plain, false, false, false, "", ""});
    return out;
}

int headingLevel(const std::string& line) {
    const size_t hashes = runLength(line, 0, '#');
    if (hashes == 0 || hashes > 6) return 0;
    if (hashes >= line.size() || line[hashes] != ' ') return 0;
    return static_cast<int>(hashes);
}

bool isRule(const std::string& line) {
    const std::string text = trimmed(line);
    if (text.size() < 3) return false;
    const char marker = text[0];
    if (marker != '-' && marker != '*' && marker != '_') return false;
    return text.find_first_not_of(marker) == std::string::npos;
}

bool listMarker(const std::string& line, bool& ordered, std::string& rest) {
    const std::string text = trimmed(line);
    if (text.size() >= 2 && (text[0] == '-' || text[0] == '*' || text[0] == '+') &&
        text[1] == ' ') {
        ordered = false;
        rest = trimmed(text.substr(2));
        return true;
    }
    size_t digits = 0;
    while (digits < text.size() && text[digits] >= '0' && text[digits] <= '9') ++digits;
    if (digits > 0 && digits + 1 < text.size() && (text[digits] == '.' || text[digits] == ')') &&
        text[digits + 1] == ' ') {
        ordered = true;
        rest = trimmed(text.substr(digits + 2));
        return true;
    }
    return false;
}

bool isTableDivider(const std::string& line) {
    const std::string text = trimmed(line);
    if (text.find('|') == std::string::npos) return false;
    if (text.find_first_not_of("|:- \t") != std::string::npos) return false;
    return text.find('-') != std::string::npos;
}

std::vector<std::string> tableCells(const std::string& line) {
    std::string text = trimmed(line);
    if (!text.empty() && text.front() == '|') text.erase(0, 1);
    if (!text.empty() && text.back() == '|') text.pop_back();

    std::vector<std::string> cells;
    std::string cell;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == '|') {
            cell += '|';
            ++i;
            continue;
        }
        if (text[i] == '|') {
            cells.push_back(trimmed(cell));
            cell.clear();
            continue;
        }
        cell += text[i];
    }
    cells.push_back(trimmed(cell));
    return cells;
}

int alignmentOf(const std::string& spec) {
    const std::string text = trimmed(spec);
    const bool left = !text.empty() && text.front() == ':';
    const bool right = !text.empty() && text.back() == ':';
    if (left && right) return 2;
    if (right) return 1;
    return 0;
}

bool hardBreak(const std::string& line) {
    return line.size() >= 2 && line[line.size() - 1] == ' ' && line[line.size() - 2] == ' ' &&
           !blank(line);
}

void flushParagraph(std::vector<Block>& blocks, std::vector<Span>& spans) {
    if (spans.empty()) return;
    Block block;
    block.kind = BlockKind::Paragraph;
    block.spans = std::move(spans);
    spans.clear();
    blocks.push_back(std::move(block));
}

} // namespace

std::vector<Block> parseMarkdown(const std::string& text) {
    const std::vector<std::string> lines = splitLines(text);
    std::vector<Block> blocks;
    std::vector<Span> paragraph;

    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];

        if (blank(line)) {
            flushParagraph(blocks, paragraph);
            continue;
        }

        if (trimmed(line).rfind("```", 0) == 0) {
            flushParagraph(blocks, paragraph);
            std::string body;
            size_t j = i + 1;
            for (; j < lines.size() && trimmed(lines[j]).rfind("```", 0) != 0; ++j) {
                if (!body.empty()) body += "\n";
                body += lines[j];
            }
            Block block;
            block.kind = BlockKind::Code;
            block.spans.push_back({body, false, false, true, "", ""});
            blocks.push_back(std::move(block));
            i = j;
            continue;
        }

        if (isRule(line)) {
            flushParagraph(blocks, paragraph);
            Block block;
            block.kind = BlockKind::Rule;
            blocks.push_back(std::move(block));
            continue;
        }

        if (const int level = headingLevel(trimmed(line))) {
            flushParagraph(blocks, paragraph);
            Block block;
            block.kind = BlockKind::Heading;
            block.level = level;
            block.spans = parseInline(trimmed(trimmed(line).substr(level + 1)));
            blocks.push_back(std::move(block));
            continue;
        }

        if (trimmed(line).rfind(">", 0) == 0) {
            flushParagraph(blocks, paragraph);
            std::string body;
            size_t j = i;
            for (; j < lines.size() && trimmed(lines[j]).rfind(">", 0) == 0; ++j) {
                const std::string quoted = trimmed(trimmed(lines[j]).substr(1));
                if (!body.empty()) body += " ";
                body += quoted;
            }
            Block block;
            block.kind = BlockKind::Quote;
            block.spans = parseInline(body);
            blocks.push_back(std::move(block));
            i = j - 1;
            continue;
        }

        if (line.find('|') != std::string::npos && i + 1 < lines.size() &&
            isTableDivider(lines[i + 1])) {
            flushParagraph(blocks, paragraph);
            Block block;
            block.kind = BlockKind::Table;
            for (const std::string& spec : tableCells(lines[i + 1]))
                block.align.push_back(alignmentOf(spec));

            auto addRow = [&block](const std::string& source) {
                std::vector<std::vector<Span>> row;
                for (const std::string& cell : tableCells(source))
                    row.push_back(parseInline(cell));
                block.rows.push_back(std::move(row));
            };
            addRow(line);
            size_t j = i + 2;
            for (; j < lines.size() && !blank(lines[j]) &&
                   lines[j].find('|') != std::string::npos;
                 ++j) {
                addRow(lines[j]);
            }
            blocks.push_back(std::move(block));
            i = j - 1;
            continue;
        }

        bool ordered = false;
        std::string rest;
        if (listMarker(line, ordered, rest)) {
            flushParagraph(blocks, paragraph);
            Block block;
            block.kind = BlockKind::ListItem;
            block.ordered = ordered;
            block.indent = static_cast<int>(leadingSpaces(line) / 2);
            block.spans = parseInline(rest);
            blocks.push_back(std::move(block));
            continue;
        }

        if (!paragraph.empty()) push(paragraph, {" ", false, false, false, "", ""});
        for (Span span : parseInline(trimmed(line))) push(paragraph, std::move(span));
        if (hardBreak(line)) push(paragraph, {"\n", false, false, false, "", ""});
    }

    flushParagraph(blocks, paragraph);
    return blocks;
}

} // namespace tuxblox
