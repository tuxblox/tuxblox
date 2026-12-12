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

#include <cstddef>
#include <string>
#include <vector>

namespace tuxblox {

class HomePage : public Page {
public:
    HomePage(App &app, std::string installDir);
    GtkWidget *widget() const override;
    void update(const AppSnapshot &snap) override;

private:
    struct Card {
        LaunchTarget target;
        GtkLabel *pState = nullptr;
        GtkLabel *pVersion = nullptr;
        GtkButton *pButton = nullptr;
        GtkLabel *pButtonLabel = nullptr;
        GtkWidget *pButtonIcon = nullptr;
        GtkWidget *pMenu = nullptr;
        std::string appliedLaunchLabel;
        bool appliedStops = false;
        bool appliedInstalled = false;
        bool appliedDisabled = false;
        bool applied = false;
    };

    struct PanelRow {
        GtkLabel *pPresence = nullptr;
        GtkLabel *pUptime = nullptr;
        GtkLabel *pMemory = nullptr;
        GtkLabel *pCpu = nullptr;
    };

    GtkWidget *buildCard(Card &card, const char *pTitle);
    GtkWidget *buildCardMenu(Card &card);
    GtkWidget *menuItem(Card &card, const char *pLabel, GCallback onClicked);
    void setCard(Card &card, bool installed, int sessions, bool stopping, bool launchPending,
                 const std::string &version, bool busy);
    GtkWidget *buildPanel();
    void setPanel(const AppSnapshot &snap);
    void setUpdateState(const std::string &text, const std::string &styleClass);
    static void onLaunchClicked(GtkButton *pButton, gpointer data);
    static void onReinstallClicked(GtkButton *pButton, gpointer data);
    static void onUninstallClicked(GtkButton *pButton, gpointer data);
    static void onShowClicked(GtkButton *pButton, gpointer data);
    static void onStopRowClicked(GtkButton *pButton, gpointer data);
    static void onOpenSessionsClicked(GtkButton *pButton, gpointer data);
    static gboolean onLaunchCooldownOver(gpointer data);
    void beginLaunchCooldown(const Card &card);

    App &app_;
    GtkWidget *pRoot_ = nullptr;
    GtkLabel *pTitle_ = nullptr;
    GtkWidget *pCards_ = nullptr;
    GtkWidget *pPanel_ = nullptr;
    GtkWidget *pPanelRows_ = nullptr;
    GtkLabel *pPanelTitle_ = nullptr;
    GtkSizeGroup *pStatWidths_ = nullptr;
    std::vector<PanelRow> panelRows_;
    std::vector<int> sessionShape_;
    GtkWidget *pUpdateStatus_ = nullptr;
    GtkWidget *pUpdateBar_ = nullptr;
    GtkWidget *pInstallBox_ = nullptr;
    GtkWidget *pInstallBar_ = nullptr;
    GtkLabel *pInstallLabel_ = nullptr;
    GtkWidget *pInstallError_ = nullptr;
    GtkWidget *pError_ = nullptr;
    GtkLabel *pUpdateState_ = nullptr;
    GtkWidget *pUpdateStateSep_ = nullptr;
    std::string updateStateClass_;
    Card player_{LaunchTarget::Player};
    Card studio_{LaunchTarget::Studio};
};

} // namespace tuxblox
