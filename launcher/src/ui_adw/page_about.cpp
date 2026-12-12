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

#include "page_about.h"
#include "about_versions.h"
#include "adw_look.h"
#include "asset_discord.h"
#include "asset_docs.h"
#include "asset_github.h"
#include "asset_globe.h"
#include "asset_info.h"
#include "asset_play.h"
#include "asset_privacy.h"
#include "asset_scale.h"
#include "i18n.h"
#include "install_identity.h"
#include "open_url.h"
#include "release_stamp.h"
#include "tuxblox_logo_png.h"
#include "version.h"
#include "widgets.h"

#include <filesystem>
#include <string>

namespace tuxblox {

namespace {

struct Link {
    const char *pLabel;
    const char *pUrl;
    const unsigned char *pIcon;
    size_t iconLength;
};

GtkWidget *linkButton(const Link &link, GCallback onClicked, gpointer data) {
    GtkWidget *pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(pRow), iconImage(link.pIcon, link.iconLength, 15));
    gtk_box_append(GTK_BOX(pRow), tbxLabel(link.pLabel, nullptr));

    GtkWidget *pButton = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(pButton), pRow);
    gtk_widget_add_css_class(pButton, "tbx-link-card");
    gtk_widget_set_hexpand(pButton, TRUE);
    g_object_set_data(G_OBJECT(pButton), "tuxblox-url", const_cast<char *>(link.pUrl));
    g_signal_connect(pButton, "clicked", onClicked, data);
    return pButton;
}

} // namespace

AboutPage::AboutPage(std::string installDir) : installDir_(std::move(installDir)) {
    GtkWidget *pColumn = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    gtk_widget_set_size_request(pColumn, 500, -1);
    gtk_widget_set_halign(pColumn, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(pColumn, FALSE);
    gtk_widget_set_margin_top(pColumn, 36);
    gtk_box_append(GTK_BOX(pColumn), buildHeader());
    gtk_box_append(GTK_BOX(pColumn), buildLinks());

    GtkWidget *pFooter = tbxLabel(i18n::tr("Not affiliated with Roblox Corporation."), "tbx-footer");
    gtk_widget_set_halign(pFooter, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(pFooter, GTK_ALIGN_END);
    gtk_widget_set_vexpand(pFooter, TRUE);
    gtk_widget_set_margin_bottom(pFooter, 18);
    gtk_box_append(GTK_BOX(pColumn), pFooter);

    pRoot_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(pRoot_, "tbx-page");
    gtk_box_append(GTK_BOX(pRoot_), pColumn);
}

GtkWidget *AboutPage::widget() const { return pRoot_; }

GtkWidget *AboutPage::buildHeader() {
    GdkPaintable *pLogo = logoPaintable(kTuxbloxLogoPng, kTuxbloxLogoPngLen, 56);
    GtkWidget *pTile;
    if (pLogo != nullptr) {
        pTile = gtk_image_new_from_paintable(pLogo);
        g_object_unref(pLogo);
    } else {
        pTile = gtk_image_new_from_icon_name("tuxblox");
    }
    gtk_image_set_pixel_size(GTK_IMAGE(pTile), 56);
    gtk_widget_set_valign(pTile, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(pTile, GTK_ALIGN_START);

    const AboutVersions versions =
        aboutVersions(installDir_, kTuxBloxVersion, releaseVersion(), releaseChannel());
    const InstallIdentity identity = installIdentity(versions.release, versions.channel, kTuxBloxVersion);

    GtkWidget *pVersionLine = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(pVersionLine), tbxLabel(identity.version, "tbx-row-subtitle"));
    if (!identity.channel.empty()) {
        gtk_box_append(GTK_BOX(pVersionLine), tbxLabel("\xC2\xB7", "tbx-row-subtitle"));
        gtk_box_append(GTK_BOX(pVersionLine), tbxLabel(identity.channel, "tbx-row-subtitle"));
    }
    GtkWidget *pNames = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_valign(pNames, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(pNames), tbxLabel("TuxBlox", "tbx-about-name"));
    gtk_box_append(GTK_BOX(pNames), pVersionLine);

    GtkWidget *pTitleRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_box_append(GTK_BOX(pTitleRow), pTile);
    gtk_box_append(GTK_BOX(pTitleRow), pNames);

    GtkWidget *pBlurb =
        tbxLabel(i18n::tr("A lightweight, open-source launcher and compatibility layer that runs the "
                          "official Roblox clients on Linux. TuxBlox is licensed under GPL 3.0."),
                 "tbx-row-subtitle");
    gtk_label_set_wrap(GTK_LABEL(pBlurb), TRUE);
    gtk_label_set_xalign(GTK_LABEL(pBlurb), 0.0f);
    gtk_label_set_max_width_chars(GTK_LABEL(pBlurb), 56);

    GtkWidget *pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_box_append(GTK_BOX(pBox), pTitleRow);
    gtk_box_append(GTK_BOX(pBox), pBlurb);
    return pBox;
}

GtkWidget *AboutPage::buildLinks() {
    const Link Links[] = {
        {i18n::tr("Website"), "https://tuxblox.net", kAssetGlobe, kAssetGlobeLen},
        {i18n::tr("Documentation"), "https://tuxblox.net/docs", kAssetDocs, kAssetDocsLen},
        {i18n::tr("Source code"), "https://tuxblox.net/github", kAssetGithub, kAssetGithubLen},
        {i18n::tr("Report a bug"), "https://github.com/cherrypath0/tuxblox/issues", kAssetInfo, kAssetInfoLen},
        {i18n::tr("Privacy Policy"), "https://tuxblox.net/privacy", kAssetPrivacy, kAssetPrivacyLen},
        {i18n::tr("Terms of Use"), "https://tuxblox.net/terms", kAssetScale, kAssetScaleLen},
        {"Discord", "https://tuxblox.net/discord", kAssetDiscord, kAssetDiscordLen},
    };

    GtkWidget *pGrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(pGrid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(pGrid), 8);
    gtk_grid_set_column_homogeneous(GTK_GRID(pGrid), TRUE);

    int index = 0;
    for (const Link &link : Links) {
        gtk_grid_attach(GTK_GRID(pGrid), linkButton(link, G_CALLBACK(onLinkClicked), this), index % 2,
                        index / 2, 1, 1);
        ++index;
    }

    const Link licences{i18n::tr("Licences"), "", kAssetScale, kAssetScaleLen};
    gtk_grid_attach(GTK_GRID(pGrid), linkButton(licences, G_CALLBACK(onLicences), this), index % 2,
                    index / 2, 1, 1);
    return pGrid;
}

void AboutPage::onLinkClicked(GtkButton *pButton, gpointer) {
    openUrl(static_cast<const char *>(g_object_get_data(G_OBJECT(pButton), "tuxblox-url")));
}

void AboutPage::onLicences(GtkButton *, gpointer data) {
    auto *pSelf = static_cast<AboutPage *>(data);
    const std::filesystem::path tree = std::filesystem::path(pSelf->installDir_) / "licenses";
    std::error_code ec;
    const std::filesystem::path target =
        std::filesystem::is_directory(tree, ec) ? tree : std::filesystem::path(pSelf->installDir_) / "LICENSE";
    openUrl(("file://" + target.string()).c_str());
}

void AboutPage::update(const AppSnapshot &) {}

} // namespace tuxblox
