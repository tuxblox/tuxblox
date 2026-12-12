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

#include "ui_module.h"

#include "app.h"
#include "bootstrap/command.h"
#include "ui_adw/message_box.h"
#include "ui_icons.h"
#include "install_paths.h"
#include "ui_stack.h"

#include <cstdio>
#include <dlfcn.h>
#include <mutex>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>
#include <unistd.h>

namespace tuxblox {

namespace {

struct Module {
    void* handle = nullptr;
    std::string error;

    int (*runWindow)(void*, const char*, const char*) = nullptr;
    int (*runBootstrap)(int, char**, int*) = nullptr;
    void (*showError)(const char*, const char*) = nullptr;
    int (*showErrorAction)(const char*, const char*, const char*) = nullptr;
    void (*showErrorCopy)(const char*, const char*, const char*) = nullptr;
    void (*showChangelogs)(const char*, const char*) = nullptr;
    int (*showRequested)(const char*, const char*, const char*, int, int, int, int*) = nullptr;
    char* (*scaleIcon)(const char*, unsigned long, int, unsigned long*) = nullptr;
    char* (*trimIcon)(const char*, unsigned long, unsigned long*) = nullptr;
};

template <typename T>
bool bind(void* handle, const char* name, T& out, std::string& error) {
    dlerror();
    void* symbol = dlsym(handle, name);
    if (symbol == nullptr) {
        const char* why = dlerror();
        error = std::string("the interface module is missing ") + name + (why != nullptr ? std::string(": ") + why : std::string());
        return false;
    }
    out = reinterpret_cast<T>(symbol);
    return true;
}

void complainOnce(const Module& module) {
    static bool said = false;
    if (said || module.error.empty()) return;
    said = true;
    std::fprintf(stderr, "TuxBlox: the interface is unavailable: %s\n", module.error.c_str());
}

Module& moduleOnce() {
    static Module module;
    static std::once_flag once;
    std::call_once(once, [] {
        const std::string path = uiModulePath(selfExePath());
        if (path.empty()) {
            module.error = "this program cannot find its own location";
            return;
        }
        module.handle = dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL);
        if (module.handle == nullptr) {
            const char* why = dlerror();
            module.error = why != nullptr ? why : "the interface module could not be loaded";
            return;
        }
        module.error.clear();
        std::string error;
        const bool ok =
            bind(module.handle, "tuxblox_run_launcher_window", module.runWindow, error) &&
            bind(module.handle, "tuxblox_run_bootstrap_command", module.runBootstrap, error) &&
            bind(module.handle, "tuxblox_show_error_box", module.showError, error) &&
            bind(module.handle, "tuxblox_show_error_box_with_action", module.showErrorAction, error) &&
            bind(module.handle, "tuxblox_show_error_box_with_copy", module.showErrorCopy, error) &&
            bind(module.handle, "tuxblox_show_changelogs_box", module.showChangelogs, error) &&
            bind(module.handle, "tuxblox_show_requested_box", module.showRequested, error) &&
            bind(module.handle, "tuxblox_scale_png_icon", module.scaleIcon, error) &&
            bind(module.handle, "tuxblox_trim_png_icon", module.trimIcon, error);
        if (!ok) {
            module.error = error;
            dlclose(module.handle);
            module.handle = nullptr;
        }
    });
    return module;
}

} // namespace

std::string uiModuleError() { return moduleOnce().error; }

bool uiModuleAvailable() { return moduleOnce().handle != nullptr; }

int runLauncherWindow(App& app, const std::string& exePath, const std::string& installDir) {
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return 1; }
    return m.runWindow(&app, exePath.c_str(), installDir.c_str());
}

void showErrorMessageBox(const std::string& title, const std::string& message) {
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return; }
    m.showError(title.c_str(), message.c_str());
}

bool showErrorMessageBoxWithAction(const std::string& title, const std::string& message,
                                   const std::string& actionLabel) {
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return false; }
    return m.showErrorAction(title.c_str(), message.c_str(), actionLabel.c_str()) != 0;
}

void showChangelogsBox(const std::string& version, const std::string& markdown) {
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return; }
    m.showChangelogs(version.c_str(), markdown.c_str());
}

void showErrorMessageBoxWithCopy(const std::string& title, const std::string& message,
                                 const std::string& copyText) {
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return; }
    m.showErrorCopy(title.c_str(), message.c_str(), copyText.c_str());
}

MessageBoxOutcome showRequestedMessageBox(const std::string& title, const std::string& message,
                                          const std::string& buttons, int defaultButton,
                                          bool canDismiss, int iconFd) {
    MessageBoxOutcome outcome;
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return outcome; }
    int button = -1;
    const int how = m.showRequested(title.c_str(), message.c_str(), buttons.c_str(), defaultButton,
                                    canDismiss ? 1 : 0, iconFd, &button);
    outcome.how = static_cast<decltype(outcome.how)>(how);
    outcome.button = button;
    return outcome;
}

std::string trimIconPng(const std::string& png) {
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return std::string(); }
    unsigned long outLength = 0;
    char* out = m.trimIcon(png.data(), png.size(), &outLength);
    if (out == nullptr) return std::string();
    std::string trimmed(out, outLength);
    free(out);
    return trimmed;
}

std::string scalePngTo(const std::string& png, int side) {
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return std::string(); }
    unsigned long outLength = 0;
    char* out = m.scaleIcon(png.data(), png.size(), side, &outLength);
    if (out == nullptr) return std::string();
    std::string scaled(out, outLength);
    free(out);
    return scaled;
}

namespace bootstrap {

std::optional<int> runCommand(int argc, char** argv) {
    Module& m = moduleOnce();
    if (m.handle == nullptr) { complainOnce(m); return std::nullopt; }
    int code = 0;
    if (m.runBootstrap(argc, argv, &code) == 0) return std::nullopt;
    return code;
}

} // namespace bootstrap

} // namespace tuxblox
