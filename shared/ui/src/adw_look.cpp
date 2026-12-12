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

#include "adw_look.h"

#include "adw_env.h"
#include "host_icons.h"
#include "palette.h"
#include "seasonal.h"
#include "svg_raster.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#include <unistd.h>

// third Parties
#include <adwaita.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include "json.hpp"

namespace tuxblox {

namespace {

bool isKnownTheme(const std::string &theme) {
    if (theme == "christmas") return christmasThemeAvailable();
    return theme == "system" || theme == "dark" || theme == "grey" || theme == "light";
}

AdwColorScheme colourSchemeFor(const std::string &theme) {
    if (theme == "dark" || theme == "christmas") return ADW_COLOR_SCHEME_FORCE_DARK;
    if (theme == "light") return ADW_COLOR_SCHEME_FORCE_LIGHT;
    if (theme == "grey") return ADW_COLOR_SCHEME_PREFER_DARK;
    return ADW_COLOR_SCHEME_DEFAULT;
}

GtkCssProvider *pPalette = nullptr;
std::string CurrentTheme = "system";

void loadPalette() {
    if (pPalette == nullptr) return;
    std::string css;
    if (CurrentTheme == "christmas") {
        css = std::string(christmasPaletteCss()) + paletteStylesCss();
    } else if (CurrentTheme != "grey") {
        const bool dark = CurrentTheme == "dark" ||
                          (CurrentTheme == "system" && adw_style_manager_get_dark(adw_style_manager_get_default()));
        css = std::string(dark ? darkPaletteCss() : lightPaletteCss()) + paletteStylesCss();
    }
    gtk_css_provider_load_from_string(pPalette, css.c_str());
}

void onColourSchemeChanged(AdwStyleManager *, GParamSpec *, gpointer) {
    loadPalette();
}

std::string installRootDir() {
    const char *pRoot = std::getenv("TUXBLOX_ROOT");
    if (pRoot != nullptr && pRoot[0] == '/') return pRoot;

    char self[PATH_MAX];
    const ssize_t length = ::readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (length > 0) {
        self[length] = '\0';
        const std::string path(self);
        const size_t slash = path.rfind('/');
        if (slash != std::string::npos) return path.substr(0, slash);
    }

    const char *pHome = std::getenv("HOME");
    if (pHome != nullptr && pHome[0] != '\0') return std::string(pHome) + "/.tuxblox";
    return "";
}

void addIconResourceDirs(GtkIconTheme *pTheme, const std::string &dir) {
    char **ppChildren = g_resources_enumerate_children(dir.c_str(), G_RESOURCE_LOOKUP_FLAGS_NONE, nullptr);
    if (ppChildren == nullptr) return;

    for (char **ppChild = ppChildren; *ppChild != nullptr; ++ppChild) {
        const std::string child(*ppChild);
        if (child.empty() || child.back() != '/') continue;
        const std::string subdir = dir + child;
        gtk_icon_theme_add_resource_path(pTheme, subdir.c_str());
        addIconResourceDirs(pTheme, subdir);
    }

    g_strfreev(ppChildren);
}

void useBundledIcons() {
    GtkIconTheme *pTheme = gtk_icon_theme_get_for_display(gdk_display_get_default());
    const std::string icons = bundledIconDir();

    if (!icons.empty()) {
        gtk_icon_theme_add_search_path(pTheme, icons.c_str());
        gtk_icon_theme_add_search_path(pTheme, hostWindowControlsDir().c_str());
        std::string name = buildHostWindowControls("TuxBlox");
        if (name.empty()) name = "TuxBlox";
        g_object_set(gtk_settings_get_default(), "gtk-icon-theme-name", name.c_str(), nullptr);
        return;
    }

    addIconResourceDirs(pTheme, "/org/gtk/libgtk/icons/");
    addIconResourceDirs(pTheme, "/org/gnome/Adwaita/icons/");
}

int displayPixelScale() {
    GdkDisplay *pDisplay = gdk_display_get_default();
    GListModel *pMonitors = pDisplay ? gdk_display_get_monitors(pDisplay) : nullptr;
    if (pMonitors == nullptr) return 2;

    double sharpest = 2.0;
    const guint count = g_list_model_get_n_items(pMonitors);
    for (guint i = 0; i < count; ++i) {
        auto *pMonitor = static_cast<GdkMonitor *>(g_list_model_get_item(pMonitors, i));
        if (pMonitor == nullptr) continue;
        sharpest = std::max(sharpest, gdk_monitor_get_scale(pMonitor));
        g_object_unref(pMonitor);
    }
    return static_cast<int>(std::min(std::ceil(sharpest), 4.0));
}

} // namespace

void applyLook() {
    adw_style_manager_set_color_scheme(adw_style_manager_get_default(), ADW_COLOR_SCHEME_PREFER_DARK);
    useBundledIcons();
    g_object_set(gtk_settings_get_default(), "gtk-font-name", "Inter 10",
                 "gtk-font-rendering", GTK_FONT_RENDERING_AUTOMATIC, nullptr);
}

void applyTheme(const std::string &theme) {
    CurrentTheme = isKnownTheme(theme) ? theme : "system";
    AdwStyleManager *pManager = adw_style_manager_get_default();
    adw_style_manager_set_color_scheme(pManager, colourSchemeFor(CurrentTheme));

    if (pPalette == nullptr) {
        pPalette = gtk_css_provider_new();
        g_signal_connect(pManager, "notify::dark", G_CALLBACK(onColourSchemeChanged), nullptr);
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(pPalette),
                                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    loadPalette();
}

std::string settingsTheme() {
    const std::string root = installRootDir();
    if (root.empty()) return "system";
    try {
        std::ifstream file(root + "/settings.json", std::ios::binary);
        if (!file) return "system";
        nlohmann::json settings;
        file >> settings;
        const std::string theme = settings.value("theme", std::string("system"));
        return isKnownTheme(theme) ? theme : "system";
    } catch (...) {
        return "system";
    }
}

GdkTexture *iconTexture(const unsigned char *pPng, size_t length, int pixelSize) {
    if (looksLikeSvg(pPng, length)) {
        const int target = iconTargetPixels(pixelSize, displayPixelScale());
        std::vector<unsigned char> mask;
        if (target <= 0 || !rasteriseSvgMask(reinterpret_cast<const char *>(pPng), length, target, mask)) {
            return nullptr;
        }
        GBytes *pPixels = g_bytes_new(mask.data(), mask.size());
        GdkTexture *pDrawn = gdk_memory_texture_new(target, target, GDK_MEMORY_R8G8B8A8, pPixels, target * 4);
        g_bytes_unref(pPixels);
        return pDrawn;
    }

    GBytes *pBytes = g_bytes_new_static(pPng, length);
    GdkTexture *pFullSize = gdk_texture_new_from_bytes(pBytes, nullptr);
    g_bytes_unref(pBytes);
    if (pFullSize == nullptr) return nullptr;

    const int target = pixelSize * displayPixelScale();
    if (pixelSize <= 0 || gdk_texture_get_width(pFullSize) <= target ||
        gdk_texture_get_height(pFullSize) <= target) {
        return pFullSize;
    }

    const int width = gdk_texture_get_width(pFullSize);
    const int height = gdk_texture_get_height(pFullSize);
    GdkTextureDownloader *pDownloader = gdk_texture_downloader_new(pFullSize);
    gdk_texture_downloader_set_format(pDownloader, GDK_MEMORY_R8G8B8A8);
    gsize stride = 0;
    GBytes *pRows = gdk_texture_downloader_download_bytes(pDownloader, &stride);
    gdk_texture_downloader_free(pDownloader);
    g_object_unref(pFullSize);
    if (pRows == nullptr) return nullptr;

    GdkPixbuf *pFull = gdk_pixbuf_new_from_data(
        static_cast<const guchar *>(g_bytes_get_data(pRows, nullptr)), GDK_COLORSPACE_RGB, TRUE, 8, width, height,
        static_cast<int>(stride), [](guchar *, gpointer pTaken) { g_bytes_unref(static_cast<GBytes *>(pTaken)); },
        pRows);
    if (pFull == nullptr) {
        g_bytes_unref(pRows);
        return nullptr;
    }

    GdkPixbuf *pSized = gdk_pixbuf_scale_simple(pFull, target, target, GDK_INTERP_BILINEAR);
    g_object_unref(pFull);
    if (pSized == nullptr) return nullptr;

    GdkTexture *pTexture = gdk_texture_new_for_pixbuf(pSized);
    g_object_unref(pSized);
    return pTexture;
}

GdkPaintable *logoPaintable(const unsigned char *pPng, size_t length, int pixelSize) {
    return GDK_PAINTABLE(iconTexture(pPng, length, pixelSize));
}

} // namespace tuxblox
