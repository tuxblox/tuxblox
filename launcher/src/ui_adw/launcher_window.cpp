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

#include "launcher_window.h"
#include "adw_look.h"
#include "asset_download.h"
#include "asset_engine.h"
#include "asset_fastflags.h"
#include "asset_home.h"
#include "asset_info.h"
#include "asset_roblox_rdd.h"
#include "asset_tuxblox_icon.h"
#include "asset_sessions.h"
#include "asset_settings.h"
#include "changelog.h"
#include "desktop_integration.h"
#include "desktop_notify.h"
#include "dialog.h"
#include "i18n.h"
#include "packaged_form.h"
#include "release_stamp.h"
#include "version.h"
#include "page.h"
#include "update_changes.h"
#include "page_about.h"
#include "page_engine.h"
#include "page_home.h"
#include "page_sessions.h"
#include "page_settings.h"
#include "welcome_tour.h"
#include "welcome_tour_state.h"
#include "widgets.h"

#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// third Parties
#include <adwaita.h>

namespace tuxblox {

namespace {

struct PageEntry {
    Tab tab;
    const char *pTitle;
    bool footer;
    std::unique_ptr<Page> page;
    GtkListBoxRow *pRow = nullptr;
};

struct WindowUi {
    App *pApp = nullptr;
    std::string exePath;
    std::string installDir;
    GtkWindow *pWindow = nullptr;
    GtkLabel *pBrandName = nullptr;
    GtkLabel *pPageTitle = nullptr;
    GtkStack *pStack = nullptr;
    GtkListBox *pMainList = nullptr;
    GtkListBox *pFooterList = nullptr;
    std::vector<PageEntry> pages;
    std::optional<Tab> shownTab;
    ActionNotification updateNotice;
    std::string appliedTheme;
    GtkLabel *pSessionCount = nullptr;
    int shownSessionCount = -1;
    bool containerWarningShown = false;
    bool backgroundWorkStarted = false;
    guint tickId = 0;
    bool activated = false;
    bool welcomeOpen = false;
    GtkWidget *pUpdateButton = nullptr;
};

std::string tabName(Tab tab) {
    return std::to_string(static_cast<int>(tab));
}

void showTab(WindowUi &ui, Tab tab) {
    if (ui.shownTab == tab) return;
    for (const PageEntry &entry : ui.pages) {
        if (entry.tab != tab) continue;
        gtk_stack_set_visible_child_name(ui.pStack, tabName(tab).c_str());
        gtk_label_set_text(ui.pPageTitle, entry.pTitle);
        gtk_list_box_unselect_all(entry.footer ? ui.pMainList : ui.pFooterList);
        gtk_list_box_select_row(entry.footer ? ui.pFooterList : ui.pMainList, entry.pRow);
        ui.shownTab = tab;
        return;
    }
}

void onRowActivated(GtkListBox *, GtkListBoxRow *pRow, gpointer data) {
    auto *pUi = static_cast<WindowUi *>(data);
    const Tab tab = static_cast<Tab>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pRow), "tuxblox-tab")));
    pUi->pApp->setActiveTab(tab);
    showTab(*pUi, tab);
}

void addPage(WindowUi &ui, Tab tab, const char *pTitle, const unsigned char *pIcon, size_t iconLength, bool footer,
             std::unique_ptr<Page> page) {
    GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(pBox, "tbx-rail-item");
    if (footer) gtk_widget_add_css_class(pBox, "tbx-rail-item-square");
    gtk_widget_set_halign(pBox, GTK_ALIGN_FILL);

    GtkWidget *pContent = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_valign(pContent, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand(pContent, TRUE);
    gtk_box_append(GTK_BOX(pBox), pContent);

    GtkWidget *pIconImage = iconImage(pIcon, iconLength, footer ? 22 : 18);
    gtk_widget_set_halign(pIconImage, GTK_ALIGN_CENTER);

    GtkWidget *pIconArea = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(pIconArea), pIconImage);
    if (tab == Tab::Sessions) {
        GtkWidget *pCount = gtk_label_new("");
        gtk_widget_add_css_class(pCount, "session-count");
        gtk_widget_set_halign(pCount, GTK_ALIGN_END);
        gtk_widget_set_valign(pCount, GTK_ALIGN_START);
        gtk_widget_set_visible(pCount, FALSE);
        gtk_overlay_add_overlay(GTK_OVERLAY(pIconArea), pCount);
        gtk_widget_set_size_request(pIconArea, 38, -1);
        ui.pSessionCount = GTK_LABEL(pCount);
    }
    gtk_box_append(GTK_BOX(pContent), pIconArea);

    if (!footer) {
        GtkWidget *pLabel = gtk_label_new(pTitle);
        gtk_widget_add_css_class(pLabel, "tbx-rail-label");
        gtk_label_set_justify(GTK_LABEL(pLabel), GTK_JUSTIFY_CENTER);
        gtk_box_append(GTK_BOX(pContent), pLabel);
    }

    GtkWidget *pRow = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(pRow), pBox);
    g_object_set_data(G_OBJECT(pRow), "tuxblox-tab", GINT_TO_POINTER(static_cast<int>(tab)));
    gtk_list_box_append(footer ? ui.pFooterList : ui.pMainList, pRow);

    gtk_stack_add_named(ui.pStack, page->widget(), tabName(tab).c_str());
    ui.pages.push_back({tab, pTitle, footer, std::move(page), GTK_LIST_BOX_ROW(pRow)});
}

gboolean onTick(gpointer data) {
    auto *pUi = static_cast<WindowUi *>(data);
    App &app = *pUi->pApp;
    const AppSnapshot snap = app.snapshot();

    showTab(*pUi, snap.activeTab);
    usePointerCursorOnControls(GTK_WIDGET(pUi->pWindow));
    if (pUi->pUpdateButton != nullptr) {
        gtk_widget_set_visible(pUi->pUpdateButton,
                               snap.updateAvailableVersion.has_value() || snap.updateAwaitingRestart);
    }
    const char *pTitle = snap.internalBuild ? "TuxBlox (Internal)" : "TuxBlox";
    gtk_window_set_title(pUi->pWindow, pTitle);
    if (pUi->pBrandName) gtk_label_set_text(pUi->pBrandName, pTitle);
    if (pUi->appliedTheme != launcherThemeFor(snap.settings.theme)) {
        pUi->appliedTheme = launcherThemeFor(snap.settings.theme);
        applyLauncherTheme(pUi->appliedTheme);
    }
    if (pUi->pSessionCount != nullptr) {
        int running = 0;
        for (const Session &session : snap.sessionList) {
            if (session.running) ++running;
        }
        if (running != pUi->shownSessionCount) {
            pUi->shownSessionCount = running;
            gtk_label_set_text(pUi->pSessionCount, std::to_string(running).c_str());
            gtk_widget_set_visible(GTK_WIDGET(pUi->pSessionCount), running > 0);
        }
    }
    for (PageEntry &entry : pUi->pages) entry.page->update(snap);


    if (!pUi->welcomeOpen && !snap.containerWarning.empty() && !pUi->containerWarningShown) {
        pUi->containerWarningShown = true;
        showNotice(GTK_WIDGET(pUi->pWindow), i18n::tr("Distrobox GPU Passthrough"), snap.containerWarning);
    }

    if (app.shouldQuit() || app.needsInstallerHandoff() || app.needsUninstallHandoff()) {
        pUi->tickId = 0;
        gtk_window_close(pUi->pWindow);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

gboolean closeUnopenedWindow(gpointer data) {
    auto *pUi = static_cast<WindowUi *>(data);
    if (pUi->tickId != 0) {
        g_source_remove(pUi->tickId);
        pUi->tickId = 0;
    }
    gtk_window_destroy(pUi->pWindow);
    return G_SOURCE_REMOVE;
}

gboolean onCloseRequest(GtkWindow *, gpointer data) {
    auto *pUi = static_cast<WindowUi *>(data);
    if (pUi->tickId != 0) {
        g_source_remove(pUi->tickId);
        pUi->tickId = 0;
    }
    return FALSE;
}

gboolean startBackgroundWork(gpointer data) {
    auto *pUi = static_cast<WindowUi *>(data);
    if (pUi->backgroundWorkStarted) return G_SOURCE_REMOVE;
    pUi->backgroundWorkStarted = true;
    ensureDesktopIntegration(pUi->exePath, pUi->installDir);
    return G_SOURCE_REMOVE;
}

void onAfterPaint(GdkFrameClock *pClock, gpointer data) {
    g_signal_handlers_disconnect_by_func(pClock, reinterpret_cast<gpointer>(onAfterPaint), data);
    g_idle_add(startBackgroundWork, data);
}

void onRealize(GtkWidget *pWindow, gpointer data) {
    GdkFrameClock *pClock = gdk_surface_get_frame_clock(gtk_native_get_surface(GTK_NATIVE(pWindow)));
    g_signal_connect(pClock, "after-paint", G_CALLBACK(onAfterPaint), data);
}

GtkWidget *listBox(WindowUi &ui) {
    GtkWidget *pList = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(pList), GTK_SELECTION_SINGLE);
    g_signal_connect(pList, "row-activated", G_CALLBACK(onRowActivated), &ui);
    return pList;
}

GtkWidget *buildRail(WindowUi &ui) {
    GtkWidget *pMain = listBox(ui);
    ui.pMainList = GTK_LIST_BOX(pMain);
    GtkWidget *pFooter = listBox(ui);
    ui.pFooterList = GTK_LIST_BOX(pFooter);
    gtk_widget_set_valign(pFooter, GTK_ALIGN_END);
    gtk_widget_set_vexpand(pFooter, TRUE);

    GtkWidget *pRail = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(pRail, "tbx-rail");
    gtk_box_append(GTK_BOX(pRail), pMain);
    gtk_box_append(GTK_BOX(pRail), pFooter);
    return pRail;
}

GtkWidget *buildChrome(WindowUi &ui) {
    GtkWidget *pName = gtk_label_new("TuxBlox");
    ui.pBrandName = GTK_LABEL(pName);
    gtk_widget_add_css_class(pName, "tbx-brand");
    GdkPaintable *pLogo = logoPaintable(kAssetTuxbloxIcon, kAssetTuxbloxIconLen, 22);
    GtkWidget *pLogoImage = gtk_image_new_from_paintable(pLogo);
    g_object_unref(pLogo);
    gtk_image_set_pixel_size(GTK_IMAGE(pLogoImage), 22);
    GtkWidget *pBrand = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(pBrand), pLogoImage);
    gtk_box_append(GTK_BOX(pBrand), pName);

    GtkWidget *pTitle = gtk_label_new(i18n::tr("Home"));
    ui.pPageTitle = GTK_LABEL(pTitle);
    gtk_widget_add_css_class(pTitle, "tbx-titlebar-title");

    GtkWidget *pHeader = adw_header_bar_new();
    gtk_widget_add_css_class(pHeader, "tbx-titlebar");
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(pHeader), pTitle);
    adw_header_bar_set_decoration_layout(ADW_HEADER_BAR(pHeader), ":minimize,maximize,close");
    adw_header_bar_pack_start(ADW_HEADER_BAR(pHeader), pBrand);
    if (ui.pUpdateButton != nullptr) adw_header_bar_pack_end(ADW_HEADER_BAR(pHeader), ui.pUpdateButton);

    // whatever a page holds, it scrolls rather than pushing the window bigger
    GtkWidget *pPages = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pPages), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pPages), GTK_WIDGET(ui.pStack));
    gtk_widget_set_hexpand(pPages, TRUE);

    GtkWidget *pBody = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_append(GTK_BOX(pBody), buildRail(ui));
    gtk_box_append(GTK_BOX(pBody), pPages);

    GtkWidget *pView = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(pView), pHeader);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(pView), pBody);
    return pView;
}

GtkWidget *updateDetails(const std::string &release, const std::vector<ComponentChange> &changes) {
    GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_margin_top(pBox, 8);

    GtkWidget *pRelease = gtk_label_new(i18n::trf("Release {0}", {release}).c_str());
    gtk_label_set_xalign(GTK_LABEL(pRelease), 0.0);
    gtk_widget_add_css_class(pRelease, "heading");
    gtk_box_append(GTK_BOX(pBox), pRelease);

    for (const ComponentChange &change : changes) {
        GtkWidget *pLine = gtk_label_new(changeLine(change).c_str());
        gtk_label_set_xalign(GTK_LABEL(pLine), 0.0);
        gtk_label_set_wrap(GTK_LABEL(pLine), TRUE);
        gtk_widget_add_css_class(pLine, "dim-label");
        gtk_box_append(GTK_BOX(pBox), pLine);
    }

    GtkWidget *pQuestion = gtk_label_new(i18n::tr("Would you like to update?"));
    gtk_label_set_xalign(GTK_LABEL(pQuestion), 0.0);
    gtk_label_set_wrap(GTK_LABEL(pQuestion), TRUE);
    gtk_widget_set_margin_top(pQuestion, 10);
    gtk_box_append(GTK_BOX(pBox), pQuestion);
    return pBox;
}

void onUpdateClicked(GtkButton *, gpointer data) {
    auto *pUi = static_cast<WindowUi *>(data);
    const AppSnapshot snap = pUi->pApp->snapshot();
    if (snap.updateAwaitingRestart) {
        AdwDialog *pDialog = buildDialog(i18n::tr("Update installed"),
                                         i18n::tr("Restart TuxBlox to use it."),
                                         {{i18n::tr("OK"), nullptr, nullptr, true}}, nullptr);
        adw_dialog_present(pDialog, GTK_WIDGET(pUi->pStack));
        return;
    }
    if (!snap.updateAvailableVersion) return;
    App *pApp = pUi->pApp;
    if (snap.updateNeedsExternalAction && !snap.flatpakBundleBehindRelease) {
        AdwDialog *pDialog = buildDialog(i18n::tr("Update available"),
                                         i18n::tr("TuxBlox cannot replace itself where it is kept. Download it again to update."),
                                         {{i18n::tr("OK"), nullptr, nullptr, true}},
                                         updateDetails(*snap.updateAvailableVersion, snap.updateChanges));
        adw_dialog_present(pDialog, GTK_WIDGET(pUi->pStack));
        return;
    }
    if (snap.flatpakBundleBehindRelease) {
        AdwDialog *pDialog = buildDialog(i18n::tr("Update available"),
                                         i18n::tr("Run \"flatpak update\" to install it."),
                                         {{i18n::tr("OK"), nullptr, nullptr, true}},
                                         updateDetails(*snap.updateAvailableVersion, snap.updateChanges));
        adw_dialog_present(pDialog, GTK_WIDGET(pUi->pStack));
        return;
    }
    AdwDialog *pDialog = buildDialog(i18n::tr("Update available"), i18n::tr("A new update is available"),
                                     {{i18n::tr("Not now"), nullptr, nullptr},
                                      {i18n::tr("Update"), "suggested-action", [pApp] { pApp->requestUpdateNow(); }, true}},
                                     updateDetails(*snap.updateAvailableVersion, snap.updateChanges));
    adw_dialog_present(pDialog, GTK_WIDGET(pUi->pStack));
}

void prepareContent(WindowUi &ui) {
    GtkWidget *pStack = gtk_stack_new();
    ui.pStack = GTK_STACK(pStack);

    if (!isFlatpak()) {
        GtkWidget *pUpdate = gtk_button_new();
        gtk_button_set_child(GTK_BUTTON(pUpdate), iconImage(kAssetDownload, kAssetDownloadLen, 14));
        gtk_widget_add_css_class(pUpdate, "update-button");
        gtk_widget_set_valign(pUpdate, GTK_ALIGN_CENTER);
        gtk_widget_set_visible(pUpdate, FALSE);
        gtk_widget_set_tooltip_text(pUpdate, i18n::tr("Update available"));
        g_signal_connect(pUpdate, "clicked", G_CALLBACK(onUpdateClicked), &ui);
        ui.pUpdateButton = pUpdate;
    }

}

void presentWithChangelog(WindowUi *pUi) {
    gtk_window_present(pUi->pWindow);

    Settings settings = pUi->pApp->snapshot().settings;
    const std::string release = reportedVersion(kTuxBloxVersion);
    if (!changelogUnseen(settings.lastVersion, release)) return;

    adw_dialog_present(buildChangelogsDialog(i18n::tr("What's new"), release, embeddedChangelog()),
                       GTK_WIDGET(pUi->pWindow));
    settings.lastVersion = release;
    pUi->pApp->updateSettings(settings);
}

void onActivate(GtkApplication *pGtkApp, gpointer data) {
    auto *pUi = static_cast<WindowUi *>(data);
    pUi->activated = true;
    applyLook();
    captureSystemColourScheme();
    pUi->appliedTheme = launcherThemeFor(pUi->pApp->snapshot().settings.theme);
    applyLauncherTheme(pUi->appliedTheme);

    GtkWidget *pWindow = adw_application_window_new(pGtkApp);
    pUi->pWindow = GTK_WINDOW(pWindow);
    gtk_window_set_title(pUi->pWindow, "TuxBlox");
    // wide enough for a session's log actions; 988 is still allowed, and scrolls
    gtk_window_set_default_size(pUi->pWindow, 1048, 549);
    gtk_widget_set_size_request(pWindow, 988, 549);
    g_signal_connect(pWindow, "close-request", G_CALLBACK(onCloseRequest), pUi);
    g_signal_connect(pWindow, "realize", G_CALLBACK(onRealize), pUi);

    prepareContent(*pUi);
    GtkWidget *pSplit = buildChrome(*pUi);

    App &app = *pUi->pApp;
    app.startUpdateCheck();

    addPage(*pUi, Tab::Start, i18n::tr("Home"), kAssetHome, kAssetHomeLen, false, std::make_unique<HomePage>(app, pUi->installDir));
    addPage(*pUi, Tab::Sessions, i18n::tr("Sessions"), kAssetSessions, kAssetSessionsLen, false, std::make_unique<SessionsPage>(app));
    addPage(*pUi, Tab::Engine, i18n::tr("Engine"), kAssetEngine, kAssetEngineLen, false, std::make_unique<EnginePage>(app));
    addPage(*pUi, Tab::Settings, i18n::tr("Settings"), kAssetSettings, kAssetSettingsLen, true, std::make_unique<SettingsPage>(app));
    addPage(*pUi, Tab::About, i18n::tr("About"), kAssetInfo, kAssetInfoLen, true, std::make_unique<AboutPage>(pUi->installDir));

    adw_application_window_set_content(ADW_APPLICATION_WINDOW(pWindow), pSplit);

    onTick(pUi);
    pUi->tickId = g_timeout_add(100, onTick, pUi);
    g_timeout_add_seconds(2, startBackgroundWork, pUi);

    if (shouldShowWelcome(pUi->pApp->snapshot().settings)) {
        pUi->welcomeOpen = true;
        presentWelcomeTour(*pUi->pApp, pGtkApp, [pUi](bool finished) {
            pUi->welcomeOpen = false;
            if (!finished) {
                g_idle_add(closeUnopenedWindow, pUi);
                return;
            }
            Settings settings = pUi->pApp->snapshot().settings;
            settings.welcomeSeen = true;
            pUi->pApp->updateSettings(settings);
            presentWithChangelog(pUi);
        });
        return;
    }
    presentWithChangelog(pUi);
}

} // namespace

int runLauncherWindow(App &app, const std::string &exePath, const std::string &installDir) {
    g_set_prgname("tuxblox-launcher");
    if (!gtk_init_check()) {
        fprintf(stderr, "TuxBlox: there is no display to open the launcher window on\n");
        return 1;
    }
    gtk_window_set_default_icon_name("tuxblox");

    WindowUi ui;
    ui.pApp = &app;
    ui.exePath = exePath;
    ui.installDir = installDir;

    AdwApplication *pGtkApp = adw_application_new(nullptr, G_APPLICATION_NON_UNIQUE);
    g_signal_connect(pGtkApp, "activate", G_CALLBACK(onActivate), &ui);
    const int status = g_application_run(G_APPLICATION(pGtkApp), 0, nullptr);
    g_object_unref(pGtkApp);
    return ui.activated ? status : 1;
}

} // namespace tuxblox
