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

#include "app.h"
#include "bootstrap/command.h"
#include "ui_adw/launcher_window.h"
#include "ui_adw/message_box.h"
#include "ui_icons.h"

#include <cstdlib>
#include <cstring>
#include <string>

using namespace tuxblox;

extern "C" int tuxblox_run_launcher_window(void* app, const char* exePath, const char* installDir) {
    return runLauncherWindow(*static_cast<App*>(app), exePath, installDir);
}

extern "C" int tuxblox_run_bootstrap_command(int argc, char** argv, int* code) {
    const std::optional<int> answer = bootstrap::runCommand(argc, argv);
    if (!answer.has_value()) return 0;
    *code = *answer;
    return 1;
}

extern "C" void tuxblox_show_error_box(const char* title, const char* message) {
    showErrorMessageBox(title, message);
}

extern "C" int tuxblox_show_error_box_with_action(const char* title, const char* message,
                                                  const char* actionLabel) {
    return showErrorMessageBoxWithAction(title, message, actionLabel) ? 1 : 0;
}

extern "C" void tuxblox_show_changelogs_box(const char* version, const char* markdown) {
    showChangelogsBox(version, markdown);
}

extern "C" void tuxblox_show_error_box_with_copy(const char* title, const char* message,
                                                 const char* copyText) {
    showErrorMessageBoxWithCopy(title, message, copyText);
}

extern "C" int tuxblox_show_requested_box(const char* title, const char* message, const char* buttons,
                                          int defaultButton, int canDismiss, int iconFd, int* button) {
    const MessageBoxOutcome outcome =
        showRequestedMessageBox(title, message, buttons, defaultButton, canDismiss != 0, iconFd);
    *button = outcome.button;
    return static_cast<int>(outcome.how);
}

// the caller frees it: malloc is the only shared contract.
extern "C" char* tuxblox_scale_png_icon(const char* png, unsigned long length, int side,
                                        unsigned long* outLength) {
    const std::string scaled = scalePngTo(std::string(png, length), side);
    if (scaled.empty()) return nullptr;
    char* out = static_cast<char*>(std::malloc(scaled.size()));
    if (out == nullptr) return nullptr;
    std::memcpy(out, scaled.data(), scaled.size());
    *outLength = scaled.size();
    return out;
}

extern "C" char* tuxblox_trim_png_icon(const char* png, unsigned long length, unsigned long* outLength) {
    const std::string trimmed = trimIconPng(std::string(png, length));
    if (trimmed.empty()) return nullptr;
    char* out = static_cast<char*>(std::malloc(trimmed.size()));
    if (out == nullptr) return nullptr;
    std::memcpy(out, trimmed.data(), trimmed.size());
    *outLength = trimmed.size();
    return out;
}
