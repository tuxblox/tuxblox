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


#include "page_engine.h"
#include "app.h"
#include "fastflag_file.h"
#include "i18n.h"
#include "widgets.h"

#include "asset_search.h"

#include <algorithm>
#include <cstdlib>

namespace tuxblox {

namespace {

std::string lowered(const std::string &text) {
    std::string out = text;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

GtkWidget *segment(const char *pLabel, GtkWidget *pGroupWith) {
    GtkWidget *pButton = gtk_toggle_button_new_with_label(pLabel);
    gtk_widget_add_css_class(pButton, "tbx-segment");
    if (pGroupWith != nullptr) gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(pButton), GTK_TOGGLE_BUTTON(pGroupWith));
    return pButton;
}

} // namespace

EnginePage::EnginePage(App &app) : app_(app) {
    GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(pBox, 24);
    gtk_widget_set_margin_end(pBox, 24);
    gtk_widget_set_margin_top(pBox, 18);
    gtk_widget_set_margin_bottom(pBox, 18);
    gtk_box_append(GTK_BOX(pBox), buildToolbar());
    gtk_box_append(GTK_BOX(pBox), buildSections());

    pEmpty_ = tbxLabel(i18n::tr("No setting matches that."), "tbx-row-subtitle");
    gtk_widget_set_margin_top(pEmpty_, 24);
    gtk_widget_set_visible(pEmpty_, FALSE);
    gtk_box_append(GTK_BOX(pBox), pEmpty_);

    GtkWidget *pScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pScroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pScroll), pBox);
    gtk_widget_set_vexpand(pScroll, TRUE);

    pRoot_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(pRoot_, "tbx-page");
    gtk_box_append(GTK_BOX(pRoot_), pScroll);
    // gtk_box_append(GTK_BOX(pRoot_), buildUnsavedBar());
}

GtkWidget *EnginePage::widget() const { return pRoot_; }

GtkWidget *EnginePage::buildToolbar() {
    pPlayerToggle_ = segment(i18n::tr("Player"), nullptr);
    pStudioToggle_ = segment(i18n::tr("Studio"), pPlayerToggle_);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pPlayerToggle_), TRUE);
    g_signal_connect(pPlayerToggle_, "toggled", G_CALLBACK(onTargetToggled), this);

    GtkWidget *pTrough = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_add_css_class(pTrough, "tbx-segment-trough");
    gtk_widget_set_halign(pTrough, GTK_ALIGN_START);
    gtk_widget_set_valign(pTrough, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(pTrough), pPlayerToggle_);
    gtk_box_append(GTK_BOX(pTrough), pStudioToggle_);

    pSearch_ = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(pSearch_), i18n::tr("Search settings"));
    gtk_widget_set_size_request(pSearch_, 294, -1);
    gtk_widget_set_valign(pSearch_, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(pSearch_, GTK_ALIGN_END);
    gtk_widget_set_hexpand(pSearch_, TRUE);
    g_signal_connect(pSearch_, "changed", G_CALLBACK(onSearchChanged), this);

    GtkWidget *pBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(pBar), pTrough);
    gtk_box_append(GTK_BOX(pBar), pSearch_);
    return pBar;
}

GtkWidget *EnginePage::buildRow(Row &row) {
    const EngineSetting &setting = *row.pSetting;

    GtkWidget *pTitle = tbxLabel(setting.title, "tbx-row-title");

    GtkWidget *pTitleRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(pTitleRow), pTitle);

    GtkWidget *pText = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_hexpand(pText, TRUE);
    gtk_widget_set_valign(pText, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(pText), pTitleRow);
    GtkWidget *pSubtitle = tbxLabel(setting.subtitle, "tbx-row-subtitle");
    row.pSubtitle = GTK_LABEL(pSubtitle);
    gtk_widget_set_visible(pSubtitle, !setting.subtitle.empty());
    gtk_box_append(GTK_BOX(pText), pSubtitle);

    GtkWidget *pRight = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_valign(pRight, GTK_ALIGN_CENTER);

    if (setting.control == EngineControl::Slider) {
        row.pControl = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, setting.min, setting.max, 1);
        gtk_scale_set_draw_value(GTK_SCALE(row.pControl), FALSE);
        gtk_widget_set_size_request(row.pControl, 220, -1);
        gtk_widget_add_css_class(row.pControl, "tbx-slider");
        g_signal_connect(row.pControl, "value-changed", G_CALLBACK(onSliderChanged), &row);
        GtkWidget *pValue = tbxLabel("", "tbx-slider-value");
        row.pValue = GTK_LABEL(pValue);
        gtk_label_set_xalign(GTK_LABEL(pValue), 1.0f);
        gtk_widget_set_size_request(pValue, 44, -1);
        gtk_box_append(GTK_BOX(pRight), row.pControl);
        gtk_box_append(GTK_BOX(pRight), pValue);
    } else if (setting.control == EngineControl::Toggle) {
        row.pControl = gtk_switch_new();
        gtk_widget_set_valign(row.pControl, GTK_ALIGN_CENTER);
        g_signal_connect(row.pControl, "notify::active", G_CALLBACK(onToggled), &row);
        gtk_box_append(GTK_BOX(pRight), row.pControl);
    } else {
        GtkStringList *pLabels = gtk_string_list_new(nullptr);
        for (const EngineOption &option : setting.options) {
            gtk_string_list_append(pLabels, option.label.c_str());
        }
        row.pControl = gtk_drop_down_new(G_LIST_MODEL(pLabels), nullptr);
        gtk_widget_add_css_class(row.pControl, "tbx-dropdown");
        useBundledDropdownArrow(row.pControl);
        gtk_widget_set_size_request(row.pControl, 220, -1);
        g_signal_connect(row.pControl, "notify::selected", G_CALLBACK(onChoiceChanged), &row);
        gtk_box_append(GTK_BOX(pRight), row.pControl);
    }

    row.pBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(row.pBox, "tbx-setting-row");
    gtk_box_append(GTK_BOX(row.pBox), pText);
    gtk_box_append(GTK_BOX(row.pBox), pRight);
    return row.pBox;
}

GtkWidget *EnginePage::buildSections() {
    GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    rows_.reserve(engineSettings().size());
    for (const EngineSetting &setting : engineSettings()) {
        rows_.push_back(Row{this, &setting, nullptr, nullptr, nullptr, nullptr, nullptr, false});
    }

    GtkWidget *pCard = nullptr;
    std::string section;
    for (Row &row : rows_) {
        if (row.pSetting->section != section) {
            section = row.pSetting->section;
            pCard = tbxCard();
            GtkWidget *pGroup = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
            gtk_box_append(GTK_BOX(pGroup), tbxLabel(section, "tbx-caption"));
            gtk_box_append(GTK_BOX(pGroup), pCard);
            gtk_box_append(GTK_BOX(pBox), pGroup);
            sections_.push_back({section, pGroup});
        } else {
            row.pSeparator = tbxRowSeparator();
            gtk_box_append(GTK_BOX(pCard), row.pSeparator);
        }
        gtk_box_append(GTK_BOX(pCard), buildRow(row));
    }
    return pBox;
}

// GtkWidget *EnginePage::buildUnsavedBar() {
    // GtkWidget *pLabel = tbxLabel("", "tbx-unsaved-text");
    // pUnsavedLabel_ = GTK_LABEL(pLabel);
    // gtk_widget_set_hexpand(pLabel, TRUE);
    // gtk_widget_set_valign(pLabel, GTK_ALIGN_CENTER);

    // GtkWidget *pCancel = gtk_button_new_with_label(i18n::tr("Cancel"));
    // gtk_widget_add_css_class(pCancel, "tbx-btn-outline");
    // gtk_widget_add_css_class(pCancel, "tbx-btn-sm");
    // g_signal_connect(pCancel, "clicked", G_CALLBACK(onCancel), this);

    // GtkWidget *pSave = gtk_button_new_with_label(i18n::tr("Save"));
    // gtk_widget_add_css_class(pSave, "tbx-btn-primary");
    // gtk_widget_add_css_class(pSave, "tbx-btn-sm");
    // g_signal_connect(pSave, "clicked", G_CALLBACK(onSave), this);

    // pUnsavedBar_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    // gtk_widget_add_css_class(pUnsavedBar_, "tbx-unsaved-bar");
    // gtk_box_append(GTK_BOX(pUnsavedBar_), tbxDot(7, "tbx-dot-amber"));
    // gtk_box_append(GTK_BOX(pUnsavedBar_), pLabel);
    // gtk_box_append(GTK_BOX(pUnsavedBar_), pCancel);
    // gtk_box_append(GTK_BOX(pUnsavedBar_), pSave);
    // gtk_widget_set_visible(pUnsavedBar_, FALSE);
    // return pUnsavedBar_;
// }

LaunchTarget EnginePage::target() const { return active_; }

std::string EnginePage::valueOf(const EngineSetting &setting) const {
    const std::vector<FastFlag> &flags =
        active_ == LaunchTarget::Player ? saved_.player : saved_.studio;
    return engineValue(setting, flags);
}

void EnginePage::seedControls() {
    seeding_ = true;
    for (Row &row : rows_) {
        const EngineSetting &setting = *row.pSetting;
        const std::string value = valueOf(setting);
        if (setting.control == EngineControl::Slider) {
            const double number = value.empty() ? setting.max : std::atof(value.c_str());
            gtk_range_set_value(GTK_RANGE(row.pControl), number);
            setLabelText(row.pValue, std::to_string(static_cast<int>(number)) + setting.suffix);
        } else if (setting.control == EngineControl::Toggle) {
            gtk_switch_set_active(GTK_SWITCH(row.pControl), value == "on");
        } else {
            unsigned selected = 0;
            for (unsigned i = 0; i < setting.options.size(); ++i) {
                if (setting.options[i].value == value) selected = i;
            }
            gtk_drop_down_set_selected(GTK_DROP_DOWN(row.pControl), selected);
        }

        setLabelText(row.pSubtitle, setting.subtitle);
        gtk_widget_set_visible(GTK_WIDGET(row.pSubtitle), !setting.subtitle.empty());
    }
    seeding_ = false;
    // applyWash();
    // refreshUnsaved();
}

// void EnginePage::applyWash() {
    // const auto &pending = pending_[active_ == LaunchTarget::Player ? 0 : 1];
    // for (Row &row : rows_) {
        // const bool changed = pending.count(row.pSetting->key) != 0;
        // if (changed == row.washed) continue;
        // row.washed = changed;
        // if (changed) {
            // gtk_widget_add_css_class(row.pBox, "tbx-wash-unsaved");
        // } else {
            // gtk_widget_remove_css_class(row.pBox, "tbx-wash-unsaved");
        // }
    // }
// }

void EnginePage::applyFilter() {
    const std::string term = lowered(searchTerm_);
    int shown = 0;
    std::string lastVisibleSection;
    for (Row &row : rows_) {
        const EngineSetting &setting = *row.pSetting;
        const bool offered = !setting.only || *setting.only == active_;
        const bool matches = offered && (term.empty() ||
                                         lowered(setting.title).find(term) != std::string::npos ||
                                         lowered(setting.subtitle).find(term) != std::string::npos);
        gtk_widget_set_visible(row.pBox, matches);
        if (row.pSeparator != nullptr) {
            gtk_widget_set_visible(row.pSeparator, matches && setting.section == lastVisibleSection);
        }
        if (matches) {
            ++shown;
            lastVisibleSection = setting.section;
        }
    }
    for (Section &section : sections_) {
        bool any = false;
        for (const Row &row : rows_) {
            if (row.pSetting->section == section.name && gtk_widget_get_visible(row.pBox)) any = true;
        }
        gtk_widget_set_visible(section.pBox, any);
    }
    gtk_widget_set_visible(pEmpty_, shown == 0);
}

// void EnginePage::refreshUnsaved() {
    // const size_t count = pending_[0].size() + pending_[1].size();
    // gtk_widget_set_visible(pUnsavedBar_, count != 0);
    // if (count == 0) return;
    // setLabelText(pUnsavedLabel_,
                 // i18n::trn("{} unsaved change", "{} unsaved changes", static_cast<long long>(count)));
// }

void EnginePage::applySetting(const EngineSetting &setting, const std::string &value) {
    Settings updated = app_.snapshot().settings;
    std::vector<FastFlag> &flags =
        active_ == LaunchTarget::Player ? updated.fastFlags.player : updated.fastFlags.studio;
    applyEngineSetting(flags, setting, value);
    saved_ = updated.fastFlags;
    app_.updateSettings(updated);
}

void EnginePage::update(const AppSnapshot &snap) {
    auto sameFlags = [](const std::vector<FastFlag> &a, const std::vector<FastFlag> &b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].name != b[i].name || a[i].value != b[i].value) return false;
        }
        return true;
    };
    const bool same = renderedOnce_ && sameFlags(snap.settings.fastFlags.player, saved_.player) &&
                      sameFlags(snap.settings.fastFlags.studio, saved_.studio);
    if (same) return;
    renderedOnce_ = true;
    saved_ = snap.settings.fastFlags;
    seedControls();
    applyFilter();
}

void EnginePage::onTargetToggled(GtkToggleButton *pButton, gpointer data) {
    auto *pSelf = static_cast<EnginePage *>(data);
    pSelf->active_ = gtk_toggle_button_get_active(pButton) ? LaunchTarget::Player : LaunchTarget::Studio;
    pSelf->seedControls();
    pSelf->applyFilter();
}

void EnginePage::onSearchChanged(GtkEditable *pEntry, gpointer data) {
    auto *pSelf = static_cast<EnginePage *>(data);
    pSelf->searchTerm_ = gtk_editable_get_text(pEntry);
    pSelf->applyFilter();
}

void EnginePage::onChoiceChanged(GObject *pDropdown, GParamSpec *, gpointer data) {
    auto *pRow = static_cast<Row *>(data);
    if (pRow->pOwner->seeding_) return;
    const unsigned selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(pDropdown));
    if (selected >= pRow->pSetting->options.size()) return;
    pRow->pOwner->applySetting(*pRow->pSetting, pRow->pSetting->options[selected].value);
}

void EnginePage::onToggled(GObject *pSwitch, GParamSpec *, gpointer data) {
    auto *pRow = static_cast<Row *>(data);
    if (pRow->pOwner->seeding_) return;
    pRow->pOwner->applySetting(*pRow->pSetting,
                               gtk_switch_get_active(GTK_SWITCH(pSwitch)) ? "on" : std::string());
}

void EnginePage::onSliderChanged(GtkRange *pRange, gpointer data) {
    auto *pRow = static_cast<Row *>(data);
    const int number = static_cast<int>(gtk_range_get_value(pRange) + 0.5);
    setLabelText(pRow->pValue, std::to_string(number) + pRow->pSetting->suffix);
    if (pRow->pOwner->seeding_) return;
    if (pRow->timer != 0) g_source_remove(pRow->timer);
    pRow->timer = g_timeout_add(400, onSliderSettled, pRow);
}

gboolean EnginePage::onSliderSettled(gpointer data) {
    auto *pRow = static_cast<Row *>(data);
    EnginePage &self = *pRow->pOwner;
    pRow->timer = 0;
    const int number = static_cast<int>(gtk_range_get_value(GTK_RANGE(pRow->pControl)) + 0.5);
    const bool automatic = number == pRow->pSetting->max;
    self.applySetting(*pRow->pSetting, automatic ? std::string() : std::to_string(number));
    return G_SOURCE_REMOVE;
}

// void EnginePage::onSave(GtkButton *, gpointer data) {
    // auto *pSelf = static_cast<EnginePage *>(data);
    // Settings updated = pSelf->app_.snapshot().settings;
    // for (int half = 0; half < 2; ++half) {
        // std::vector<FastFlag> &flags = half == 0 ? updated.fastFlags.player : updated.fastFlags.studio;
        // for (const auto &entry : pSelf->pending_[half]) {
            // for (const EngineSetting &setting : engineSettings()) {
                // if (setting.key == entry.first) applyEngineSetting(flags, setting, entry.second);
            // }
        // }
        // pSelf->pending_[half].clear();
    // }
    // pSelf->saved_ = updated.fastFlags;
    // pSelf->app_.updateSettings(updated);
    // pSelf->seedControls();
// }

// void EnginePage::onCancel(GtkButton *, gpointer data) {
    // auto *pSelf = static_cast<EnginePage *>(data);
    // pSelf->pending_[0].clear();
    // pSelf->pending_[1].clear();
    // pSelf->seedControls();
// }

} // namespace tuxblox
