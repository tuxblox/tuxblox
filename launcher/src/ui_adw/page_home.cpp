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

#include "page_home.h"

#include "flag_startup.h"
#include "asset_chevron_down.h"
#include "asset_download.h"
#include "asset_play.h"
#include "asset_roblox_player.h"
#include "asset_roblox_studio.h"
#include "asset_stop.h"
#include "home_card_state.h"
#include "i18n.h"
#include "session_facts.h"
#include "install_identity.h"
#include "release_stamp.h"
#include "release_file.h"
#include "packaged_form.h"
#include "version.h"
#include "widgets.h"

#include <ctime>

// third Parties
#include <adwaita.h>

namespace tuxblox {

namespace {

GtkWidget *iconButton(const unsigned char *pPng, size_t length, const char *pStyleClass) {
    GtkWidget *pButton = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(pButton), iconImage(pPng, length, 14));
    gtk_widget_add_css_class(pButton, pStyleClass);
    gtk_widget_add_css_class(pButton, "tbx-icon-button");
    gtk_widget_set_valign(pButton, GTK_ALIGN_CENTER);
    return pButton;
}

GtkWidget *statColumn(const std::string &caption, GtkLabel *&pValueOut) {
    GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append(GTK_BOX(pBox), tbxLabel(caption, "tbx-stat-label"));
    GtkWidget *pValue = tbxLabel("", "tbx-value");
    pValueOut = GTK_LABEL(pValue);
    gtk_box_append(GTK_BOX(pBox), pValue);
    return pBox;
}

void closeMenu(GtkWidget *pItem) {
    GtkWidget *pPopover = gtk_widget_get_ancestor(pItem, GTK_TYPE_POPOVER);
    if (pPopover != nullptr) gtk_popover_popdown(GTK_POPOVER(pPopover));
}

std::string activeVersionOf(const AppSnapshot &snap, LaunchTarget target) {
    const AppVersions &versions = target == LaunchTarget::Player ? snap.versions.player : snap.versions.studio;
    for (const InstalledVersion &installed : versions.installed) {
        if (installed.hash != versions.activeHash) continue;
        return installed.versionString.empty() ? installed.hash : installed.versionString;
    }
    return versions.activeHash;
}

} // namespace

HomePage::HomePage(App &app, std::string) : app_(app) {
    GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(pBox, "tbx-page");
    gtk_widget_set_margin_start(pBox, 24);
    gtk_widget_set_margin_end(pBox, 24);
    gtk_widget_set_margin_top(pBox, 20);
    gtk_widget_set_margin_bottom(pBox, 16);

    GtkWidget *pTitle = tbxLabel("", "title-1");
    pTitle_ = GTK_LABEL(pTitle);
    gtk_widget_set_visible(pTitle, FALSE);
    gtk_box_append(GTK_BOX(pBox), pTitle);

    pCards_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(pCards_), TRUE);
    gtk_widget_set_vexpand(pCards_, FALSE);
    gtk_box_append(GTK_BOX(pCards_), buildCard(player_, "Roblox Player"));
    gtk_box_append(GTK_BOX(pCards_), buildCard(studio_, "Roblox Studio"));
    gtk_box_append(GTK_BOX(pBox), pCards_);

    pInstallLabel_ = GTK_LABEL(tbxLabel("", "tbx-row-subtitle"));
    pInstallBar_ = gtk_progress_bar_new();
    pInstallBox_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(pInstallBox_, 14);
    gtk_box_append(GTK_BOX(pInstallBox_), GTK_WIDGET(pInstallLabel_));
    gtk_box_append(GTK_BOX(pInstallBox_), pInstallBar_);
    gtk_widget_set_visible(pInstallBox_, FALSE);
    gtk_box_append(GTK_BOX(pBox), pInstallBox_);

    pInstallError_ = errorLabel();
    gtk_widget_set_margin_top(pInstallError_, 10);
    gtk_box_append(GTK_BOX(pBox), pInstallError_);

    pPanel_ = buildPanel();
    gtk_widget_set_margin_top(pPanel_, 15);
    gtk_box_append(GTK_BOX(pBox), pPanel_);

    pUpdateStatus_ = tbxLabel("", "heading");
    gtk_widget_set_margin_top(pUpdateStatus_, 18);
    gtk_widget_set_visible(pUpdateStatus_, FALSE);
    gtk_box_append(GTK_BOX(pBox), pUpdateStatus_);

    pUpdateBar_ = gtk_progress_bar_new();
    gtk_widget_set_margin_top(pUpdateBar_, 10);
    gtk_widget_set_visible(pUpdateBar_, FALSE);
    gtk_box_append(GTK_BOX(pBox), pUpdateBar_);

    pError_ = errorLabel();
    gtk_widget_set_margin_top(pError_, 12);
    gtk_box_append(GTK_BOX(pBox), pError_);

    GtkWidget *pSpacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(pSpacer, TRUE);
    gtk_box_append(GTK_BOX(pBox), pSpacer);

    const InstallIdentity identity =
        installIdentity(releaseChannel().empty() ? "" : releaseVersion(), releaseChannel(), kTuxBloxVersion);

    GtkWidget *pStrip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    const std::string name = identity.isRelease ? "TuxBlox " + identity.version
                                                : i18n::trf("Launcher {0}", {identity.version});
    gtk_box_append(GTK_BOX(pStrip), tbxLabel(name, "tbx-footer"));
    if (!identity.channel.empty()) {
        gtk_box_append(GTK_BOX(pStrip), tbxLabel("\xC2\xB7", "tbx-footer"));
        gtk_box_append(GTK_BOX(pStrip), tbxLabel(identity.channel, "tbx-footer"));
    }
    pUpdateStateSep_ = tbxLabel("\xC2\xB7", "tbx-footer");
    gtk_box_append(GTK_BOX(pStrip), pUpdateStateSep_);
    GtkWidget *pState = tbxLabel("", "tbx-footer");
    pUpdateState_ = GTK_LABEL(pState);
    gtk_box_append(GTK_BOX(pStrip), pState);
    gtk_box_append(GTK_BOX(pBox), pStrip);

    pRoot_ = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pRoot_), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pRoot_), pBox);
    gtk_widget_add_css_class(pRoot_, "tbx-page");
}

GtkWidget *HomePage::widget() const {
    return pRoot_;
}

GtkWidget *HomePage::buildCard(Card &card, const char *pTitle) {
    GtkWidget *pState = tbxLabel("", "tbx-row-subtitle");
    gtk_label_set_ellipsize(GTK_LABEL(pState), PANGO_ELLIPSIZE_END);
    card.pState = GTK_LABEL(pState);

    GtkWidget *pVersion = tbxLabel("", "tbx-stat-label");
    gtk_label_set_ellipsize(GTK_LABEL(pVersion), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(pVersion), 0.0f);
    gtk_widget_set_visible(pVersion, FALSE);
    card.pVersion = GTK_LABEL(pVersion);

    GtkWidget *pText = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(pText, TRUE);
    gtk_widget_set_valign(pText, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(pText), tbxLabel(pTitle, "tbx-card-title"));
    gtk_box_append(GTK_BOX(pText), pState);
    gtk_box_append(GTK_BOX(pText), pVersion);

    const bool player = card.target == LaunchTarget::Player;
    GtkWidget *pTile = iconImage(player ? kAssetRobloxPlayer : kAssetRobloxStudio,
                                 player ? kAssetRobloxPlayerLen : kAssetRobloxStudioLen, 30);
    gtk_widget_set_halign(pTile, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(pTile, GTK_ALIGN_CENTER);

    GtkWidget *pButtonIcon = iconImage(kAssetDownload, kAssetDownloadLen, 14);
    GtkWidget *pButtonLabel = gtk_label_new(i18n::tr("Install & Launch"));
    gtk_label_set_ellipsize(GTK_LABEL(pButtonLabel), PANGO_ELLIPSIZE_END);
    card.pButtonIcon = pButtonIcon;
    card.pButtonLabel = GTK_LABEL(pButtonLabel);
    GtkWidget *pButtonContent = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    gtk_widget_set_halign(pButtonContent, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(pButtonContent), pButtonIcon);
    gtk_box_append(GTK_BOX(pButtonContent), pButtonLabel);
    GtkWidget *pButton = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(pButton), pButtonContent);
    gtk_widget_add_css_class(pButton, "tbx-btn-lg");
    gtk_widget_set_valign(pButton, GTK_ALIGN_CENTER);
    card.pButton = GTK_BUTTON(pButton);
    g_object_set_data(G_OBJECT(pButton), "tuxblox-target", GINT_TO_POINTER(static_cast<int>(card.target)));
    g_signal_connect(pButton, "clicked", G_CALLBACK(onLaunchClicked), this);

    card.pMenu = buildCardMenu(card);

    GtkWidget *pInner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_start(pInner, 16);
    gtk_widget_set_margin_end(pInner, 12);
    gtk_widget_set_margin_top(pInner, 12);
    gtk_widget_set_margin_bottom(pInner, 12);
    gtk_box_append(GTK_BOX(pInner), pTile);
    gtk_box_append(GTK_BOX(pInner), pText);
    gtk_box_append(GTK_BOX(pInner), pButton);
    gtk_box_append(GTK_BOX(pInner), card.pMenu);

    GtkWidget *pCard = tbxCard();
    gtk_box_append(GTK_BOX(pCard), pInner);
    return pCard;
}

GtkWidget *HomePage::menuItem(Card &card, const char *pLabel, GCallback onClicked) {
    GtkWidget *pItem = gtk_button_new_with_label(pLabel);
    gtk_widget_add_css_class(pItem, "flat");
    gtk_widget_set_halign(gtk_button_get_child(GTK_BUTTON(pItem)), GTK_ALIGN_START);
    g_object_set_data(G_OBJECT(pItem), "tuxblox-card", &card);
    g_signal_connect(pItem, "clicked", onClicked, this);
    return pItem;
}

GtkWidget *HomePage::buildCardMenu(Card &card) {
    GtkWidget *pList = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append(GTK_BOX(pList), menuItem(card, i18n::tr("Reinstall"), G_CALLBACK(onReinstallClicked)));
    gtk_box_append(GTK_BOX(pList), menuItem(card, i18n::tr("Uninstall"), G_CALLBACK(onUninstallClicked)));

    GtkWidget *pPopover = gtk_popover_new();
    gtk_popover_set_child(GTK_POPOVER(pPopover), pList);

    GtkWidget *pButton = gtk_menu_button_new();
    gtk_menu_button_set_child(GTK_MENU_BUTTON(pButton), iconImage(kAssetChevronDown, kAssetChevronDownLen, 12));
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(pButton), pPopover);
    gtk_widget_add_css_class(pButton, "flat");
    gtk_widget_add_css_class(pButton, "tbx-icon-button");
    gtk_widget_set_valign(pButton, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(pButton, i18n::tr("Download this client again, or remove it"));
    return pButton;
}

GtkWidget *HomePage::buildPanel() {
    GtkWidget *pTitle = tbxLabel("", "tbx-title");
    pPanelTitle_ = GTK_LABEL(pTitle);
    gtk_widget_set_hexpand(pTitle, TRUE);

    GtkWidget *pOpen = gtk_button_new_with_label(i18n::tr("Open Sessions"));
    gtk_widget_add_css_class(pOpen, "flat");
    gtk_widget_add_css_class(pOpen, "tbx-link");
    gtk_widget_add_css_class(pOpen, "tbx-btn-sm");
    gtk_widget_set_valign(pOpen, GTK_ALIGN_CENTER);
    g_signal_connect(pOpen, "clicked", G_CALLBACK(onOpenSessionsClicked), this);

    GtkWidget *pHead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    gtk_widget_add_css_class(pHead, "tbx-panel-head");
    gtk_box_append(GTK_BOX(pHead), tbxDot(8, "tbx-dot-green"));
    gtk_box_append(GTK_BOX(pHead), pTitle);
    gtk_box_append(GTK_BOX(pHead), pOpen);

    pPanelRows_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    pStatWidths_ = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);

    GtkWidget *pCard = tbxCard();
    gtk_box_append(GTK_BOX(pCard), pHead);
    gtk_box_append(GTK_BOX(pCard), pPanelRows_);
    return pCard;
}

void HomePage::setPanel(const AppSnapshot &snap) {
    const std::vector<Session> &sessions = snap.sessionList;
    std::vector<int> shape;
    for (const Session &session : sessions) {
        if (session.running) shape.push_back(session.pid);
    }
    gtk_widget_set_visible(pPanel_, !shape.empty());
    setLabelText(pPanelTitle_, i18n::trn("{} session running", "{} sessions running",
                                         static_cast<long long>(shape.size())));

    if (shape != sessionShape_) {
        for (GtkWidget *pChild = gtk_widget_get_first_child(pPanelRows_); pChild != nullptr;
             pChild = gtk_widget_get_first_child(pPanelRows_)) {
            gtk_box_remove(GTK_BOX(pPanelRows_), pChild);
        }
        panelRows_.clear();

        bool first = true;
        for (const Session &session : sessions) {
            if (!session.running) continue;
            if (!first) gtk_box_append(GTK_BOX(pPanelRows_), tbxRowSeparator());
            first = false;

            const bool player = session.target == LaunchTarget::Player;
            GtkWidget *pTile = iconImage(player ? kAssetRobloxPlayer : kAssetRobloxStudio,
                                         player ? kAssetRobloxPlayerLen : kAssetRobloxStudioLen, 26);
            gtk_widget_set_valign(pTile, GTK_ALIGN_CENTER);
            gtk_widget_set_halign(pTile, GTK_ALIGN_START);

            PanelRow row;
            GtkWidget *pPresence = tbxLabel("", "tbx-row-subtitle");
            gtk_label_set_ellipsize(GTK_LABEL(pPresence), PANGO_ELLIPSIZE_END);
            row.pPresence = GTK_LABEL(pPresence);
            GtkWidget *pName = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
            gtk_widget_set_hexpand(pName, TRUE);
            gtk_widget_set_valign(pName, GTK_ALIGN_CENTER);
            gtk_box_append(GTK_BOX(pName), tbxLabel(player ? "Roblox Player" : "Roblox Studio", "tbx-title"));
            gtk_box_append(GTK_BOX(pName), pPresence);

            GtkWidget *pStats = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 26);
            gtk_widget_set_valign(pStats, GTK_ALIGN_CENTER);
            GtkWidget *pUptime = statColumn(i18n::tr("Uptime"), row.pUptime);
            GtkWidget *pMemory = statColumn(i18n::tr("Memory"), row.pMemory);
            GtkWidget *pCpu = statColumn(i18n::tr("CPU"), row.pCpu);
            for (GtkWidget *pColumn : {pUptime, pMemory, pCpu}) {
                gtk_widget_set_size_request(pColumn, 104, -1);
                gtk_size_group_add_widget(pStatWidths_, pColumn);
            }
            gtk_box_append(GTK_BOX(pStats), pUptime);
            gtk_box_append(GTK_BOX(pStats), pMemory);
            gtk_box_append(GTK_BOX(pStats), pCpu);

            GtkWidget *pShow = gtk_button_new_with_label(i18n::tr("Show"));
            gtk_widget_add_css_class(pShow, "tbx-btn-light");
            gtk_widget_add_css_class(pShow, "tbx-btn-sm");
            gtk_widget_set_valign(pShow, GTK_ALIGN_CENTER);
            gtk_widget_set_tooltip_text(pShow, i18n::tr("Show this session and its log"));
            g_object_set_data(G_OBJECT(pShow), "tuxblox-pid", GINT_TO_POINTER(session.pid));
            g_signal_connect(pShow, "clicked", G_CALLBACK(onShowClicked), this);

            GtkWidget *pStop = iconButton(kAssetStop, kAssetStopLen, "tbx-btn-danger");
            gtk_widget_set_tooltip_text(pStop, i18n::tr("Stop this session"));
            g_object_set_data(G_OBJECT(pStop), "tuxblox-pid", GINT_TO_POINTER(session.pid));
            g_signal_connect(pStop, "clicked", G_CALLBACK(onStopRowClicked), this);

            GtkWidget *pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
            gtk_widget_add_css_class(pRow, "tbx-row");
            gtk_widget_set_margin_start(pRow, 16);
            gtk_widget_set_margin_end(pRow, 14);
            gtk_widget_set_margin_top(pRow, 7);
            gtk_widget_set_margin_bottom(pRow, 7);
            gtk_box_append(GTK_BOX(pRow), pTile);
            gtk_box_append(GTK_BOX(pRow), pName);
            gtk_box_append(GTK_BOX(pRow), pStats);
            gtk_box_append(GTK_BOX(pRow), pShow);
            gtk_box_append(GTK_BOX(pRow), pStop);
            gtk_box_append(GTK_BOX(pPanelRows_), pRow);
            panelRows_.push_back(row);
        }
        sessionShape_ = shape;
    }

    const std::time_t now = std::time(nullptr);
    size_t index = 0;
    for (const Session &session : sessions) {
        if (index >= panelRows_.size()) break;
        if (!session.running) continue;
        const PanelRow &row = panelRows_[index];
        setLabelText(row.pPresence, activeVersionOf(snap, session.target));
        setLabelText(row.pUptime, formatUptime(static_cast<long>(now - session.startedAt)));
        setLabelText(row.pMemory, session.residentBytes > 0 ? formatBytes(session.residentBytes) : "--");
        setLabelText(row.pCpu, session.cpuPercent ? std::to_string(static_cast<int>(*session.cpuPercent + 0.5)) + "%"
                                                  : "--");
        ++index;
    }
}

void HomePage::onLaunchClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<HomePage *>(data);
    const int target = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pButton), "tuxblox-target"));
    const Card &card = static_cast<LaunchTarget>(target) == LaunchTarget::Player ? pSelf->player_
                                                                                 : pSelf->studio_;
    if (card.appliedStops) {
        pSelf->app_.requestStopSessions(static_cast<LaunchTarget>(target));
        return;
    }
    pSelf->beginLaunchCooldown(card);
    pSelf->app_.requestLaunch(static_cast<LaunchTarget>(target));
    pSelf->app_.setActiveTab(Tab::Sessions);
}

void HomePage::onReinstallClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<HomePage *>(data);
    auto *pCard = static_cast<Card *>(g_object_get_data(G_OBJECT(pButton), "tuxblox-card"));
    closeMenu(GTK_WIDGET(pButton));
    pSelf->app_.requestInstallVersion(pCard->target, VersionSelectMode::Latest, "live");
}

void HomePage::onUninstallClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<HomePage *>(data);
    auto *pCard = static_cast<Card *>(g_object_get_data(G_OBJECT(pButton), "tuxblox-card"));
    const LaunchTarget target = pCard->target;
    GtkWidget *pParent = GTK_WIDGET(pCard->pButton);
    closeMenu(GTK_WIDGET(pButton));
    const std::string name = target == LaunchTarget::Player ? "Roblox Player" : "Roblox Studio";
    confirmDestructive(
        pParent, i18n::trf("Remove {0}?", {name}),
        i18n::tr("The client's files are deleted. Launching installs it again."),
        i18n::tr("Uninstall"), [pSelf, target]() {
            const AppSnapshot snap = pSelf->app_.snapshot();
            const AppVersions &versions =
                target == LaunchTarget::Player ? snap.versions.player : snap.versions.studio;
            for (const InstalledVersion &installed : versions.installed) {
                pSelf->app_.requestDeleteVersion(target, installed.hash);
            }
        });
}

void HomePage::onShowClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<HomePage *>(data);
    pSelf->app_.showSession(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pButton), "tuxblox-pid")));
}

void HomePage::onStopRowClicked(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<HomePage *>(data);
    pSelf->app_.requestStopSession(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pButton), "tuxblox-pid")));
}

void HomePage::onOpenSessionsClicked(GtkButton *, gpointer data) {
    static_cast<HomePage *>(data)->app_.setActiveTab(Tab::Sessions);
}

void HomePage::beginLaunchCooldown(const Card &card) {
    gtk_widget_set_sensitive(GTK_WIDGET(card.pButton), FALSE);
    g_timeout_add(2500, onLaunchCooldownOver, this);
}

gboolean HomePage::onLaunchCooldownOver(gpointer data) {
    auto *pSelf = static_cast<HomePage *>(data);
    // not unconditionally sensitive: a gated Player button must stay off.
    gtk_widget_set_sensitive(GTK_WIDGET(pSelf->player_.pButton), !pSelf->player_.appliedDisabled);
    gtk_widget_set_sensitive(GTK_WIDGET(pSelf->studio_.pButton), !pSelf->studio_.appliedDisabled);
    return G_SOURCE_REMOVE;
}

void HomePage::setCard(Card &card, bool installed, int sessions, bool stopping, bool launchPending,
                       const std::string &version, bool busy) {
    const bool player = card.target == LaunchTarget::Player;
    std::string state;
    if (!installed) {
        state = i18n::tr("Not installed");
    } else if (sessions > 0) {
        state = player ? i18n::tr("Running")
                       : i18n::trn("{} instance open", "{} instances open", sessions);
    } else {
        state = i18n::tr("Not running");
    }
    setLabelText(card.pState, state);
    setLabelText(card.pVersion, version);
    gtk_widget_set_visible(GTK_WIDGET(card.pVersion), installed && !version.empty());
    gtk_widget_set_visible(card.pMenu, installed);
    gtk_widget_set_sensitive(card.pMenu, !busy);
    const bool green = installed && sessions > 0 && player;
    if (green) {
        gtk_widget_add_css_class(GTK_WIDGET(card.pState), "tbx-running");
    } else {
        gtk_widget_remove_css_class(GTK_WIDGET(card.pState), "tbx-running");
    }

    const CardState cardStateNow = cardState(card.target, installed, sessions, stopping, launchPending);

    if (card.applied && card.appliedInstalled == installed &&
        card.appliedLaunchLabel == cardStateNow.launchLabel && card.appliedStops == cardStateNow.launchStops &&
        card.appliedDisabled == cardStateNow.launchDisabled) {
        return;
    }
    card.appliedInstalled = installed;
    card.appliedLaunchLabel = cardStateNow.launchLabel;
    card.appliedStops = cardStateNow.launchStops;
    card.appliedDisabled = cardStateNow.launchDisabled;
    card.applied = true;

    setLabelText(card.pButtonLabel, cardStateNow.launchLabel);
    const unsigned char *pIconData = kAssetDownload;
    size_t iconLength = kAssetDownloadLen;
    if (cardStateNow.launchStops) {
        pIconData = kAssetStop;
        iconLength = kAssetStopLen;
    } else if (installed) {
        pIconData = kAssetPlay;
        iconLength = kAssetPlayLen;
    }
    GdkPaintable *pIcon = symbolicIcon(pIconData, iconLength, 14);
    gtk_image_set_from_paintable(GTK_IMAGE(card.pButtonIcon), pIcon);
    g_object_unref(pIcon);

    gtk_widget_remove_css_class(GTK_WIDGET(card.pButton), "tbx-btn-primary");
    gtk_widget_remove_css_class(GTK_WIDGET(card.pButton), "tbx-btn-outline");
    gtk_widget_remove_css_class(GTK_WIDGET(card.pButton), "tbx-btn-danger");
    const char *pClass = "tbx-btn-outline";
    if (cardStateNow.launchStops) {
        pClass = "tbx-btn-danger";
    } else if (installed) {
        pClass = "tbx-btn-primary";
    }
    gtk_widget_add_css_class(GTK_WIDGET(card.pButton), pClass);
    gtk_widget_set_sensitive(GTK_WIDGET(card.pButton),
                             !(cardStateNow.launchStops && stopping) && !cardStateNow.launchDisabled);
}

void HomePage::setUpdateState(const std::string &text, const std::string &styleClass) {
    setLabelText(pUpdateState_, text);
    gtk_widget_set_visible(pUpdateStateSep_, !text.empty());
    if (styleClass == updateStateClass_) return;
    if (!updateStateClass_.empty()) gtk_widget_remove_css_class(GTK_WIDGET(pUpdateState_), updateStateClass_.c_str());
    gtk_widget_add_css_class(GTK_WIDGET(pUpdateState_), styleClass.c_str());
    updateStateClass_ = styleClass;
}

void HomePage::update(const AppSnapshot &snap) {
    const bool playerPending = snap.launchPending && snap.launchPendingTarget == LaunchTarget::Player;
    const bool studioPending = snap.launchPending && snap.launchPendingTarget == LaunchTarget::Studio;
    const bool installing = snap.versionInstall.phase != VersionInstallPhase::Idle &&
                            snap.versionInstall.phase != VersionInstallPhase::Done &&
                            snap.versionInstall.phase != VersionInstallPhase::Error;
    setCard(player_, !snap.versions.player.activeHash.empty(), snap.sessions.player, snap.stoppingPlayer,
            playerPending, activeVersionOf(snap, LaunchTarget::Player), installing);
    setCard(studio_, !snap.versions.studio.activeHash.empty(), snap.sessions.studio, snap.stoppingStudio,
            studioPending, activeVersionOf(snap, LaunchTarget::Studio), installing);

    const bool applying = snap.update.phase == UpdatePhase::PreparingUpdater;
    gtk_widget_set_visible(pInstallBox_, installing && !applying);
    if (installing) {
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(pInstallBar_), snap.versionInstall.fraction);
        setLabelText(pInstallLabel_, i18n::tr("Downloading the Roblox client"));
    }
    showError(pInstallError_, applying ? "" : snap.versionInstall.errorMessage);
    gtk_widget_set_visible(pUpdateStatus_, applying);
    gtk_widget_set_visible(pUpdateBar_, applying);
    gtk_widget_set_visible(pCards_, !applying);
    gtk_widget_set_visible(GTK_WIDGET(pTitle_), applying);

    if (!applying) {
        setPanel(snap);
    } else {
        gtk_widget_set_visible(pPanel_, FALSE);
    }

    if (applying) {
        setLabelText(pTitle_, i18n::tr("Updating TuxBlox"));
        setLabelText(GTK_LABEL(pUpdateStatus_), i18n::tr("Preparing updater"));
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(pUpdateBar_), snap.update.fraction);
        setUpdateState(i18n::tr("Updating"), "tbx-amber-text");
        showError(pError_, "");
        return;
    }

    if (snap.update.phase == UpdatePhase::Error) {
        showError(pError_, snap.update.errorMessage);
        setUpdateState(i18n::tr("Update check failed"), "tbx-crashed");
        return;
    }

    showError(pError_, "");
    const bool checking = snap.update.phase == UpdatePhase::Idle ||
                          snap.update.phase == UpdatePhase::CheckingManifest;
    if (checking) {
        setUpdateState(i18n::tr("Checking…"), "tbx-footer");
    } else if (snap.updateAvailableVersion) {
        setUpdateState(isFlatpak() ? i18n::tr("Update available") : "", "tbx-amber-text");
    } else {
        setUpdateState(i18n::tr("Up to date"), "tbx-running");
    }
}

} // namespace tuxblox
