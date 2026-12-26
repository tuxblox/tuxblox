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

#include "page_sessions.h"
#include "i18n.h"

#include "asset_chevron_down.h"
#include "asset_chevron_up.h"
#include "asset_close.h"
#include "asset_copy.h"
#include "asset_filter.h"
#include "asset_folder.h"
#include "asset_info.h"
#include "asset_roblox_player.h"
#include "asset_roblox_studio.h"
#include "asset_popout.h"
#include "asset_save.h"
#include "asset_search.h"
#include "asset_stop.h"
#include "crash_report.h"
#include "dialog.h"
#include "install_paths.h"
#include "message_box.h"
#include "open_url.h"
#include "release_stamp.h"
#include "session_facts.h"
#include "system_info.h"
#include "widgets.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace tuxblox {

namespace {

void installPageStyles() {
    static bool done = false;
    if (done) return;
    done = true;
    GtkCssProvider *pProvider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(pProvider,
        "textview.tbx-log-view, textview.tbx-log-view text {"
        " font-family: \"JetBrains Mono\", monospace; font-size: 12.5px;"
        " background: none; background-color: transparent; color: @tbx_text; }\n"
        ".tbx-log-view text selection { background-color: @tbx_green_solid; color: #ffffff; }\n");
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(pProvider),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(pProvider);
}

GtkWidget *iconButton(const unsigned char *pIcon, size_t length, const char *pTooltip) {
    GtkWidget *pButton = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(pButton), iconImage(pIcon, length, 16));
    gtk_widget_add_css_class(pButton, "flat");
    gtk_widget_set_tooltip_text(pButton, pTooltip);
    return pButton;
}

bool carriesUrl(const std::string &line) {
    return line.find("http://") != std::string::npos || line.find("https://") != std::string::npos;
}

void addLogTags(GtkTextBuffer *pBuffer) {
    gtk_text_buffer_create_tag(pBuffer, "time", "foreground", "#6b7687", nullptr);
    gtk_text_buffer_create_tag(pBuffer, "warning", "foreground", "#e5c07b", nullptr);
    gtk_text_buffer_create_tag(pBuffer, "error", "foreground", "#ff9b8f", nullptr);
    gtk_text_buffer_create_tag(pBuffer, "ours", "foreground", "#9aa0aa", nullptr);
    gtk_text_buffer_create_tag(pBuffer, "url", "foreground", "#e5c07b", nullptr);
    gtk_text_buffer_create_tag(pBuffer, "match", "background", "#e5c07b", "foreground", "#0e0f12", nullptr);
}

void writeEntry(GtkTextBuffer *pBuffer, const LogEntry &entry, bool tidy) {
    const std::string shown = displayedEntryText(entry, tidy);
    const size_t stamp = displayedTimeWidth(entry, tidy);

    GtkTextIter end;
    gtk_text_buffer_get_end_iter(pBuffer, &end);
    if (stamp != 0) {
        gtk_text_buffer_insert_with_tags_by_name(pBuffer, &end, shown.substr(0, stamp).c_str(),
                                                 static_cast<int>(stamp), "time", nullptr);
        gtk_text_buffer_get_end_iter(pBuffer, &end);
    }

    const char *pTag = nullptr;
    if (entry.level == LogLevel::Error) {
        pTag = "error";
    } else if (entry.level == LogLevel::Warning) {
        pTag = "warning";
    } else if (carriesUrl(entry.raw)) {
        pTag = "url";
    } else if (entry.source == LogSource::TuxBlox) {
        pTag = "ours";
    }

    std::string body = shown.substr(stamp) + "\n";

    if (pTag != nullptr) {
        gtk_text_buffer_insert_with_tags_by_name(pBuffer, &end, body.c_str(), -1, pTag, nullptr);
    } else {
        gtk_text_buffer_insert(pBuffer, &end, body.c_str(), -1);
    }
}

std::string sessionVersionString(const AppSnapshot &snap, const Session &session) {
    const AppVersions &versions =
        session.target == LaunchTarget::Player ? snap.versions.player : snap.versions.studio;
    for (const InstalledVersion &installed : versions.installed) {
        if (installed.hash == versions.activeHash && !installed.versionString.empty()) {
            return installed.versionString;
        }
    }
    return std::string();
}

GtkAdjustment *verticalPosition(GtkWidget *pScroll) {
    return gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(pScroll));
}

LogScrollState scrollStateOf(GtkAdjustment *pPosition) {
    return LogScrollState{gtk_adjustment_get_upper(pPosition), gtk_adjustment_get_page_size(pPosition),
                          gtk_adjustment_get_value(pPosition)};
}

const GtkTextSearchFlags kFindFlags =
    static_cast<GtkTextSearchFlags>(GTK_TEXT_SEARCH_CASE_INSENSITIVE | GTK_TEXT_SEARCH_VISIBLE_ONLY);

// tagging every match costs seconds on a large log
void tagVisibleMatches(GtkTextView *pView, GtkTextBuffer *pBuffer, const std::string &query) {
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(pBuffer, &start, &end);
    gtk_text_buffer_remove_tag_by_name(pBuffer, "match", &start, &end);
    if (query.empty()) return;

    GdkRectangle seen;
    gtk_text_view_get_visible_rect(pView, &seen);
    GtkTextIter from;
    GtkTextIter limit;
    gtk_text_view_get_iter_at_location(pView, &from, seen.x, seen.y);
    gtk_text_view_get_iter_at_location(pView, &limit, seen.x, seen.y + seen.height);
    for (;;) {
        GtkTextIter hitStart;
        GtkTextIter hitEnd;
        if (!gtk_text_iter_forward_search(&from, query.c_str(), kFindFlags, &hitStart, &hitEnd, &limit)) return;
        gtk_text_buffer_apply_tag_by_name(pBuffer, "match", &hitStart, &hitEnd);
        from = hitEnd;
    }
}

void scrollToHit(GtkTextView *pView, GtkTextBuffer *pBuffer, const GtkTextIter &at) {
    GtkTextMark *pMark = gtk_text_buffer_get_mark(pBuffer, "find");
    if (pMark == nullptr) {
        gtk_text_buffer_create_mark(pBuffer, "find", &at, TRUE);
        pMark = gtk_text_buffer_get_mark(pBuffer, "find");
    } else {
        gtk_text_buffer_move_mark(pBuffer, pMark, &at);
    }
    gtk_text_view_scroll_to_mark(pView, pMark, 0.1, TRUE, 0.0, 0.5);
}

GtkWidget *labelledIconButton(const unsigned char *pIcon, size_t length, const std::string &label) {
    GtkWidget *pContent = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    gtk_box_append(GTK_BOX(pContent), iconImage(pIcon, length, 15));
    gtk_box_append(GTK_BOX(pContent), gtk_label_new(label.c_str()));
    GtkWidget *pButton = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(pButton), pContent);
    gtk_widget_add_css_class(pButton, "tbx-btn-outline");
    gtk_widget_add_css_class(pButton, "tbx-btn-sm");
    return pButton;
}

} // namespace

SessionsPage::SessionsPage(App &app) : app_(app) {
    installPageStyles();

    GtkWidget *pColumns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_vexpand(pColumns, TRUE);
    gtk_box_append(GTK_BOX(pColumns), buildList());
    gtk_box_append(GTK_BOX(pColumns), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(pColumns), buildLogPane());

    pRoot_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(pRoot_), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    gtk_box_append(GTK_BOX(pRoot_), pColumns);
}

GtkWidget *SessionsPage::widget() const {
    return pRoot_;
}

GtkWidget *SessionsPage::buildList() {
    GtkWidget *pColumn = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_size_request(pColumn, 292, -1);

    pListBox_ = gtk_list_box_new();
    gtk_widget_add_css_class(pListBox_, "tbx-session-list");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(pListBox_), GTK_SELECTION_SINGLE);
    g_signal_connect(pListBox_, "row-activated", G_CALLBACK(onRowActivated), this);

    pEmpty_ = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(pEmpty_), TRUE);
    gtk_label_set_justify(GTK_LABEL(pEmpty_), GTK_JUSTIFY_CENTER);
    gtk_widget_add_css_class(pEmpty_, "dim-label");
    gtk_widget_set_margin_start(pEmpty_, 14);
    gtk_widget_set_margin_end(pEmpty_, 14);
    gtk_widget_set_margin_top(pEmpty_, 24);
    gtk_widget_set_visible(pEmpty_, FALSE);

    GtkWidget *pInner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(pInner), pEmpty_);
    gtk_box_append(GTK_BOX(pInner), pListBox_);

    GtkWidget *pScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pScroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pScroll), pInner);
    gtk_widget_set_vexpand(pScroll, TRUE);
    gtk_widget_set_margin_start(pScroll, 14);
    gtk_widget_set_margin_end(pScroll, 14);
    gtk_widget_set_margin_top(pScroll, 16);
    gtk_box_append(GTK_BOX(pColumn), pScroll);
    return pColumn;
}

GtkWidget *SessionsPage::toggleButton(Toggle &toggle, const char *pLabel, bool on) {
    toggle.pButton = gtk_toggle_button_new_with_label(pLabel);
    toggle.on = on;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle.pButton), on);
    gtk_widget_add_css_class(toggle.pButton, "flat");
    gtk_widget_add_css_class(toggle.pButton, "log-toggle");
    g_object_set_data(G_OBJECT(toggle.pButton), "tuxblox-toggle", &toggle);
    g_signal_connect(toggle.pButton, "clicked", G_CALLBACK(onToggle), this);
    return toggle.pButton;
}

GtkWidget *SessionsPage::filterCheck(const char *pLabel, bool &flag) {
    GtkWidget *pCheck = gtk_check_button_new_with_label(pLabel);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(pCheck), flag);
    g_object_set_data(G_OBJECT(pCheck), "tuxblox-filter", &flag);
    g_signal_connect(pCheck, "toggled", G_CALLBACK(onFilterToggled), this);
    return pCheck;
}

GtkWidget *SessionsPage::buildFilterButton() {
    GtkWidget *pList = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(pList), filterCheck(i18n::tr("Errors"), filter_.errors));
    gtk_box_append(GTK_BOX(pList), filterCheck(i18n::tr("Warnings"), filter_.warnings));
    gtk_box_append(GTK_BOX(pList), filterCheck(i18n::tr("Game output"), filter_.gameOutput));
    gtk_box_append(GTK_BOX(pList), filterCheck(i18n::tr("Info"), filter_.info));
    gtk_box_append(GTK_BOX(pList), filterCheck(i18n::tr("TuxBlox"), filter_.tuxblox));

    GtkWidget *pPopover = gtk_popover_new();
    gtk_popover_set_child(GTK_POPOVER(pPopover), pList);

    GtkWidget *pButton = gtk_menu_button_new();
    gtk_menu_button_set_child(GTK_MENU_BUTTON(pButton), iconImage(kAssetFilter, kAssetFilterLen, 18));
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(pButton), pPopover);
    gtk_widget_add_css_class(pButton, "flat");
    gtk_widget_set_tooltip_text(pButton, i18n::tr("Choose which lines the log shows"));
    return pButton;
}

GtkWidget *SessionsPage::buildFindBar() {
    GtkWidget *pBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_top(pBar, 2);

    follow_.on = true;
    wrap_.on = true;
    tidy_.on = true;
    gtk_box_append(GTK_BOX(pBar), buildFilterButton());

    pFind_ = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(pFind_), i18n::tr("Find in log"));
    gtk_widget_set_size_request(pFind_, 220, -1);
    // search-changed waits for a pause in the typing
    g_signal_connect(pFind_, "search-changed", G_CALLBACK(onFindChanged), this);
    gtk_box_append(GTK_BOX(pBar), pFind_);

    GtkWidget *pCount = gtk_label_new("");
    pFindCount_ = GTK_LABEL(pCount);
    gtk_widget_add_css_class(pCount, "dim-label");
    gtk_widget_add_css_class(pCount, "caption");
    gtk_box_append(GTK_BOX(pBar), pCount);

    GtkWidget *pPrevious = iconButton(kAssetChevronUp, kAssetChevronUpLen, i18n::tr("Previous match"));
    g_object_set_data(G_OBJECT(pPrevious), "tuxblox-step", GINT_TO_POINTER(-1));
    g_signal_connect(pPrevious, "clicked", G_CALLBACK(onFindStep), this);
    gtk_box_append(GTK_BOX(pBar), pPrevious);

    GtkWidget *pNext = iconButton(kAssetChevronDown, kAssetChevronDownLen, i18n::tr("Next match"));
    g_object_set_data(G_OBJECT(pNext), "tuxblox-step", GINT_TO_POINTER(1));
    g_signal_connect(pNext, "clicked", G_CALLBACK(onFindStep), this);
    gtk_box_append(GTK_BOX(pBar), pNext);

    GtkWidget *pSpacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(pSpacer, TRUE);
    gtk_box_append(GTK_BOX(pBar), pSpacer);

    pJumpToEnd_ = gtk_button_new_with_label(i18n::tr("Jump to the end"));
    gtk_widget_add_css_class(pJumpToEnd_, "tbx-btn-outline");
    gtk_widget_add_css_class(pJumpToEnd_, "tbx-btn-sm");
    gtk_widget_set_visible(pJumpToEnd_, FALSE);
    g_signal_connect(pJumpToEnd_, "clicked", G_CALLBACK(onJumpToEnd), this);
    gtk_box_append(GTK_BOX(pBar), pJumpToEnd_);

    GtkWidget *pBarScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pBarScroll), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(pBarScroll), FALSE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pBarScroll), pBar);
    gtk_widget_set_size_request(pBarScroll, 80, -1);
    return pBarScroll;
}

GtkWidget *SessionsPage::buildDetailHeader() {
    GtkWidget *pName = tbxLabel(i18n::tr("No session selected"), "tbx-detail-name");
    pName_ = GTK_LABEL(pName);
    gtk_label_set_ellipsize(GTK_LABEL(pName), PANGO_ELLIPSIZE_END);

    GtkWidget *pMetaInline = tbxLabel("", "tbx-row-subtitle");
    pMeta_ = GTK_LABEL(pMetaInline);
    gtk_label_set_ellipsize(GTK_LABEL(pMetaInline), PANGO_ELLIPSIZE_END);

    GtkWidget *pSources = tbxLabel("", "tbx-row-subtitle");
    pSources_ = GTK_LABEL(pSources);
    gtk_widget_set_visible(pSources, FALSE);
    gtk_label_set_ellipsize(GTK_LABEL(pSources), PANGO_ELLIPSIZE_MIDDLE);

    GtkWidget *pTitleLine = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(pTitleLine), pName);
    gtk_widget_set_valign(pMetaInline, GTK_ALIGN_BASELINE);
    gtk_box_append(GTK_BOX(pTitleLine), pMetaInline);

    GtkWidget *pText = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_set_hexpand(pText, TRUE);
    gtk_box_append(GTK_BOX(pText), pTitleLine);
    gtk_box_append(GTK_BOX(pText), pSources);

    GtkWidget *pState = gtk_label_new("");
    pState_ = GTK_LABEL(pState);
    gtk_widget_add_css_class(pState, "tbx-pill");
    gtk_widget_set_valign(pState, GTK_ALIGN_CENTER);
    gtk_widget_set_visible(pState, FALSE);

    GtkWidget *pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(pRow), pText);
    gtk_box_append(GTK_BOX(pRow), pState);
    return pRow;
}

GtkWidget *SessionsPage::buildStatCards() {
    GtkWidget *pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(pRow), TRUE);
    const char *pCaptions[] = {"Uptime", "Memory", "CPU"};
    GtkLabel **ppTargets[] = {&pStatUptime_, &pStatMemory_, &pStatCpu_};
    for (int i = 0; i < 3; ++i) {
        GtkWidget *pValue = tbxLabel("--", "tbx-stat-value");
        *ppTargets[i] = GTK_LABEL(pValue);
        GtkWidget *pInner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_set_margin_start(pInner, 16);
        gtk_widget_set_margin_end(pInner, 16);
        gtk_widget_set_margin_top(pInner, 13);
        gtk_widget_set_margin_bottom(pInner, 13);
        gtk_box_append(GTK_BOX(pInner), tbxLabel(i18n::tr(pCaptions[i]), "tbx-stat-label"));
        gtk_box_append(GTK_BOX(pInner), pValue);
        GtkWidget *pCard = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_add_css_class(pCard, "tbx-stat");
        gtk_box_append(GTK_BOX(pCard), pInner);
        gtk_box_append(GTK_BOX(pRow), pCard);
    }
    return pRow;
}

void SessionsPage::drawChart(GtkDrawingArea *, cairo_t *pCairo, int width, int height, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    const std::vector<double> &samples = pSelf->chartSamples_;
    if (samples.size() < 2) return;
    double top = samples.front();
    double floorValue = samples.front();
    for (double value : samples) {
        top = std::max(top, value);
        floorValue = std::min(floorValue, value);
    }
    const double span = top - floorValue > 1.0 ? (top - floorValue) * 1.15 : 1.0;
    floorValue -= (span - (top - floorValue)) / 2.0;

    cairo_set_source_rgb(pCairo, 0x3c / 255.0, 0xcf / 255.0, 0x8e / 255.0);
    cairo_set_line_width(pCairo, 1.6);
    cairo_set_line_join(pCairo, CAIRO_LINE_JOIN_ROUND);
    const double step = static_cast<double>(width) / static_cast<double>(samples.size() - 1);
    for (size_t i = 0; i < samples.size(); ++i) {
        const double x = step * static_cast<double>(i);
        const double y = height - ((samples[i] - floorValue) / span) * (height - 4.0) - 2.0;
        if (i == 0) {
            cairo_move_to(pCairo, x, y);
        } else {
            cairo_line_to(pCairo, x, y);
        }
    }
    cairo_stroke(pCairo);
}

GtkWidget *SessionsPage::buildMemoryCard() {
    GtkWidget *pPeak = tbxLabel("", "tbx-stat-label");
    pPeak_ = GTK_LABEL(pPeak);
    gtk_label_set_xalign(GTK_LABEL(pPeak), 1.0f);

    GtkWidget *pTitle = tbxLabel(i18n::tr("Memory usage"), "tbx-stat-label");
    gtk_widget_set_hexpand(pTitle, TRUE);

    GtkWidget *pHead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(pHead), pTitle);
    gtk_box_append(GTK_BOX(pHead), pPeak);

    pChart_ = gtk_drawing_area_new();
    gtk_widget_set_size_request(pChart_, -1, 52);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(pChart_), drawChart, this, nullptr);

    GtkWidget *pInner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(pInner, 16);
    gtk_widget_set_margin_end(pInner, 16);
    gtk_widget_set_margin_top(pInner, 12);
    gtk_widget_set_margin_bottom(pInner, 12);
    gtk_box_append(GTK_BOX(pInner), pHead);
    gtk_box_append(GTK_BOX(pInner), pChart_);

    GtkWidget *pCard = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(pCard, "tbx-stat");
    gtk_box_append(GTK_BOX(pCard), pInner);
    return pCard;
}

GtkWidget *SessionsPage::buildActions() {
    GtkWidget *pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);

    GtkWidget *pFolder = labelledIconButton(kAssetFolder, kAssetFolderLen, i18n::tr("Open log folder"));
    g_signal_connect(pFolder, "clicked", G_CALLBACK(onFolderClicked), this);
    gtk_box_append(GTK_BOX(pRow), pFolder);

    GtkWidget *pCopy = labelledIconButton(kAssetCopy, kAssetCopyLen, i18n::tr("Copy logs"));
    g_signal_connect(pCopy, "clicked", G_CALLBACK(onCopyClicked), this);
    gtk_box_append(GTK_BOX(pRow), pCopy);

    GtkWidget *pSave = labelledIconButton(kAssetSave, kAssetSaveLen, i18n::tr("Save to file"));
    g_signal_connect(pSave, "clicked", G_CALLBACK(onSaveClicked), this);
    gtk_box_append(GTK_BOX(pRow), pSave);

    GtkWidget *pPopOut = labelledIconButton(kAssetPopout, kAssetPopoutLen, i18n::tr("Pop out"));
    g_signal_connect(pPopOut, "clicked", G_CALLBACK(onPopOutClicked), this);
    gtk_box_append(GTK_BOX(pRow), pPopOut);

    GtkWidget *pReport = labelledIconButton(kAssetInfo, kAssetInfoLen, i18n::tr("Report bug"));
    g_signal_connect(pReport, "clicked", G_CALLBACK(onReportClicked), this);
    gtk_box_append(GTK_BOX(pRow), pReport);
    return pRow;
}

GtkWidget *SessionsPage::buildLogPane() {
    GtkWidget *pPane = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_hexpand(pPane, TRUE);
    gtk_widget_set_margin_start(pPane, 24);
    gtk_widget_set_margin_end(pPane, 24);
    gtk_widget_set_margin_top(pPane, 16);
    gtk_widget_set_margin_bottom(pPane, 16);

    gtk_box_append(GTK_BOX(pPane), buildDetailHeader());
    gtk_box_append(GTK_BOX(pPane), buildStatCards());
#if 0
    gtk_box_append(GTK_BOX(pPane), buildMemoryCard());
#endif
    pActions_ = buildActions();
    gtk_box_append(GTK_BOX(pPane), pActions_);

    GtkWidget *pView = gtk_text_view_new();
    pLog_ = GTK_TEXT_VIEW(pView);
    gtk_widget_add_css_class(pView, "tbx-log-view");
    gtk_text_view_set_editable(pLog_, FALSE);
    gtk_text_view_set_cursor_visible(pLog_, FALSE);
    gtk_text_view_set_wrap_mode(pLog_, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(pLog_, 14);
    gtk_text_view_set_right_margin(pLog_, 14);
    gtk_text_view_set_top_margin(pLog_, 12);
    gtk_text_view_set_pixels_above_lines(pLog_, 1);
    gtk_text_view_set_pixels_below_lines(pLog_, 2);
    gtk_text_view_set_bottom_margin(pLog_, 12);
    pBuffer_ = gtk_text_view_get_buffer(pLog_);

    GtkGesture *pLineSelect = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(pLineSelect), GDK_BUTTON_PRIMARY);
    g_signal_connect(pLineSelect, "pressed", G_CALLBACK(onLogClick), this);
    gtk_widget_add_controller(pView, GTK_EVENT_CONTROLLER(pLineSelect));

    addLogTags(pBuffer_);

    pLogScroll_ = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pLogScroll_), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(pLogScroll_), FALSE);
    gtk_widget_add_css_class(pLogScroll_, "tbx-log");
    gtk_widget_set_size_request(pLogScroll_, 320, 120);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pLogScroll_), pView);
    gtk_widget_set_vexpand(pLogScroll_, TRUE);
    gtk_box_append(GTK_BOX(pPane), pLogScroll_);

    connectTailFollow(logFollow_, pLogScroll_, pLog_);
    g_signal_connect(verticalPosition(pLogScroll_), "value-changed", G_CALLBACK(onLogPositionChanged), this);

    pFindBar_ = buildFindBar();
    gtk_box_append(GTK_BOX(pPane), pFindBar_);
    return pPane;
}


std::vector<SessionsPage::RenderedRow> SessionsPage::shapeOf(const SessionsView &view) {
    std::vector<RenderedRow> shape;
    for (const SessionRow &row : view.running) shape.push_back({row.pid, true, row.crashed});
    for (const SessionRow &row : view.ended) shape.push_back({row.pid, false, row.crashed});
    return shape;
}

void SessionsPage::updateMetaInPlace(const SessionsView &view) {
    size_t at = 0;
    for (const std::vector<SessionRow> *group : {&view.running, &view.ended}) {
        for (const SessionRow &row : *group) {
            if (at >= renderedMetas_.size()) return;
            if (gtk_label_get_text(renderedMetas_[at]) != row.meta) {
                gtk_label_set_text(renderedMetas_[at], row.meta.c_str());
            }
            ++at;
        }
    }
}

void SessionsPage::rebuildList(const SessionsView &view) {
    for (GtkWidget *pRow : rows_) gtk_list_box_remove(GTK_LIST_BOX(pListBox_), pRow);
    rows_.clear();
    renderedMetas_.clear();

    auto addCaption = [&](const std::string &text) {
        GtkWidget *pCaption = tbxLabel(text, "tbx-caption");
        gtk_widget_set_margin_top(pCaption, rows_.empty() ? 0 : 18);
        gtk_widget_set_margin_bottom(pCaption, 8);
        GtkWidget *pRow = gtk_list_box_row_new();
        gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(pRow), FALSE);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(pRow), FALSE);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(pRow), pCaption);
        gtk_list_box_append(GTK_LIST_BOX(pListBox_), pRow);
        rows_.push_back(pRow);
    };

    auto addRow = [&](const SessionRow &entry, GtkWidget *pChild) {
        GtkWidget *pRow = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(pRow), pChild);
        g_object_set_data(G_OBJECT(pRow), "tuxblox-pid", GINT_TO_POINTER(entry.pid));
        gtk_list_box_append(GTK_LIST_BOX(pListBox_), pRow);
        rows_.push_back(pRow);
        if (entry.pid == selectedPid_) gtk_list_box_select_row(GTK_LIST_BOX(pListBox_), GTK_LIST_BOX_ROW(pRow));
    };

    if (!view.running.empty()) {
        addCaption(i18n::trf("Running \xC2\xB7 {0}", {std::to_string(view.running.size())}));
        for (const SessionRow &entry : view.running) {
            GtkWidget *pName = tbxLabel(entry.name, "tbx-title");
            gtk_label_set_ellipsize(GTK_LABEL(pName), PANGO_ELLIPSIZE_END);
            GtkWidget *pHead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
            gtk_box_append(GTK_BOX(pHead), tbxDot(7, "tbx-dot-green"));
            gtk_box_append(GTK_BOX(pHead), pName);

            GtkWidget *pMeta = tbxLabel(entry.meta, "tbx-row-subtitle");
            gtk_label_set_ellipsize(GTK_LABEL(pMeta), PANGO_ELLIPSIZE_END);
            renderedMetas_.push_back(GTK_LABEL(pMeta));

            GtkWidget *pText = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
            gtk_widget_set_hexpand(pText, TRUE);
            gtk_box_append(GTK_BOX(pText), pHead);
            gtk_box_append(GTK_BOX(pText), pMeta);

            GtkWidget *pStop = iconButton(kAssetStop, kAssetStopLen, i18n::tr("Stop this session"));
            gtk_widget_remove_css_class(pStop, "flat");
            gtk_widget_add_css_class(pStop, "tbx-btn-danger");
            gtk_widget_add_css_class(pStop, "tbx-icon-button");
            gtk_widget_set_valign(pStop, GTK_ALIGN_CENTER);
            g_object_set_data(G_OBJECT(pStop), "tuxblox-pid", GINT_TO_POINTER(entry.pid));
            g_signal_connect(pStop, "clicked", G_CALLBACK(onRowStopClicked), this);

            GtkWidget *pCard = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
            gtk_widget_add_css_class(pCard, "tbx-session-card");
            gtk_widget_set_margin_top(pCard, 3);
            gtk_widget_set_margin_bottom(pCard, 3);
            gtk_box_append(GTK_BOX(pCard), pText);
            gtk_box_append(GTK_BOX(pCard), pStop);
            addRow(entry, pCard);
        }
    }

    if (!view.ended.empty()) {
        addCaption(i18n::tr("History"));
        for (const SessionRow &entry : view.ended) {
            GtkWidget *pName = tbxLabel(entry.name, "tbx-history-name");
            gtk_label_set_ellipsize(GTK_LABEL(pName), PANGO_ELLIPSIZE_END);
            gtk_widget_set_hexpand(pName, TRUE);

            GtkWidget *pMeta = tbxLabel(entry.meta, entry.crashed ? "tbx-crashed" : "tbx-row-subtitle");
            gtk_label_set_xalign(GTK_LABEL(pMeta), 1.0f);
            renderedMetas_.push_back(GTK_LABEL(pMeta));

            GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
            gtk_widget_add_css_class(pBox, "tbx-history-row");
            gtk_box_append(GTK_BOX(pBox), pName);
            gtk_box_append(GTK_BOX(pBox), pMeta);
            addRow(entry, pBox);
        }
    }

    gtk_widget_set_visible(pEmpty_, !view.emptyMessage.empty());
    if (!view.emptyMessage.empty()) gtk_label_set_text(GTK_LABEL(pEmpty_), view.emptyMessage.c_str());
}

void SessionsPage::highlightSelectedRow() {
    for (GtkWidget *pRow : rows_) {
        if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pRow), "tuxblox-pid")) != selectedPid_) continue;
        gtk_list_box_select_row(GTK_LIST_BOX(pListBox_), GTK_LIST_BOX_ROW(pRow));
        return;
    }
}

void SessionsPage::selectSession(int pid) {
    if (pid == selectedPid_) return;
    selectedPid_ = pid;
    highlightSelectedRow();
    entries_.clear();
    matchCount_ = 0;
    currentMatch_ = 0;
    pReader_.reset();
    readerCaptured_.clear();
    readerRoblox_.clear();
    logFollow_.away = false;
    replacingText_ = false;
    gtk_text_buffer_set_text(pBuffer_, "", 0);
    gtk_label_set_text(pSources_, "");
    gtk_widget_set_visible(GTK_WIDGET(pSources_), FALSE);
    gtk_widget_set_tooltip_text(GTK_WIDGET(pName_), nullptr);
}

void SessionsPage::reconcileReader(const AppSnapshot &snap) {
    const Session *pSession = nullptr;
    for (const Session &session : snap.sessionList) {
        if (session.pid == selectedPid_) pSession = &session;
    }
    if (pSession == nullptr) return;

    const std::string wantCaptured = pSession->capturedLogPath;
    const bool merged = !pSession->running && !pSession->robloxLogPath.empty() &&
                        !std::filesystem::exists(pSession->robloxLogPath);
    const std::string wantRoblox = merged ? std::string() : pSession->robloxLogPath;

    if (pReader_ != nullptr && wantCaptured == readerCaptured_ && wantRoblox == readerRoblox_) return;

    pReader_ = std::make_unique<SessionLogReader>(wantCaptured, wantRoblox);
    gtk_widget_set_tooltip_text(GTK_WIDGET(pName_), pReader_->describeSources().c_str());
    readerCaptured_ = wantCaptured;
    readerRoblox_ = wantRoblox;
    if (wantCaptured.empty() && wantRoblox.empty()) {
        entries_.clear();
        matchCount_ = 0;
        gtk_text_buffer_set_text(pBuffer_, "", 0);
        replacingText_ = false;
    } else {
        replacingText_ = true;
    }
}

void SessionsPage::appendEntry(const LogEntry &entry) {
    if (!filter_.shows(entry.category)) return;
    writeEntry(pBuffer_, entry, tidy_.on);
    matchCount_ += countMatchesInEntry(entry, tidy_.on, renderedQuery_);
}

void SessionsPage::applyFilter() {
    showEntries();
}

void SessionsPage::showEntries() {
    gtk_text_buffer_set_text(pBuffer_, "", 0);
    matchCount_ = 0;
    for (const LogEntry &entry : entries_) appendEntry(entry);
    applyFind();
    logFollow_.away = false;
    scrollToTail();
}

void SessionsPage::highlightVisibleMatches() {
    tagVisibleMatches(pLog_, pBuffer_, renderedQuery_);
}

void SessionsPage::showMatchCount() {
    if (renderedQuery_.empty()) {
        gtk_label_set_text(pFindCount_, "");
        return;
    }
    if (matchCount_ == 0) {
        gtk_label_set_text(pFindCount_, i18n::tr("no matches"));
        return;
    }
    gtk_label_set_text(pFindCount_, i18n::trf("{0} of {1}", {std::to_string(currentMatch_ + 1),
                                                            std::to_string(matchCount_)}).c_str());
}

// counting in the entries beats searching the whole buffer
void SessionsPage::applyFind() {
    matchCount_ = 0;
    for (const LogEntry &entry : entries_) {
        if (filter_.shows(entry.category)) matchCount_ += countMatchesInEntry(entry, tidy_.on, renderedQuery_);
    }

    currentMatch_ = 0;
    if (renderedQuery_.empty() || matchCount_ == 0) {
        highlightVisibleMatches();
        showMatchCount();
        return;
    }

    GtkTextIter from;
    gtk_text_buffer_get_start_iter(pBuffer_, &from);
    GtkTextIter hitStart;
    GtkTextIter hitEnd;
    if (gtk_text_iter_forward_search(&from, renderedQuery_.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr)) {
        logFollow_.readerMoved = true;
        scrollToHit(pLog_, pBuffer_, hitStart);
    }
    highlightVisibleMatches();
    showMatchCount();
}

void SessionsPage::stepToMatch(int step) {
    if (renderedQuery_.empty() || matchCount_ == 0) return;
    GtkTextMark *pMark = gtk_text_buffer_get_mark(pBuffer_, "find");
    GtkTextIter at;
    if (pMark != nullptr) {
        gtk_text_buffer_get_iter_at_mark(pBuffer_, &at, pMark);
    } else {
        gtk_text_buffer_get_start_iter(pBuffer_, &at);
    }

    GtkTextIter hitStart;
    GtkTextIter hitEnd;
    bool found = false;
    if (step >= 0) {
        if (pMark != nullptr) gtk_text_iter_forward_char(&at);
        found = gtk_text_iter_forward_search(&at, renderedQuery_.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr);
        if (!found) {
            gtk_text_buffer_get_start_iter(pBuffer_, &at);
            found = gtk_text_iter_forward_search(&at, renderedQuery_.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr);
        }
    } else {
        found = gtk_text_iter_backward_search(&at, renderedQuery_.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr);
        if (!found) {
            gtk_text_buffer_get_end_iter(pBuffer_, &at);
            found = gtk_text_iter_backward_search(&at, renderedQuery_.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr);
        }
    }
    if (!found) return;

    const size_t count = matchCount_;
    currentMatch_ = step >= 0 ? (currentMatch_ + 1) % count : (currentMatch_ + count - 1) % count;
    logFollow_.readerMoved = true;
    scrollToHit(pLog_, pBuffer_, hitStart);
    highlightVisibleMatches();
    showMatchCount();
}

void SessionsPage::refreshHeader(const AppSnapshot &snap) {
    for (const Session &session : snap.sessionList) {
        if (session.pid != selectedPid_) continue;
        gtk_label_set_text(pName_, session.target == LaunchTarget::Player ? "Roblox Player" : "Roblox Studio");
        gtk_label_set_text(pState_, session.running ? i18n::tr("Running") : i18n::tr("Ended"));
        gtk_widget_set_visible(GTK_WIDGET(pState_), !session.running);

        std::string meta;
        if (!session.endedReason.empty()) {
            meta = session.endedReason == "crashed" ? i18n::tr("crashed") : session.endedReason;
        }
        const AppVersions &versions =
            session.target == LaunchTarget::Player ? snap.versions.player : snap.versions.studio;
        for (const InstalledVersion &installed : versions.installed) {
            if (installed.hash != versions.activeHash || installed.versionString.empty()) continue;
            if (!meta.empty()) meta += " \xC2\xB7 ";
            meta += installed.versionString;
            break;
        }
        if (!meta.empty()) meta += " \xC2\xB7 ";
        meta += i18n::trf("PID {0}", {std::to_string(session.pid)});
        gtk_label_set_text(pMeta_, meta.c_str());

        const std::time_t now = std::time(nullptr);
        gtk_label_set_text(pStatUptime_, formatUptime(static_cast<long>(
            (session.running ? now : session.endedAt) - session.startedAt)).c_str());
        gtk_label_set_text(pStatMemory_,
                           session.residentBytes > 0 ? formatBytes(session.residentBytes).c_str() : "--");
        gtk_label_set_text(pStatCpu_,
                           session.cpuPercent
                               ? (std::to_string(static_cast<int>(*session.cpuPercent + 0.5)) + "%").c_str()
                               : "--");
        if (pPeak_) {
            gtk_label_set_text(pPeak_, session.peakResidentBytes > 0
                                           ? i18n::trf("peak {0}", {formatBytes(session.peakResidentBytes)}).c_str()
                                           : "");
        }
        chartSamples_.assign(session.memorySamples.begin(), session.memorySamples.end());
        if (pChart_) gtk_widget_queue_draw(pChart_);
        gtk_widget_set_visible(pActions_, TRUE);
        gtk_widget_set_visible(pLogScroll_, TRUE);
        gtk_widget_set_visible(pFindBar_, TRUE);
        return;
    }
    gtk_label_set_text(pName_, i18n::tr("No session selected"));
    gtk_label_set_text(pMeta_, "");
    gtk_label_set_text(pStatUptime_, "--");
    gtk_label_set_text(pStatMemory_, "--");
    gtk_label_set_text(pStatCpu_, "--");
    if (pPeak_) gtk_label_set_text(pPeak_, "");
    gtk_widget_set_visible(GTK_WIDGET(pState_), FALSE);
    chartSamples_.clear();
    if (pChart_) gtk_widget_queue_draw(pChart_);
    gtk_widget_set_visible(pActions_, FALSE);
    gtk_widget_set_visible(pLogScroll_, FALSE);
    gtk_widget_set_visible(pFindBar_, FALSE);
}

void SessionsPage::update(const AppSnapshot &snap) {
    pumpPopOuts();
    const SessionsView all = sessionsView(snap.sessionList, std::time(nullptr));
    const SessionsView &shown = all;

    const std::vector<RenderedRow> shape = shapeOf(shown);
    const bool sameShape = shape.size() == renderedShape_.size() && shown.emptyMessage == renderedEmpty_ &&
                           std::equal(shape.begin(), shape.end(), renderedShape_.begin(),
                                      [](const RenderedRow &a, const RenderedRow &b) {
                                          return a.pid == b.pid && a.running == b.running && a.crashed == b.crashed;
                                      });
    if (sameShape) {
        updateMetaInPlace(shown);
    } else {
        rebuildList(shown);
        renderedShape_ = shape;
        renderedEmpty_ = shown.emptyMessage;
    }

    const int requested = app_.takeSessionToShow();
    if (requested != 0) selectSession(requested);

    if (selectedPid_ == 0 && !shown.running.empty()) selectSession(shown.running.back().pid);
    if (!sameShape) highlightSelectedRow();
    refreshHeader(snap);
    if (selectedPid_ != 0) reconcileReader(snap);

    if (snap.activeTab != Tab::Sessions || pReader_ == nullptr) return;

    gtk_widget_set_visible(pJumpToEnd_, follow_.on && logFollow_.away);

    std::vector<LogEntry> fresh = pReader_->pump();
    if (pReader_->startedOver() || (replacingText_ && !fresh.empty())) {
        entries_.clear();
        matchCount_ = 0;
        gtk_text_buffer_set_text(pBuffer_, "", 0);
        replacingText_ = false;
    }
    if (fresh.empty()) return;

    for (const LogEntry &entry : fresh) {
        entries_.push_back(entry);
        appendEntry(entry);
    }
    if (!renderedQuery_.empty()) {
        highlightVisibleMatches();
        gtk_label_set_text(pFindCount_, matchCount_ == 0
                                            ? i18n::tr("no matches")
                                            : i18n::trf("{0} of {1}", {std::to_string(currentMatch_ + 1),
                                                                       std::to_string(matchCount_)}).c_str());
    }

    if (follow_.on && !logFollow_.away) scrollToTail();
}


void SessionsPage::onRowActivated(GtkListBox *, GtkListBoxRow *pRow, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    const int pid = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pRow), "tuxblox-pid"));
    if (pid != 0) pSelf->selectSession(pid);
}

void SessionsPage::onToggle(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    auto *pToggle = static_cast<Toggle *>(g_object_get_data(G_OBJECT(pButton), "tuxblox-toggle"));
    pToggle->on = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pButton));

    gtk_text_view_set_wrap_mode(pSelf->pLog_, pSelf->wrap_.on ? GTK_WRAP_WORD_CHAR : GTK_WRAP_NONE);
    pSelf->logFollow_.enabled = pSelf->follow_.on;
    if (pToggle == &pSelf->follow_ && pSelf->follow_.on) {
        pSelf->logFollow_.away = false;
        pSelf->scrollToTail();
    }
    if (pToggle == &pSelf->tidy_) pSelf->showEntries();
}

void SessionsPage::onFilterToggled(GtkCheckButton *pCheck, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    auto *pFlag = static_cast<bool *>(g_object_get_data(G_OBJECT(pCheck), "tuxblox-filter"));
    if (pFlag == nullptr) return;
    *pFlag = gtk_check_button_get_active(pCheck) != FALSE;
    pSelf->applyFilter();
}

void SessionsPage::onRowStopClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    pSelf->app_.requestStopSession(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pButton), "tuxblox-pid")));
}

void SessionsPage::onCopyClicked(GtkButton *, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(pSelf->pBuffer_, &start, &end);
    char *pText = gtk_text_buffer_get_text(pSelf->pBuffer_, &start, &end, FALSE);
    gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(pSelf->pLog_)), pText);
    g_free(pText);
}

void SessionsPage::onSaveClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    GtkFileDialog *pDialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(pDialog, i18n::tr("Save to file"));
    gtk_file_dialog_set_initial_name(
        pDialog, ("TuxBlox-session-" + std::to_string(pSelf->selectedPid_) + ".log").c_str());
    gtk_file_dialog_save(pDialog, GTK_WINDOW(gtk_widget_get_root(GTK_WIDGET(pButton))), nullptr, onSaveChosen,
                         pSelf);
    g_object_unref(pDialog);
}

void SessionsPage::onSaveChosen(GObject *pSource, GAsyncResult *pResult, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    GError *pError = nullptr;
    GFile *pFile = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(pSource), pResult, &pError);
    if (pFile == nullptr) {
        const bool dismissed = pError != nullptr && g_error_matches(pError, GTK_DIALOG_ERROR,
                                                                   GTK_DIALOG_ERROR_DISMISSED);
        if (!dismissed) {
            showNotice(GTK_WIDGET(pSelf->pLog_), i18n::tr("The log could not be saved"),
                       pError != nullptr ? pError->message : "");
        }
        g_clear_error(&pError);
        return;
    }

    char *pPath = g_file_get_path(pFile);
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(pSelf->pBuffer_, &start, &end);
    char *pText = gtk_text_buffer_get_text(pSelf->pBuffer_, &start, &end, FALSE);

    bool wrote = false;
    if (pPath != nullptr) {
        std::ofstream out(pPath);
        out << pText;
        wrote = out.good();
    }
    if (!wrote) {
        showNotice(GTK_WIDGET(pSelf->pLog_), i18n::tr("The log could not be saved"),
                   i18n::tr("Check that you can write to that folder and try again."));
    }

    g_free(pText);
    g_free(pPath);
    g_object_unref(pFile);
}

void SessionsPage::sendSessionReport(const Session &session) {
    CrashReport report;
    report.launcherVersion = releaseVersion();
    report.compatVersion = readInstalledCompatVersion(app_.installDir()).value_or("");
    report.target = session.target;
    report.tuxbloxExitCode = 0;
    report.robloxExitCode = std::nullopt;
    report.logPath = session.capturedLogPath;
    report.systemInfo = collectSystemInfo();
    report.settings = app_.snapshot().settings;

    const ReportMessage told = reportResultMessage(uploadCrashReport(report));
    showErrorMessageBox(told.title, told.body);
}

void SessionsPage::onReportClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    const AppSnapshot snap = pSelf->app_.snapshot();
    const Session *pSession = nullptr;
    for (const Session &session : snap.sessionList) {
        if (session.pid == pSelf->selectedPid_) pSession = &session;
    }
    if (pSession == nullptr) return;

    if (!telemetryReachable()) {
        showErrorMessageBox(i18n::tr("Unable to report session"),
                            i18n::tr("You seem to be offline. You need to be online to report sessions. If "
                                     "you are online, please check your internet connection and try again "
                                     "later."));
        return;
    }

    const int pid = pSession->pid;
    GtkWidget *pLink = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(pLink),
                         "<a href=\"https://tuxblox.net/privacy\">https://tuxblox.net/privacy</a>");
    gtk_label_set_xalign(GTK_LABEL(pLink), 0.0);

    std::vector<DialogButton> buttons;
    buttons.push_back({i18n::tr("Cancel"), nullptr, nullptr, false});
    buttons.push_back({i18n::tr("Report"), "suggested-action", [pSelf, pid] {
                           const AppSnapshot later = pSelf->app_.snapshot();
                           for (const Session &session : later.sessionList) {
                               if (session.pid == pid) pSelf->sendSessionReport(session);
                           }
                       },
                       true});

    AdwDialog *pDialog = buildDialog(i18n::tr("Report session to TuxBlox?"),
                                     i18n::tr("This will report the session logs and necessary device "
                                              "information to TuxBlox. Check our Privacy Policy for what is "
                                              "collected:"),
                                     std::move(buttons), pLink);
    adw_dialog_present(pDialog, pSelf->pLogScroll_);
}

void SessionsPage::onPopOutClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    const AppSnapshot snap = pSelf->app_.snapshot();
    const Session *pSession = nullptr;
    for (const Session &session : snap.sessionList) {
        if (session.pid == pSelf->selectedPid_) pSession = &session;
    }
    if (pSession == nullptr) return;

    for (const std::unique_ptr<PopOut> &open : pSelf->popOuts_) {
        if (open->pid != pSession->pid) continue;
        gtk_window_present(open->pWindow);
        return;
    }

    auto popOut = std::make_unique<PopOut>();
    popOut->pid = pSession->pid;
    popOut->pBuffer = gtk_text_buffer_new(nullptr);
    addLogTags(popOut->pBuffer);

    GtkWidget *pView = gtk_text_view_new_with_buffer(popOut->pBuffer);
    popOut->pView = GTK_TEXT_VIEW(pView);
    gtk_widget_add_css_class(pView, "tbx-log-view");
    gtk_text_view_set_editable(popOut->pView, FALSE);
    gtk_text_view_set_cursor_visible(popOut->pView, FALSE);
    gtk_text_view_set_wrap_mode(popOut->pView, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(popOut->pView, 14);
    gtk_text_view_set_right_margin(popOut->pView, 14);
    gtk_text_view_set_top_margin(popOut->pView, 12);
    gtk_text_view_set_bottom_margin(popOut->pView, 12);

    GtkWidget *pScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pScroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pScroll), pView);
    gtk_widget_set_vexpand(pScroll, TRUE);
    gtk_widget_add_css_class(pScroll, "tbx-page");
    connectTailFollow(popOut->follow, pScroll, popOut->pView);
    g_signal_connect(verticalPosition(pScroll), "value-changed", G_CALLBACK(onPopOutPositionChanged), popOut.get());

    GtkWidget *pFind = gtk_search_entry_new();
    popOut->pFindEntry = pFind;
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(pFind), i18n::tr("Find in log"));
    gtk_widget_set_size_request(pFind, 220, -1);
    g_signal_connect(pFind, "search-changed", G_CALLBACK(onPopOutFindChanged), popOut.get());

    GtkWidget *pPrevious = iconButton(kAssetChevronUp, kAssetChevronUpLen, i18n::tr("Previous match"));
    g_object_set_data(G_OBJECT(pPrevious), "tuxblox-step", GINT_TO_POINTER(-1));
    g_signal_connect(pPrevious, "clicked", G_CALLBACK(onPopOutFindStep), popOut.get());

    GtkWidget *pNext = iconButton(kAssetChevronDown, kAssetChevronDownLen, i18n::tr("Next match"));
    g_object_set_data(G_OBJECT(pNext), "tuxblox-step", GINT_TO_POINTER(1));
    g_signal_connect(pNext, "clicked", G_CALLBACK(onPopOutFindStep), popOut.get());

    GtkWidget *pClose = iconButton(kAssetClose, kAssetCloseLen, i18n::tr("Close"));
    g_signal_connect(pClose, "clicked", G_CALLBACK(onPopOutFindClose), popOut.get());

    GtkWidget *pFindBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    popOut->pFindBar = pFindBar;
    gtk_widget_add_css_class(pFindBar, "tbx-find-panel");
    gtk_widget_set_halign(pFindBar, GTK_ALIGN_END);
    gtk_widget_set_valign(pFindBar, GTK_ALIGN_START);
    gtk_widget_set_margin_end(pFindBar, 16);
    gtk_widget_set_margin_top(pFindBar, 12);
    gtk_widget_set_visible(pFindBar, FALSE);
    gtk_box_append(GTK_BOX(pFindBar), pFind);
    gtk_box_append(GTK_BOX(pFindBar), pPrevious);
    gtk_box_append(GTK_BOX(pFindBar), pNext);
    gtk_box_append(GTK_BOX(pFindBar), pClose);

    GtkWidget *pBody = gtk_overlay_new();
    gtk_widget_add_css_class(pBody, "tbx-page");
    gtk_overlay_set_child(GTK_OVERLAY(pBody), pScroll);
    gtk_overlay_add_overlay(GTK_OVERLAY(pBody), pFindBar);

    const std::string name = pSession->target == LaunchTarget::Player ? "Roblox Player" : "Roblox Studio";
    const std::string version = sessionVersionString(snap, *pSession);
    const std::string pid = std::to_string(pSession->pid);
    const std::string title =
        version.empty() ? i18n::trf("Session log for {0} (PID {1})", {name, pid})
                        : i18n::trf("Session log for {0} {1} (PID {2})", {name, version, pid});

    GtkWidget *pWindow = gtk_window_new();
    popOut->pWindow = GTK_WINDOW(pWindow);
    gtk_window_set_title(popOut->pWindow, title.c_str());
    gtk_window_set_default_size(popOut->pWindow, 820, 560);
    gtk_window_set_child(popOut->pWindow, pBody);
    g_signal_connect(pWindow, "destroy", G_CALLBACK(onPopOutClosed), pSelf);

    GtkEventController *pKeys = gtk_event_controller_key_new();
    g_signal_connect(pKeys, "key-pressed", G_CALLBACK(onPopOutKeyPressed), popOut.get());
    gtk_widget_add_controller(pWindow, pKeys);

    popOut->pReader = std::make_unique<SessionLogReader>(pSession->capturedLogPath, pSession->robloxLogPath);
    pSelf->popOuts_.push_back(std::move(popOut));
    pSelf->pumpPopOuts();
    gtk_window_present(GTK_WINDOW(pWindow));
}

void SessionsPage::onPopOutClosed(GtkWindow *pWindow, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    for (auto it = pSelf->popOuts_.begin(); it != pSelf->popOuts_.end(); ++it) {
        if ((*it)->pWindow != pWindow) continue;
        pSelf->popOuts_.erase(it);
        return;
    }
}

void SessionsPage::findInPopOut(PopOut &out) {
    tagVisibleMatches(out.pView, out.pBuffer, gtk_editable_get_text(GTK_EDITABLE(out.pFindEntry)));
}

void SessionsPage::stepPopOutFind(PopOut &out, int step) {
    const std::string query = gtk_editable_get_text(GTK_EDITABLE(out.pFindEntry));
    if (query.empty()) return;

    GtkTextMark *pMark = gtk_text_buffer_get_mark(out.pBuffer, "find");
    GtkTextIter at;
    if (pMark != nullptr) {
        gtk_text_buffer_get_iter_at_mark(out.pBuffer, &at, pMark);
    } else {
        gtk_text_buffer_get_start_iter(out.pBuffer, &at);
    }

    GtkTextIter hitStart;
    GtkTextIter hitEnd;
    bool found = false;
    if (step >= 0) {
        if (pMark != nullptr) gtk_text_iter_forward_char(&at);
        found = gtk_text_iter_forward_search(&at, query.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr);
        if (!found) {
            gtk_text_buffer_get_start_iter(out.pBuffer, &at);
            found = gtk_text_iter_forward_search(&at, query.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr);
        }
    } else {
        found = gtk_text_iter_backward_search(&at, query.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr);
        if (!found) {
            gtk_text_buffer_get_end_iter(out.pBuffer, &at);
            found = gtk_text_iter_backward_search(&at, query.c_str(), kFindFlags, &hitStart, &hitEnd, nullptr);
        }
    }
    if (!found) return;

    out.follow.readerMoved = true;
    scrollToHit(out.pView, out.pBuffer, hitStart);
    findInPopOut(out);
}

void SessionsPage::onPopOutPositionChanged(GtkAdjustment *, gpointer data) {
    findInPopOut(*static_cast<PopOut *>(data));
}

void SessionsPage::onPopOutFindChanged(GtkEditable *, gpointer data) {
    auto *pOut = static_cast<PopOut *>(data);
    GtkTextMark *pMark = gtk_text_buffer_get_mark(pOut->pBuffer, "find");
    if (pMark != nullptr) gtk_text_buffer_delete_mark(pOut->pBuffer, pMark);
    findInPopOut(*pOut);
    stepPopOutFind(*pOut, 0);
}

void SessionsPage::onPopOutFindStep(GtkButton *pButton, gpointer data) {
    stepPopOutFind(*static_cast<PopOut *>(data),
                   GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pButton), "tuxblox-step")));
}

void SessionsPage::onPopOutFindClose(GtkButton *, gpointer data) {
    auto *pOut = static_cast<PopOut *>(data);
    gtk_editable_set_text(GTK_EDITABLE(pOut->pFindEntry), "");
    findInPopOut(*pOut);
    gtk_widget_set_visible(pOut->pFindBar, FALSE);
}

gboolean SessionsPage::onPopOutKeyPressed(GtkEventControllerKey *, guint keyval, guint, GdkModifierType state,
                                          gpointer data) {
    if ((state & GDK_CONTROL_MASK) == 0 || (keyval != GDK_KEY_f && keyval != GDK_KEY_F)) return FALSE;
    auto *pOut = static_cast<PopOut *>(data);
    const bool opening = gtk_widget_get_visible(pOut->pFindBar) == FALSE;
    gtk_widget_set_visible(pOut->pFindBar, opening);
    if (opening) {
        gtk_widget_grab_focus(pOut->pFindEntry);
    } else {
        gtk_editable_set_text(GTK_EDITABLE(pOut->pFindEntry), "");
        findInPopOut(*pOut);
    }
    return TRUE;
}

void SessionsPage::pumpPopOuts() {
    for (const std::unique_ptr<PopOut> &open : popOuts_) {
        if (open->pReader == nullptr) continue;
        std::vector<LogEntry> fresh = open->pReader->pump();
        if (open->pReader->startedOver()) gtk_text_buffer_set_text(open->pBuffer, "", 0);
        if (fresh.empty()) continue;
        for (const LogEntry &entry : fresh) writeEntry(open->pBuffer, entry, tidy_.on);
        if (open->pFindBar != nullptr && gtk_widget_get_visible(open->pFindBar)) findInPopOut(*open);
        if (!open->follow.away) pinToTail(open->follow);
    }
}

void SessionsPage::onFolderClicked(GtkButton *, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    for (const Session &session : pSelf->app_.snapshot().sessionList) {
        if (session.pid != pSelf->selectedPid_ || session.capturedLogPath.empty()) continue;
        const size_t slash = session.capturedLogPath.rfind('/');
        if (slash == std::string::npos) return;
        openUrl(("file://" + session.capturedLogPath.substr(0, slash)).c_str());
        return;
    }
}

void SessionsPage::onFindChanged(GtkEditable *pEditable, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    pSelf->renderedQuery_ = gtk_editable_get_text(pEditable);
    pSelf->applyFind();
}

// the view measures new line heights over several frames
void SessionsPage::pinToTail(const TailFollow &follow) {
    GtkAdjustment *pPosition = verticalPosition(follow.pScroll);
    gtk_adjustment_set_value(pPosition,
                             gtk_adjustment_get_upper(pPosition) - gtk_adjustment_get_page_size(pPosition));
}

void SessionsPage::onTailRangeChanged(GtkAdjustment *, gpointer data) {
    auto *pFollow = static_cast<TailFollow *>(data);
    if (pFollow->enabled && !pFollow->away) pinToTail(*pFollow);
}

void SessionsPage::onTailPositionChanged(GtkAdjustment *pPosition, gpointer data) {
    auto *pFollow = static_cast<TailFollow *>(data);
    pFollow->away = readerLeftLogTail(scrollStateOf(pPosition), pFollow->readerMoved, pFollow->away);
    pFollow->readerMoved = false;
}

gboolean SessionsPage::onTailScrolled(GtkEventControllerScroll *, double, double, gpointer data) {
    static_cast<TailFollow *>(data)->readerMoved = true;
    return GDK_EVENT_PROPAGATE;
}

void SessionsPage::onTailScrollbarPressed(GtkGestureClick *, int, double, double, gpointer data) {
    static_cast<TailFollow *>(data)->readerMoved = true;
}

void SessionsPage::connectTailFollow(TailFollow &follow, GtkWidget *pScroll, GtkTextView *pView) {
    follow.pScroll = pScroll;
    follow.pView = pView;
    GtkAdjustment *pPosition = verticalPosition(pScroll);
    g_signal_connect(pPosition, "changed", G_CALLBACK(onTailRangeChanged), &follow);
    g_signal_connect(pPosition, "value-changed", G_CALLBACK(onTailPositionChanged), &follow);

    GtkEventController *pScrolling = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    gtk_event_controller_set_propagation_phase(pScrolling, GTK_PHASE_CAPTURE);
    g_signal_connect(pScrolling, "scroll", G_CALLBACK(onTailScrolled), &follow);
    gtk_widget_add_controller(pScroll, pScrolling);

    // GtkScrollbar is not a GtkRange in GTK4, so it has no change-value to listen for: taking the
    // press is what tells the follow a drag of the bar was the reader rather than a new line.
    GtkWidget *pBar = gtk_scrolled_window_get_vscrollbar(GTK_SCROLLED_WINDOW(pScroll));
    if (pBar != nullptr) {
        GtkGesture *pPress = gtk_gesture_click_new();
        gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(pPress), GTK_PHASE_CAPTURE);
        g_signal_connect(pPress, "pressed", G_CALLBACK(onTailScrollbarPressed), &follow);
        gtk_widget_add_controller(pBar, GTK_EVENT_CONTROLLER(pPress));
    }
}

void SessionsPage::scrollToTail() {
    pinToTail(logFollow_);
}

void SessionsPage::onLogClick(GtkGestureClick *pGesture, int presses, double x, double y,
                               gpointer data) {
    if (presses != 2) return;
    auto *pSelf = static_cast<SessionsPage *>(data);
    int bufferX = 0;
    int bufferY = 0;
    gtk_text_view_window_to_buffer_coords(pSelf->pLog_, GTK_TEXT_WINDOW_WIDGET,
                                           static_cast<int>(x), static_cast<int>(y),
                                           &bufferX, &bufferY);
    GtkTextIter at;
    gtk_text_view_get_iter_at_location(pSelf->pLog_, &at, bufferX, bufferY);
    GtkTextIter start = at;
    GtkTextIter end = at;
    gtk_text_iter_set_line_offset(&start, 0);
    if (!gtk_text_iter_ends_line(&end)) gtk_text_iter_forward_to_line_end(&end);
    gtk_text_buffer_select_range(pSelf->pBuffer_, &start, &end);
    gtk_gesture_set_state(GTK_GESTURE(pGesture), GTK_EVENT_SEQUENCE_CLAIMED);
}

void SessionsPage::onLogPositionChanged(GtkAdjustment *, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    if (!pSelf->renderedQuery_.empty()) pSelf->highlightVisibleMatches();
}

void SessionsPage::onJumpToEnd(GtkButton *, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    pSelf->logFollow_.away = false;
    pSelf->follow_.on = true;
    pSelf->logFollow_.enabled = true;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pSelf->follow_.pButton), TRUE);
    pSelf->scrollToTail();
}

void SessionsPage::onFindStep(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SessionsPage *>(data);
    pSelf->stepToMatch(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pButton), "tuxblox-step")));
}

} // namespace tuxblox
