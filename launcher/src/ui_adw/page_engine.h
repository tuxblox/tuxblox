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
#include "engine_settings.h"
#include "page.h"

#include <map>
#include <string>
#include <vector>

// Third Parties
#include <adwaita.h>

namespace tuxblox {

class EnginePage : public Page {
public:
    explicit EnginePage(App &app);
    GtkWidget *widget() const override;
    void update(const AppSnapshot &snap) override;

private:
    struct Row {
        EnginePage *pOwner = nullptr;
        const EngineSetting *pSetting = nullptr;
        GtkWidget *pBox = nullptr;
        GtkWidget *pControl = nullptr;
        GtkLabel *pValue = nullptr;
        GtkLabel *pSubtitle = nullptr;
        GtkWidget *pSeparator = nullptr;
        bool washed = false;
        guint timer = 0;
    };

    struct Section {
        std::string name;
        GtkWidget *pBox = nullptr;
    };

    GtkWidget *buildToolbar();
    GtkWidget *buildSections();
    GtkWidget *buildRow(Row &row);
    // GtkWidget *buildUnsavedBar();
    LaunchTarget target() const;
    std::string valueOf(const EngineSetting &setting) const;
    void seedControls();
    // void applyWash();
    void applyFilter();
    // void refreshUnsaved();
    void applySetting(const EngineSetting &setting, const std::string &value);

    static void onTargetToggled(GtkToggleButton *pButton, gpointer data);
    static void onSearchChanged(GtkEditable *pEntry, gpointer data);
    static void onChoiceChanged(GObject *pDropdown, GParamSpec *pSpec, gpointer data);
    static void onToggled(GObject *pSwitch, GParamSpec *pSpec, gpointer data);
    static void onSliderChanged(GtkRange *pRange, gpointer data);
    static gboolean onSliderSettled(gpointer data);
    // static void onSave(GtkButton *pButton, gpointer data);
    // static void onCancel(GtkButton *pButton, gpointer data);

    App &app_;
    GtkWidget *pRoot_ = nullptr;
    GtkWidget *pPlayerToggle_ = nullptr;
    GtkWidget *pStudioToggle_ = nullptr;
    GtkWidget *pSearch_ = nullptr;
    // GtkWidget *pUnsavedBar_ = nullptr;
    // GtkLabel *pUnsavedLabel_ = nullptr;
    GtkWidget *pEmpty_ = nullptr;
    LaunchTarget active_ = LaunchTarget::Player;
    std::string searchTerm_;
    std::vector<Row> rows_;
    std::vector<Section> sections_;
    // std::map<std::string, std::string> pending_[2];
    FastFlagSet saved_;
    bool seeding_ = false;
    bool renderedOnce_ = false;
};

} // namespace tuxblox
