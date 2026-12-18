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

#include "webview_env.h"

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace tuxblox {
namespace {

// Renamed by webkitgtk-bundle/package.sh so a host libEGL_mesa.so.0 is not shadowed.
constexpr const char *kGlvndSoftwareVendor = "tuxbloxsw";

// Distributions disagree on the spelling; only the ones that exist are named.
constexpr std::array<const char *, 3> HostGbmBackendDirs = {
    "/usr/lib/gbm",
    "/usr/lib64/gbm",
    "/usr/lib/x86_64-linux-gnu/gbm",
};

constexpr std::array<const char *, 3> HostEglVendorDirs = {
    "/usr/share/glvnd/egl_vendor.d",
    "/etc/glvnd/egl_vendor.d",
    "/usr/local/share/glvnd/egl_vendor.d",
};

bool webviewGpuEnabled() {
    const char *pValue = std::getenv("TUXBLOX_WEBVIEW_GPU");
    return pValue != nullptr && pValue[0] != '\0' && std::string(pValue) != "0";
}

bool directoryExists(const std::string& path) {
    std::error_code error;
    return std::filesystem::exists(path, error) && !error;
}

void setVar(const char *pName, const std::string& value) {
    ::setenv(pName, value.c_str(), 1);
}

void appendVar(const char *pName, const std::string& value) {
    const char *pExisting = std::getenv(pName);
    if (pExisting == nullptr || pExisting[0] == '\0') {
        ::setenv(pName, value.c_str(), 1);
        return;
    }
    ::setenv(pName, (std::string(pExisting) + ":" + value).c_str(), 1);
}

void prependVar(const char *pName, const std::string& value) {
    const char *pExisting = std::getenv(pName);
    if (pExisting == nullptr || pExisting[0] == '\0') {
        ::setenv(pName, value.c_str(), 1);
        return;
    }
    ::setenv(pName, (value + ":" + std::string(pExisting)).c_str(), 1);
}

// the bundle points GSETTINGS_SCHEMA_DIR at its own, so the desktop's cursor never reaches GTK
std::string gtkSetting(const std::string& key) {
    const char *pHome = std::getenv("HOME");
    const char *pConfig = std::getenv("XDG_CONFIG_HOME");
    std::string base;
    if (pConfig != nullptr && pConfig[0] == '/') {
        base = pConfig;
    } else if (pHome != nullptr && pHome[0] == '/') {
        base = std::string(pHome) + "/.config";
    } else {
        return std::string();
    }
    for (const char *pDir : {"gtk-4.0", "gtk-3.0"}) {
        std::ifstream file(base + "/" + pDir + "/settings.ini");
        std::string line;
        while (std::getline(file, line)) {
            const size_t equals = line.find('=');
            if (equals == std::string::npos || line.compare(0, key.size(), key) != 0) continue;
            if (line.find_first_not_of(" \t", key.size()) != equals) continue;
            std::string value = line.substr(equals + 1);
            const size_t first = value.find_first_not_of(" \t\r");
            const size_t last = value.find_last_not_of(" \t\r");
            if (first == std::string::npos) continue;
            return value.substr(first, last - first + 1);
        }
    }
    return std::string();
}

void applyHostCursor() {
    if (std::getenv("XCURSOR_THEME") == nullptr) {
        const std::string theme = gtkSetting("gtk-cursor-theme-name");
        if (!theme.empty()) setVar("XCURSOR_THEME", theme);
    }
    if (std::getenv("XCURSOR_SIZE") == nullptr) {
        const std::string size = gtkSetting("gtk-cursor-theme-size");
        if (!size.empty() && size != "0") setVar("XCURSOR_SIZE", size);
    }
}


} // namespace

void setWebviewRelocationEnv(const std::string& bundleDir) {
    const bool useGpu = webviewGpuEnabled();

    // Read fresh by the next process's own startup, which is the only point glibc looks.
    prependVar("LD_LIBRARY_PATH", bundleDir + "/lib");

    setVar("WEBKIT_EXEC_PATH", bundleDir + "/libexec/webkitgtk-6.0");
    setVar("WEBKIT_INJECTED_BUNDLE_PATH", bundleDir + "/lib/webkitgtk-6.0/injected-bundle");
    setVar("GIO_EXTRA_MODULES", bundleDir + "/lib/x86_64-linux-gnu/gio/modules");

    setVar("GBM_BACKENDS_PATH", bundleDir + "/lib/x86_64-linux-gnu/gbm");
    if (useGpu) {
        for (const char *pDir : HostGbmBackendDirs) {
            if (directoryExists(pDir)) appendVar("GBM_BACKENDS_PATH", pDir);
        }
    }

    // Without a vendor description eglGetDisplay() returns EGL_NO_DISPLAY and the content process aborts.
    for (const char *pDir : HostEglVendorDirs) {
        if (directoryExists(pDir)) appendVar("__EGL_VENDOR_LIBRARY_DIRS", pDir);
    }
    appendVar("__EGL_VENDOR_LIBRARY_DIRS", bundleDir + "/share/glvnd/egl_vendor.d");

    setVar("GST_PLUGIN_SCANNER", bundleDir + "/libexec/gstreamer-1.0/gst-plugin-scanner");
    const std::string gstPlugins = bundleDir + "/lib/x86_64-linux-gnu/gstreamer-1.0";
    setVar("GST_PLUGIN_SYSTEM_PATH", gstPlugins);
    prependVar("GST_PLUGIN_SYSTEM_PATH_1_0", gstPlugins);

    prependVar("XDG_DATA_DIRS", bundleDir + "/share");
    applyHostCursor();
    setVar("GSETTINGS_SCHEMA_DIR", bundleDir + "/share/glib-2.0/schemas");

    // Without this a generic family resolves to whatever sorts first, measured as monospace.
    setVar("FONTCONFIG_PATH", bundleDir + "/etc/fonts");

    // The cache says which loaders exist, the directory says where they live; both are needed.
    setVar("GDK_PIXBUF_MODULE_FILE",
           bundleDir + "/lib/x86_64-linux-gnu/gdk-pixbuf-2.0/2.10.0/loaders.cache");
    setVar("GDK_PIXBUF_MODULEDIR", bundleDir + "/lib/x86_64-linux-gnu/gdk-pixbuf-2.0/2.10.0/loaders");

    if (!useGpu) {
        setVar("LIBGL_DRIVERS_PATH", bundleDir + "/lib/x86_64-linux-gnu/dri");
        setVar("__EGL_VENDOR_LIBRARY_FILENAMES",
               bundleDir + "/share/glvnd/egl_vendor.d/99_" + kGlvndSoftwareVendor + ".json");
        setVar("__GLX_VENDOR_LIBRARY_NAME", kGlvndSoftwareVendor);
    }

    // Overwritten, not honoured: an inherited value is what is being corrected.
    setVar("EGL_PLATFORM", "x11");
    setVar("GDK_BACKEND", "x11");
}

} // namespace tuxblox
