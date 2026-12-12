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
#include <string>

namespace tuxblox {

void showErrorMessageBox(const std::string &title, const std::string &message);

bool showErrorMessageBoxWithAction(const std::string &title, const std::string &message, const std::string &actionLabel);

void showErrorMessageBoxWithCopy(const std::string &title, const std::string &message, const std::string &copyText);

void showChangelogsBox(const std::string &version, const std::string &markdown);

struct MessageBoxOutcome {
    enum { Pressed, Dismissed, NoDisplay } how = NoDisplay;
    int button = -1;
};

MessageBoxOutcome showRequestedMessageBox(const std::string &title, const std::string &message,
                                          const std::string &buttons, int defaultButton, bool canDismiss,
                                          int iconFd);

} // namespace tuxblox
