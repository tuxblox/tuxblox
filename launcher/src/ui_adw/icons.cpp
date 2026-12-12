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

#include "ui_icons.h"

#include <algorithm>

#include <gdk-pixbuf/gdk-pixbuf.h>

namespace tuxblox {

namespace {

GdkPixbuf *decodePng(const std::string& png) {
    GError *pError = nullptr;
    GdkPixbufLoader *pLoader = gdk_pixbuf_loader_new();
    bool ok = gdk_pixbuf_loader_write(pLoader,
                                      reinterpret_cast<const guchar *>(png.data()), png.size(),
                                      &pError);
    if (ok) ok = gdk_pixbuf_loader_close(pLoader, &pError);
    GdkPixbuf *pPixbuf = ok ? gdk_pixbuf_loader_get_pixbuf(pLoader) : nullptr;
    if (pPixbuf != nullptr) g_object_ref(pPixbuf);
    g_object_unref(pLoader);
    if (pError != nullptr) g_error_free(pError);
    return pPixbuf;
}

std::string encodePng(GdkPixbuf *pPixbuf) {
    gchar *pBuffer = nullptr;
    gsize size = 0;
    GError *pError = nullptr;
    std::string out;
    if (gdk_pixbuf_save_to_buffer(pPixbuf, &pBuffer, &size, "png", &pError, nullptr)) {
        out.assign(pBuffer, size);
    }
    g_free(pBuffer);
    if (pError != nullptr) g_error_free(pError);
    return out;
}

// A panel asks the icon theme for the size it draws at, so the artwork has to
// be in that bucket rather than scaled down from the largest one.
} // namespace

std::string scalePngTo(const std::string& png, int side) {
    GdkPixbuf *pPixbuf = decodePng(png);
    if (pPixbuf == nullptr) return std::string();
    GdkPixbuf *pScaled = gdk_pixbuf_scale_simple(pPixbuf, side, side, GDK_INTERP_BILINEAR);
    g_object_unref(pPixbuf);
    if (pScaled == nullptr) return std::string();
    const std::string out = encodePng(pScaled);
    g_object_unref(pScaled);
    return out;
}

// The app icon carries the transparent margin Apple's icon grid asks for.
// On a Linux panel that makes it look smaller than the Studio icon, which
// fills its canvas. Crop to the opaque square and scale to the icon size
// the menu will ask for; the rounded corners and the artwork stay as shipped.
std::string trimIconPng(const std::string& png) {
    GdkPixbuf *pPixbuf = decodePng(png);
    if (pPixbuf == nullptr || !gdk_pixbuf_get_has_alpha(pPixbuf)) {
        if (pPixbuf != nullptr) g_object_unref(pPixbuf);
        return std::string();
    }

    const int width = gdk_pixbuf_get_width(pPixbuf);
    const int height = gdk_pixbuf_get_height(pPixbuf);
    const int channels = gdk_pixbuf_get_n_channels(pPixbuf);
    const int stride = gdk_pixbuf_get_rowstride(pPixbuf);
    const guchar *pPixels = gdk_pixbuf_get_pixels(pPixbuf);

    int minX = width, minY = height, maxX = -1, maxY = -1;
    for (int y = 0; y < height; y++) {
        const guchar *pRow = pPixels + y * stride;
        for (int x = 0; x < width; x++) {
            // The shadow fades out well below this; the icon itself is opaque.
            if (pRow[x * channels + 3] <= 128) continue;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    if (maxX < minX || maxY < minY) {
        g_object_unref(pPixbuf);
        return std::string();
    }
    if (minX == 0 && minY == 0 && maxX == width - 1 && maxY == height - 1 &&
        width == 256 && height == 256) {
        g_object_unref(pPixbuf);
        return png;
    }

    int side = std::max(maxX - minX + 1, maxY - minY + 1);
    side = std::min(side, std::min(width, height));
    int left = (minX + maxX + 1) / 2 - side / 2;
    int top = (minY + maxY + 1) / 2 - side / 2;
    left = std::clamp(left, 0, width - side);
    top = std::clamp(top, 0, height - side);

    GdkPixbuf *pSub = gdk_pixbuf_new_subpixbuf(pPixbuf, left, top, side, side);
    GdkPixbuf *pScaled = pSub == nullptr
                             ? nullptr
                             : gdk_pixbuf_scale_simple(pSub, 256, 256, GDK_INTERP_BILINEAR);
    std::string out;
    if (pScaled != nullptr) out = encodePng(pScaled);
    if (pScaled != nullptr) g_object_unref(pScaled);
    if (pSub != nullptr) g_object_unref(pSub);
    g_object_unref(pPixbuf);
    return out;
}

} // namespace tuxblox
