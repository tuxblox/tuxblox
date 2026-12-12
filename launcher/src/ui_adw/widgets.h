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
#include <cstddef>
#include <functional>
#include <string>

// third Parties
#include <gtk/gtk.h>

namespace tuxblox {

GdkPaintable *symbolicIcon(const unsigned char *pPng, size_t length, int pixelSize);

GtkWidget *iconImage(const unsigned char *pPng, size_t length, int pixelSize);

void useBundledDropdownArrow(GtkWidget *pDropDown);

void usePointerCursorOnControls(GtkWidget *pRoot);

GtkWidget *tbxCard();
GtkWidget *tbxRowSeparator();
GtkWidget *tbxDot(int size, const char *pColourClass);
GtkWidget *tbxLabel(const std::string &text, const char *pStyleClass);

GtkWidget *plainActionRow(const std::string &title, const std::string &subtitle);
GtkWidget *plainSwitchRow(const std::string &title, const std::string &subtitle);

GtkWidget *errorLabel();
void showError(GtkWidget *pLabel, const std::string &message);

void setLabelText(GtkLabel *pLabel, const std::string &text);
void setButtonLabel(GtkButton *pButton, const std::string &text);

std::string launcherThemeFor(const std::string &theme);

void applyLauncherTheme(const std::string &theme);

void captureSystemColourScheme();

bool systemPrefersDark();

void showNotice(GtkWidget *pParent, const std::string &heading, const std::string &body);

void confirmDestructive(GtkWidget *pParent, const std::string &heading, const std::string &body,
                        const std::string &confirmLabel, std::function<void()> onConfirm);

} // namespace tuxblox
