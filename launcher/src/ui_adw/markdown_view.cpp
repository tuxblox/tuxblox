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

#include "markdown_view.h"

#include "image_fetch.h"
#include "open_url.h"
#include "widgets.h"

#include <algorithm>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace tuxblox::ui {

namespace {

std::string escaped(const std::string &text) {
    char *pEscaped = g_markup_escape_text(text.c_str(), -1);
    std::string out = pEscaped != nullptr ? pEscaped : "";
    g_free(pEscaped);
    return out;
}

const char *headingClass(int level) {
    if (level <= 1) return "tbx-md-h1";
    if (level == 2) return "tbx-md-h2";
    return "tbx-md-h3";
}

GtkWidget *markupLabel(const std::string &markup, const char *pStyleClass) {
    GtkWidget *pLabel = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(pLabel), markup.c_str());
    gtk_label_set_wrap(GTK_LABEL(pLabel), TRUE);
    gtk_label_set_xalign(GTK_LABEL(pLabel), 0.0f);
    gtk_label_set_selectable(GTK_LABEL(pLabel), TRUE);
    gtk_widget_add_css_class(pLabel, pStyleClass);
    return pLabel;
}

struct PendingImage {
    GtkWidget *pPicture = nullptr;
    GtkWidget *pAlt = nullptr;
    std::string bytes;
};

gboolean applyImage(gpointer data) {
    auto *pPending = static_cast<PendingImage *>(data);
    if (pPending->bytes.empty() || !GTK_IS_WIDGET(pPending->pPicture)) {
        delete pPending;
        return G_SOURCE_REMOVE;
    }

    GBytes *pBytes = g_bytes_new(pPending->bytes.data(), pPending->bytes.size());
    GdkTexture *pTexture = gdk_texture_new_from_bytes(pBytes, nullptr);
    g_bytes_unref(pBytes);

    if (pTexture != nullptr) {
        gtk_picture_set_paintable(GTK_PICTURE(pPending->pPicture), GDK_PAINTABLE(pTexture));
        g_object_unref(pTexture);
        gtk_widget_set_visible(pPending->pPicture, TRUE);
        if (GTK_IS_WIDGET(pPending->pAlt)) gtk_widget_set_visible(pPending->pAlt, FALSE);
    }
    delete pPending;
    return G_SOURCE_REMOVE;
}

void fetchImageAsync(const std::string &url, GtkWidget *pPicture, GtkWidget *pAlt) {
    if (!imageUrlAllowed(url)) return;
    std::thread([url, pPicture, pAlt] {
        auto *pPending = new PendingImage{pPicture, pAlt, fetchImage(url)};
        g_idle_add(applyImage, pPending);
    }).detach();
}

GtkWidget *imageBlock(const Span &span) {
    GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *pAlt = tbxLabel(span.text.empty() ? "image" : span.text, "tbx-md-image-alt");
    gtk_widget_set_halign(pAlt, GTK_ALIGN_START);

    GtkWidget *pPicture = gtk_picture_new();
    gtk_picture_set_can_shrink(GTK_PICTURE(pPicture), TRUE);
    gtk_picture_set_content_fit(GTK_PICTURE(pPicture), GTK_CONTENT_FIT_SCALE_DOWN);
    gtk_widget_set_halign(pPicture, GTK_ALIGN_START);
    gtk_widget_set_visible(pPicture, FALSE);

    gtk_box_append(GTK_BOX(pBox), pPicture);
    gtk_box_append(GTK_BOX(pBox), pAlt);
    fetchImageAsync(span.imageSrc, pPicture, pAlt);
    return pBox;
}

void onLinkActivated(GtkLabel *, const char *pUri, gpointer) {
    if (pUri != nullptr && std::string(pUri).rfind("https://", 0) == 0) openUrl(pUri);
}

GtkWidget *textBlock(const Block &block, const char *pStyleClass) {
    GtkWidget *pLabel = markupLabel(spansToMarkup(block.spans), pStyleClass);
    g_signal_connect(pLabel, "activate-link", G_CALLBACK(onLinkActivated), nullptr);
    return pLabel;
}

GtkWidget *listRow(const Block &block) {
    GtkWidget *pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(pRow, 4 + block.indent * 16);

    GtkWidget *pMarker = tbxLabel(block.ordered ? "1." : "\xE2\x80\xA2", "tbx-md-marker");
    gtk_widget_set_valign(pMarker, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(pRow), pMarker);

    GtkWidget *pText = textBlock(block, "tbx-md-body");
    gtk_widget_set_hexpand(pText, TRUE);
    gtk_box_append(GTK_BOX(pRow), pText);
    return pRow;
}

GtkWidget *headingRow(const Block &block) {
    GtkWidget *pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    const char *pDot = headingDotClass(block.spans.empty() ? "" : block.spans.front().text);
    if (pDot != nullptr) {
        GtkWidget *pMark = tbxDot(8, pDot);
        gtk_widget_set_valign(pMark, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(pRow), pMark);
    }
    gtk_box_append(GTK_BOX(pRow), textBlock(block, headingClass(block.level)));
    gtk_widget_set_margin_top(pRow, block.level <= 1 ? 8 : 6);
    return pRow;
}

GtkWidget *tableGrid(const Block &block) {
    GtkWidget *pGrid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(pGrid), 16);
    gtk_grid_set_row_spacing(GTK_GRID(pGrid), 6);

    for (size_t row = 0; row < block.rows.size(); ++row) {
        for (size_t column = 0; column < block.rows[row].size(); ++column) {
            const bool header = row == 0;
            GtkWidget *pCell = markupLabel(spansToMarkup(block.rows[row][column]),
                                           header ? "tbx-md-table-head" : "tbx-md-table-cell");
            const int align = column < block.align.size() ? block.align[column] : 0;
            gtk_label_set_xalign(GTK_LABEL(pCell), align == 1 ? 1.0f : align == 2 ? 0.5f : 0.0f);
            gtk_widget_set_hexpand(pCell, TRUE);
            gtk_grid_attach(GTK_GRID(pGrid), pCell, static_cast<int>(column),
                            static_cast<int>(row), 1, 1);
        }
    }
    return pGrid;
}

} // namespace

std::string spansToMarkup(const std::vector<Span> &spans) {
    std::string markup;
    for (const Span &span : spans) {
        if (!span.imageSrc.empty()) {
            markup += escaped(span.text);
            continue;
        }
        if (span.code) {
            markup += "<tt>" + escaped(span.text) + "</tt>";
            continue;
        }
        std::string piece = escaped(span.text);
        if (span.strong) piece = "<b>" + piece + "</b>";
        if (span.em) piece = "<i>" + piece + "</i>";
        if (!span.href.empty() && span.href.rfind("https://", 0) == 0) {
            piece = "<a href=\"" + escaped(span.href) + "\">" + piece + "</a>";
        }
        markup += piece;
    }
    return markup;
}

const char *headingDotClass(const std::string &text) {
    std::string lowered;
    for (const char c : text) lowered += static_cast<char>(g_ascii_tolower(c));
    if (lowered.find("added") != std::string::npos) return "tbx-dot-green";
    if (lowered.find("changed") != std::string::npos) return "tbx-dot-blue";
    if (lowered.find("fixed") != std::string::npos) return "tbx-dot-amber";
    if (lowered.find("removed") != std::string::npos) return "tbx-dot-red";
    return nullptr;
}

GtkWidget *markdownView(const std::vector<Block> &blocks) {
    GtkWidget *pColumn = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);

    for (const Block &block : blocks) {
        switch (block.kind) {
            case BlockKind::Heading:
                gtk_box_append(GTK_BOX(pColumn), headingRow(block));
                break;
            case BlockKind::ListItem:
                gtk_box_append(GTK_BOX(pColumn), listRow(block));
                break;
            case BlockKind::Code:
                gtk_box_append(GTK_BOX(pColumn), textBlock(block, "tbx-md-code"));
                break;
            case BlockKind::Quote: {
                GtkWidget *pQuote = textBlock(block, "tbx-md-body");
                GtkWidget *pFrame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
                gtk_widget_add_css_class(pFrame, "tbx-md-quote");
                gtk_box_append(GTK_BOX(pFrame), pQuote);
                gtk_box_append(GTK_BOX(pColumn), pFrame);
                break;
            }
            case BlockKind::Rule:
                gtk_box_append(GTK_BOX(pColumn), tbxRowSeparator());
                break;
            case BlockKind::Table:
                gtk_box_append(GTK_BOX(pColumn), tableGrid(block));
                break;
            case BlockKind::Paragraph:
                for (const Span &span : block.spans) {
                    if (span.imageSrc.empty()) continue;
                    gtk_box_append(GTK_BOX(pColumn), imageBlock(span));
                }
                gtk_box_append(GTK_BOX(pColumn), textBlock(block, "tbx-md-body"));
                break;
        }
    }
    return pColumn;
}

} // namespace tuxblox::ui
