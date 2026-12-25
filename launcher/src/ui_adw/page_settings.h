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
#include "page.h"
#include "settings.h"
#include "system_info.h"

#include <memory>
#include <string>
#include <vector>

// third Parties
#include <adwaita.h>

namespace tuxblox {

class SettingsPage : public Page {
public:
    explicit SettingsPage(App &app);
    GtkWidget *widget() const override;
    void update(const AppSnapshot &snap) override;

private:
    struct Toggle {
        SettingsPage *pOwner = nullptr;
        bool Settings::*pField = nullptr;
        GtkWidget *pSwitch = nullptr;
    };

    struct Card {
        GtkWidget *pBox = nullptr;
        bool any = false;
    };

    struct EnvRow {
        SettingsPage *pOwner = nullptr;
        GtkWidget *pRow = nullptr;
        GtkWidget *pEntry = nullptr;
    };

    GtkWidget *buildSections();
    // GtkWidget *buildUnsavedBar();
    GtkWidget *section(const char *pCaption, GtkWidget *pTrailing, Card &card, const char *pCaptionClass = nullptr);
    void addRow(Card &card, GtkWidget *pRow);
    GtkWidget *settingRow(const std::string &title, const std::string &subtitle, GtkWidget *pControl);
    GtkWidget *toggleRow(Card &card, const char *pTitle, const char *pSubtitle, bool Settings::*pField);
    GtkWidget *dropdown(const std::vector<std::string> &labels, GCallback onChanged);
    GtkWidget *actionRow(Card &card, const char *pTitle, const char *pSubtitle, const char *pButton,
                         const char *pButtonClass, GCallback onClicked, GtkButton **ppButton);

    void buildLauncher();
    void buildEnvironment();
    void buildPrivacy();
    void buildAdvanced();
    void buildDangerZone();

    void addEnvironmentRow(const std::string &pair);
    void seedEnvironmentRows(const std::string &envVars);
    std::string environmentText() const;

    void seed(const Settings &settings);
    void commit();
    // void refreshUnsaved();
    // int unsavedCount(const Settings &saved);

    static void onToggled(GObject *pSwitch, GParamSpec *, gpointer data);
    static void onChoiceChanged(GObject *pControl, GParamSpec *, gpointer data);
    static void onEnvironmentChanged(GtkEditable *, gpointer data);
    static gboolean onEnvironmentSettled(gpointer data);
    static void onEnvironmentAdd(GtkButton *pButton, gpointer data);
    static void onEnvironmentRemove(GtkButton *pButton, gpointer data);
    static void onDiscordExpand(GtkButton *pButton, gpointer data);
    // static void onSave(GtkButton *, gpointer data);
    // static void onCancel(GtkButton *, gpointer data);
    static void onRegistryEditor(GtkButton *pButton, gpointer data);
    static void onCopyMcpPath(GtkButton *pButton, gpointer data);
    static void onClearCache(GtkButton *pButton, gpointer data);
    static void onTerminate(GtkButton *pButton, gpointer data);
    static gboolean onTerminateReset(gpointer data);
    static void onWipe(GtkButton *pButton, gpointer data);
    static void onUninstallRoblox(GtkButton *pButton, gpointer data);
    static void onUninstall(GtkButton *pButton, gpointer data);

    App &app_;
    Settings pending_;
    GtkWidget *pRoot_ = nullptr;
    GtkWidget *pSections_ = nullptr;
    std::vector<std::unique_ptr<Toggle>> toggles_;
    std::vector<GpuDevice> gpus_;
    std::vector<std::string> languageTags_;

    GtkWidget *pTheme_ = nullptr;
    GtkWidget *pLanguage_ = nullptr;
    GtkWidget *pChannel_ = nullptr;
    GtkWidget *pGpu_ = nullptr;
    GtkWidget *pDirectx_ = nullptr;
    GtkWidget *pEnvironment_ = nullptr;
    GtkWidget *pDiscordNested_ = nullptr;
    GtkWidget *pDiscordChevron_ = nullptr;
    std::vector<std::unique_ptr<EnvRow>> envRows_;
    guint envTimer_ = 0;

    GtkLabel *pCacheSize_ = nullptr;
    GtkWidget *pClearCache_ = nullptr;
    bool askedCacheSize_ = false;

    // GtkWidget *pUnsavedBar_ = nullptr;
    // GtkLabel *pUnsavedLabel_ = nullptr;
    GtkButton *pTerminate_ = nullptr;
    bool terminateAwaited_ = false;
    GtkButton *pWipe_ = nullptr;
    GtkButton *pUninstallRoblox_ = nullptr;
    GtkWidget *pUninstallRobloxError_ = nullptr;
    GtkWidget *pWipeError_ = nullptr;
    GtkButton *pUninstall_ = nullptr;
    GtkWidget *pUninstallError_ = nullptr;
    bool seeded_ = false;
    bool seeding_ = false;
};

} // namespace tuxblox
