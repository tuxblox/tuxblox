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

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>

using namespace tuxblox;

namespace {

bool hasSpan(const std::vector<Span> &spans, bool (*match)(const Span &)) {
    return std::any_of(spans.begin(), spans.end(), [&](const Span &x) { return match(x); });
}

void headings_take_their_level() {
    assert(parseMarkdown("# One\n").at(0).level == 1);
    assert(parseMarkdown("# One\n").at(0).kind == BlockKind::Heading);
    assert(parseMarkdown("### Three\n").at(0).level == 3);
    assert(parseMarkdown("####### Seven\n").at(0).kind == BlockKind::Paragraph);
    assert(parseMarkdown("#notaheading\n").at(0).kind == BlockKind::Paragraph);
    assert(parseMarkdown("# One\n").at(0).spans.at(0).text == "One");
}

void a_bullet_list_keeps_its_items_and_nesting() {
    const auto b = parseMarkdown("- One\n- Two\n  - Nested\n");
    assert(b.size() == 3 && b[0].kind == BlockKind::ListItem);
    assert(b[2].indent == 1 && !b[2].ordered);
    assert(b[0].indent == 0);
    assert(b[2].spans.at(0).text == "Nested");
}

void an_ordered_list_is_marked_ordered() {
    const auto b = parseMarkdown("1. One\n2. Two\n");
    assert(b.at(0).ordered && b.at(0).kind == BlockKind::ListItem);
    assert(b.size() == 2 && b.at(1).ordered);
}

void the_push_symbols_are_bullets_too() {
    for (const char *src : {"+ a\n", "* a\n", "- a\n"})
        assert(parseMarkdown(src).at(0).kind == BlockKind::ListItem);
}

void a_lone_asterisk_rule_is_not_a_list() {
    assert(parseMarkdown("***\n").at(0).kind == BlockKind::Rule);
    assert(parseMarkdown("___\n").at(0).kind == BlockKind::Rule);
}

void inline_emphasis_strong_and_code_are_spans() {
    const auto b = parseMarkdown("a *b* **c** `d`\n");
    const auto &s = b.at(0).spans;
    assert(hasSpan(s, [](const Span &x) { return x.em && x.text == "b"; }));
    assert(hasSpan(s, [](const Span &x) { return x.strong && x.text == "c"; }));
    assert(hasSpan(s, [](const Span &x) { return x.code && x.text == "d"; }));
    assert(hasSpan(s, [](const Span &x) { return x.strong && !x.em; }));
}

void underscores_emphasise_too() {
    const auto blocks = parseMarkdown("_a_ __b__\n");
    const auto &s = blocks.at(0).spans;
    assert(hasSpan(s, [](const Span &x) { return x.em && x.text == "a"; }));
    assert(hasSpan(s, [](const Span &x) { return x.strong && x.text == "b"; }));
}

void code_wins_over_the_markup_inside_it() {
    const auto blocks = parseMarkdown("`a *b* c`\n");
    const auto &s = blocks.at(0).spans;
    assert(s.size() == 1 && s.at(0).code && s.at(0).text == "a *b* c");
}

void a_link_carries_its_target() {
    const auto blocks = parseMarkdown("see [docs](https://tuxblox.net/docs)\n");
    const auto &s = blocks.at(0).spans;
    assert(hasSpan(s, [](const Span &x) {
        return x.href == "https://tuxblox.net/docs" && x.text == "docs";
    }));
}

void an_image_carries_its_source_and_its_alt_text() {
    const auto blocks = parseMarkdown("![a diagram](https://tuxblox.net/a.png)\n");
    const auto &s = blocks.at(0).spans;
    const auto it = std::find_if(s.begin(), s.end(),
                                 [](const Span &x) { return !x.imageSrc.empty(); });
    assert(it != s.end() && it->imageSrc == "https://tuxblox.net/a.png" &&
           it->text == "a diagram");
}

void an_image_is_not_confused_with_a_link() {
    const auto blocks = parseMarkdown("[a link](https://tuxblox.net)\n");
    const auto &s = blocks.at(0).spans;
    assert(std::none_of(s.begin(), s.end(),
                        [](const Span &x) { return !x.imageSrc.empty(); }));
}

void a_fenced_block_keeps_its_text_verbatim() {
    const auto b = parseMarkdown("```\n# not a heading\n- not a list\n```\n");
    assert(b.size() == 1 && b.at(0).kind == BlockKind::Code);
    assert(b.at(0).spans.at(0).text.find("# not a heading") != std::string::npos);
    assert(b.at(0).spans.at(0).text.find("- not a list") != std::string::npos);
    assert(b.at(0).spans.at(0).text.find("```") == std::string::npos);
}

void a_fence_keeps_its_language_without_printing_it() {
    const auto b = parseMarkdown("```bash\nmake\n```\n");
    assert(b.size() == 1 && b.at(0).kind == BlockKind::Code);
    assert(b.at(0).spans.at(0).text == "make");
}

void an_unterminated_fence_does_not_swallow_everything_silently() {
    const auto b = parseMarkdown("```\nstill code\n");
    assert(b.size() == 1 && b.at(0).kind == BlockKind::Code);
    assert(b.at(0).spans.at(0).text == "still code");
}

void a_table_keeps_its_cells_and_alignment() {
    const auto b = parseMarkdown("| a | b |\n| :-- | --: |\n| 1 | 2 |\n");
    assert(b.at(0).kind == BlockKind::Table);
    assert(b.at(0).rows.size() == 2 && b.at(0).rows.at(1).size() == 2);
    assert(b.at(0).align.at(1) == 1);
    assert(b.at(0).align.at(0) == 0);
    assert(b.at(0).rows.at(0).at(0).at(0).text == "a");
    assert(b.at(0).rows.at(1).at(1).at(0).text == "2");
}

void a_centred_column_is_marked_centred() {
    const auto b = parseMarkdown("| a |\n| :-: |\n| 1 |\n");
    assert(b.at(0).align.at(0) == 2);
}

void a_table_cell_keeps_its_inline_markup() {
    const auto b = parseMarkdown("| a |\n| -- |\n| `x` |\n");
    assert(b.at(0).rows.at(1).at(0).at(0).code);
}

void a_pipe_row_with_no_divider_is_not_a_table() {
    const auto b = parseMarkdown("| a | b |\n");
    assert(b.at(0).kind == BlockKind::Paragraph);
}

void a_quote_and_a_rule_are_their_own_blocks() {
    assert(parseMarkdown("> quoted\n").at(0).kind == BlockKind::Quote);
    assert(parseMarkdown("---\n").at(0).kind == BlockKind::Rule);
    assert(parseMarkdown("> quoted\n").at(0).spans.at(0).text == "quoted");
}

void consecutive_quote_lines_are_one_block() {
    const auto b = parseMarkdown("> one\n> two\n");
    assert(b.size() == 1 && b.at(0).kind == BlockKind::Quote);
}

void a_single_newline_joins_a_paragraph_and_a_blank_line_splits_it() {
    assert(parseMarkdown("one\ntwo\n").size() == 1);
    assert(parseMarkdown("one\n\ntwo\n").size() == 2);
}

void two_trailing_spaces_are_a_hard_break() {
    const auto blocks = parseMarkdown("one  \ntwo\n");
    const auto &s = blocks.at(0).spans;
    assert(hasSpan(s, [](const Span &x) { return x.text == "\n"; }));
}

void unterminated_markup_renders_as_text_rather_than_vanishing() {
    for (const char *src : {"**bold\n", "[link](\n", "`code\n", "| a |\n"})
        assert(!parseMarkdown(src).empty());
    assert(parseMarkdown("**bold\n").at(0).spans.at(0).text.find("**bold") != std::string::npos);
    assert(parseMarkdown("`code\n").at(0).spans.at(0).text.find("`code") != std::string::npos);
}

void an_empty_or_binary_file_does_not_crash() {
    assert(parseMarkdown("").empty());
    assert(parseMarkdown(std::string("\x00\x01\xff", 3)).size() <= 1);
    assert(parseMarkdown("\n\n\n").empty());
}

void carriage_returns_do_not_reach_the_text() {
    const auto b = parseMarkdown("# One\r\n\r\ntwo\r\n");
    assert(b.at(0).spans.at(0).text == "One");
    assert(b.at(1).spans.at(0).text == "two");
}

} // namespace

int main() {
    headings_take_their_level();
    a_bullet_list_keeps_its_items_and_nesting();
    an_ordered_list_is_marked_ordered();
    the_push_symbols_are_bullets_too();
    a_lone_asterisk_rule_is_not_a_list();
    inline_emphasis_strong_and_code_are_spans();
    underscores_emphasise_too();
    code_wins_over_the_markup_inside_it();
    a_link_carries_its_target();
    an_image_carries_its_source_and_its_alt_text();
    an_image_is_not_confused_with_a_link();
    a_fenced_block_keeps_its_text_verbatim();
    a_fence_keeps_its_language_without_printing_it();
    an_unterminated_fence_does_not_swallow_everything_silently();
    a_table_keeps_its_cells_and_alignment();
    a_centred_column_is_marked_centred();
    a_table_cell_keeps_its_inline_markup();
    a_pipe_row_with_no_divider_is_not_a_table();
    a_quote_and_a_rule_are_their_own_blocks();
    consecutive_quote_lines_are_one_block();
    a_single_newline_joins_a_paragraph_and_a_blank_line_splits_it();
    two_trailing_spaces_are_a_hard_break();
    unterminated_markup_renders_as_text_rather_than_vanishing();
    an_empty_or_binary_file_does_not_crash();
    carriage_returns_do_not_reach_the_text();
    std::printf("markdown: all tests passed\n");
    return 0;
}
