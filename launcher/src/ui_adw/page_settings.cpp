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

#include "page_settings.h"

#include "app.h"
#include "asset_chevron_down.h"
#include "asset_chevron_up.h"
#include "asset_close.h"
#include "flag_startup.h"
#include "i18n.h"
#include "open_url.h"
#include "session_facts.h"
#include "packaged_form.h"
#include "system_requirements.h"
#include "version.h"
#include "widgets.h"

#include <cctype>
#include <string>
#include <vector>

namespace tuxblox {

namespace {

const char *const Channels[] = {"stable", "canary", "experimental"};
const char *const ChannelLabels[] = {"Stable", "Canary", "Experimental"};

// what settings.json stores, in the order the dropdown offers them
const char *const Themes[] = {"system", "grey", "light"};
const char *const ThemeLabels[] = {"System theme", "Dark", "Light"};

// library names, so they are not translated
const char *const DirectxRuntimes[] = {"dxvk", "wined3d"};
const char *const DirectxRuntimeLabels[] = {"DXVK", "wined3d"};

size_t themeCount() { return G_N_ELEMENTS(Themes); }

size_t directxRuntimeCount() { return G_N_ELEMENTS(DirectxRuntimes); }

bool dxvkUsable() { return vulkanRunsDxvk() || bypassesSystemRequirements(); }

std::string withoutSpaces(const char *pText) {
    std::string packed;
    for (const char *pAt = pText != nullptr ? pText : ""; *pAt != '\0'; ++pAt) {
        if (std::isspace(static_cast<unsigned char>(*pAt)) == 0) packed += *pAt;
    }
    return packed;
}

std::string automaticGpuLabel(const std::vector<GpuDevice> &gpus) {
    if (gpus.empty()) return i18n::tr("Automatic");
    return i18n::trf("Automatic (1: {0})", {gpus.front().label});
}

GtkWidget *captionLink(const char *pLabel, const char *pUrl) {
    GtkWidget *pButton = gtk_button_new_with_label(pLabel);
    gtk_widget_add_css_class(pButton, "tbx-link");
    gtk_widget_set_valign(pButton, GTK_ALIGN_CENTER);
    g_object_set_data(G_OBJECT(pButton), "tuxblox-url", const_cast<char *>(pUrl));
    g_signal_connect(pButton, "clicked", G_CALLBACK(+[](GtkButton *pSelf, gpointer) {
                         openUrl(static_cast<const char *>(g_object_get_data(G_OBJECT(pSelf), "tuxblox-url")));
                     }),
                     nullptr);
    return pButton;
}

} // namespace

SettingsPage::SettingsPage(App &app) : app_(app) {
    gpus_ = enumerateGpus("/sys/class/drm");
    languageTags_.push_back("system");
    for (const i18n::LanguageInfo &language : i18n::languages()) languageTags_.push_back(language.tag);

    pSections_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(pSections_, 24);
    gtk_widget_set_margin_end(pSections_, 24);
    gtk_widget_set_margin_top(pSections_, 18);
    gtk_widget_set_margin_bottom(pSections_, 18);

    buildLauncher();
    buildEnvironment();
    buildPrivacy();
    buildAdvanced();
    buildDangerZone();

    GtkWidget *pScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pScroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pScroll), pSections_);
    gtk_widget_set_vexpand(pScroll, TRUE);

    pRoot_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(pRoot_, "tbx-page");
    gtk_box_append(GTK_BOX(pRoot_), pScroll);
    // gtk_box_append(GTK_BOX(pRoot_), buildUnsavedBar());
}

GtkWidget *SettingsPage::widget() const { return pRoot_; }

GtkWidget *SettingsPage::section(const char *pCaption, GtkWidget *pTrailing, Card &card,
                                 const char *pCaptionClass) {
    GtkWidget *pLabel = tbxLabel(pCaption, "tbx-caption");
    if (pCaptionClass != nullptr) gtk_widget_add_css_class(pLabel, pCaptionClass);
    GtkWidget *pHead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_hexpand(pLabel, TRUE);
    gtk_label_set_xalign(GTK_LABEL(pLabel), 0.0f);
    gtk_box_append(GTK_BOX(pHead), pLabel);
    if (pTrailing != nullptr) gtk_box_append(GTK_BOX(pHead), pTrailing);

    card.pBox = tbxCard();
    card.any = false;
    GtkWidget *pGroup = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(pGroup), pHead);
    gtk_box_append(GTK_BOX(pGroup), card.pBox);
    gtk_box_append(GTK_BOX(pSections_), pGroup);
    return pGroup;
}

void SettingsPage::addRow(Card &card, GtkWidget *pRow) {
    if (card.any) gtk_box_append(GTK_BOX(card.pBox), tbxRowSeparator());
    gtk_box_append(GTK_BOX(card.pBox), pRow);
    card.any = true;
}

GtkWidget *SettingsPage::settingRow(const std::string &title, const std::string &subtitle,
                                    GtkWidget *pControl) {
    GtkWidget *pTitleRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(pTitleRow), tbxLabel(title, "tbx-row-title"));

    GtkWidget *pText = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_hexpand(pText, TRUE);
    gtk_widget_set_valign(pText, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(pText), pTitleRow);
    if (!subtitle.empty()) {
        GtkWidget *pSubtitle = tbxLabel(subtitle, "tbx-row-subtitle");
        gtk_label_set_wrap(GTK_LABEL(pSubtitle), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(pSubtitle), PANGO_WRAP_WORD_CHAR);
        gtk_box_append(GTK_BOX(pText), pSubtitle);
    }

    gtk_widget_set_valign(pControl, GTK_ALIGN_CENTER);

    GtkWidget *pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(pRow, "tbx-setting-row");
    gtk_box_append(GTK_BOX(pRow), pText);
    gtk_box_append(GTK_BOX(pRow), pControl);
    return pRow;
}

GtkWidget *SettingsPage::toggleRow(Card &card, const char *pTitle, const char *pSubtitle,
                                   bool Settings::*pField) {
    GtkWidget *pSwitch = gtk_switch_new();
    GtkWidget *pRow = settingRow(pTitle, pSubtitle, pSwitch);
    toggles_.push_back(std::make_unique<Toggle>(Toggle{this, pField, pSwitch}));
    g_signal_connect(pSwitch, "notify::active", G_CALLBACK(onToggled), toggles_.back().get());
    addRow(card, pRow);
    return pRow;
}

GtkWidget *SettingsPage::dropdown(const std::vector<std::string> &labels, GCallback onChanged) {
    GtkStringList *pModel = gtk_string_list_new(nullptr);
    for (const std::string &label : labels) gtk_string_list_append(pModel, label.c_str());
    GtkWidget *pDrop = gtk_drop_down_new(G_LIST_MODEL(pModel), nullptr);
    gtk_widget_add_css_class(pDrop, "tbx-dropdown");
    useBundledDropdownArrow(pDrop);
    gtk_widget_set_size_request(pDrop, 200, -1);
    g_signal_connect(pDrop, "notify::selected", onChanged, this);
    return pDrop;
}

GtkWidget *SettingsPage::actionRow(Card &card, const char *pTitle, const char *pSubtitle,
                                   const char *pButton, const char *pButtonClass, GCallback onClicked,
                                   GtkButton **ppButton) {
    GtkWidget *pWidget = gtk_button_new_with_label(pButton);
    gtk_widget_add_css_class(pWidget, pButtonClass);
    gtk_widget_add_css_class(pWidget, "tbx-btn-sm");
    g_signal_connect(pWidget, "clicked", onClicked, this);
    if (ppButton != nullptr) *ppButton = GTK_BUTTON(pWidget);
    GtkWidget *pRow = settingRow(pTitle, pSubtitle, pWidget);
    addRow(card, pRow);
    return pRow;
}

void SettingsPage::buildLauncher() {
    Card card;
    section(i18n::tr("Launcher"), nullptr, card);

    std::vector<std::string> themes;
    for (size_t i = 0; i < themeCount(); ++i) themes.push_back(i18n::tr(ThemeLabels[i]));
    pTheme_ = dropdown(themes, G_CALLBACK(onChoiceChanged));
    addRow(card, settingRow(i18n::tr("Launcher theme"), "", pTheme_));

    std::vector<std::string> languages{i18n::tr("System language")};
    for (const i18n::LanguageInfo &language : i18n::languages()) languages.push_back(language.nativeName);
    pLanguage_ = dropdown(languages, G_CALLBACK(onChoiceChanged));
    addRow(card, settingRow(i18n::tr("Language"), "", pLanguage_));

    toggleRow(card, i18n::tr("Minimize to background"),
              i18n::tr("Automatically close this window whenever Roblox starts"),
              &Settings::minimizeToBackground);

    if (!isFlatpak()) {
        toggleRow(card, i18n::tr("Automatic updates"), i18n::tr("Install TuxBlox updates without asking"),
                  &Settings::autoUpdate);

        std::vector<std::string> channels;
        for (const char *pLabel : ChannelLabels) channels.push_back(i18n::tr(pLabel));
        pChannel_ = dropdown(channels, G_CALLBACK(onChoiceChanged));
        gtk_widget_set_size_request(pChannel_, 160, -1);
        addRow(card, settingRow(i18n::tr("Update channel"), "", pChannel_));
    }

    if (!isFlatpak()) {
        toggleRow(card, i18n::tr("Set TuxBlox as the default for Roblox protocols and files"), "",
                  &Settings::setDefaultHandler);
    }
}

void SettingsPage::buildEnvironment() {
    Card card;
    section(i18n::tr("Environment"), nullptr, card);

    std::vector<std::string> cards{automaticGpuLabel(gpus_)};
    for (size_t i = 0; i < gpus_.size(); ++i) {
        cards.push_back(std::to_string(i + 1) + ": " + gpus_[i].label);
    }
    pGpu_ = dropdown(cards, G_CALLBACK(onChoiceChanged));
    gtk_widget_set_size_request(pGpu_, 252, -1);
    addRow(card, settingRow(i18n::tr("Preferred graphics card"), "", pGpu_));

    toggleRow(card, i18n::tr("Enable VSync"),
              i18n::tr("Synchronize Roblox's frame rate limit with your monitor's refresh rate at the presentation level"),
              &Settings::vsync);
    toggleRow(card, i18n::tr("Parallel shader compilation"),
              i18n::tr("Compile Roblox's shaders using all the available cores on this system's processor"),
              &Settings::parallelShaderCompile);
    toggleRow(card, i18n::tr("GPU acceleration for web pages"),
              i18n::tr("Speed up the rendering of web panels using your graphics card"),
              &Settings::webviewGpu);
    toggleRow(card, i18n::tr("Virtual Desktop Mode"),
              i18n::tr("Run Roblox Studio in a separate window that acts as a desktop"), &Settings::virtualDesktop);
    toggleRow(card, i18n::tr("Use Wine file manager for Studio"), "", &Settings::wineFileDialog);

    std::vector<std::string> runtimes;
    for (const char *pLabel : DirectxRuntimeLabels) runtimes.push_back(pLabel);
    pDirectx_ = dropdown(runtimes, G_CALLBACK(onChoiceChanged));
    gtk_widget_set_size_request(pDirectx_, 160, -1);
    if (!dxvkUsable()) {
        gtk_widget_set_sensitive(pDirectx_, FALSE);
        gtk_widget_set_tooltip_text(
            pDirectx_, i18n::tr("This computer's graphics driver is too old for DXVK."));
    }
    addRow(card, settingRow(i18n::tr("DirectX Runtime"), "", pDirectx_));

    GtkWidget *pAdd = gtk_button_new_with_label("+");
    gtk_widget_add_css_class(pAdd, "tbx-btn-outline");
    gtk_widget_add_css_class(pAdd, "tbx-btn-sm");
    gtk_widget_set_tooltip_text(pAdd, i18n::tr("Add a variable"));
    g_signal_connect(pAdd, "clicked", G_CALLBACK(onEnvironmentAdd), this);
    addRow(card, settingRow(i18n::tr("Environment variables"), "", pAdd));

    pEnvironment_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(pEnvironment_, "tbx-nested-row");
    gtk_box_append(GTK_BOX(card.pBox), pEnvironment_);
}

void SettingsPage::addEnvironmentRow(const std::string &pair) {
    auto row = std::make_unique<EnvRow>();
    row->pOwner = this;

    row->pEntry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(row->pEntry), i18n::tr("VARIABLE=value"));
    gtk_widget_add_css_class(row->pEntry, "tbx-entry");
    gtk_widget_set_hexpand(row->pEntry, TRUE);
    gtk_editable_set_text(GTK_EDITABLE(row->pEntry), pair.c_str());
    g_signal_connect(row->pEntry, "changed", G_CALLBACK(onEnvironmentChanged), this);

    GtkWidget *pRemove = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(pRemove), iconImage(kAssetClose, kAssetCloseLen, 12));
    gtk_widget_add_css_class(pRemove, "flat");
    gtk_widget_set_valign(pRemove, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(pRemove, i18n::tr("Remove this variable"));
    g_signal_connect(pRemove, "clicked", G_CALLBACK(onEnvironmentRemove), row.get());

    row->pRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(row->pRow, "tbx-setting-row");
    gtk_box_append(GTK_BOX(row->pRow), row->pEntry);
    gtk_box_append(GTK_BOX(row->pRow), pRemove);

    gtk_box_append(GTK_BOX(pEnvironment_), row->pRow);
    envRows_.push_back(std::move(row));
}

void SettingsPage::seedEnvironmentRows(const std::string &envVars) {
    for (const auto &row : envRows_) gtk_box_remove(GTK_BOX(pEnvironment_), row->pRow);
    envRows_.clear();
    for (const std::string &pair : parseEnvPairs(envVars)) addEnvironmentRow(pair);
}

std::string SettingsPage::environmentText() const {
    std::vector<std::string> pairs;
    for (const auto &row : envRows_) {
        pairs.push_back(withoutSpaces(gtk_editable_get_text(GTK_EDITABLE(row->pEntry))));
    }
    return joinEnvPairs(pairs);
}

void SettingsPage::buildPrivacy() {
    GtkWidget *pLinks = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_append(GTK_BOX(pLinks), captionLink(i18n::tr("Privacy Policy"), "https://tuxblox.net/privacy"));
    gtk_box_append(GTK_BOX(pLinks), tbxLabel("\xC2\xB7", "tbx-footer"));
    gtk_box_append(GTK_BOX(pLinks), captionLink(i18n::tr("Terms of Use"), "https://tuxblox.net/terms"));

    Card card;
    section(i18n::tr("Privacy"), pLinks, card);

    toggleRow(card, i18n::tr("Always send crash reports"),
              i18n::tr("Send the session log and your versions when Roblox crashes"),
              &Settings::sendCrashReports);

    pDiscordChevron_ = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(pDiscordChevron_), iconImage(kAssetChevronDown, kAssetChevronDownLen, 14));
    gtk_widget_add_css_class(pDiscordChevron_, "tbx-chevron");
    g_signal_connect(pDiscordChevron_, "clicked", G_CALLBACK(onDiscordExpand), this);

    GtkWidget *pDiscordSwitch = gtk_switch_new();
    GtkWidget *pRight = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(pRight), pDiscordSwitch);
    gtk_box_append(GTK_BOX(pRight), pDiscordChevron_);

    GtkWidget *pRow = settingRow(i18n::tr("Enable Discord Rich Presence"),
                                 i18n::tr("Show what you're playing or editing on your Discord profile"), pRight);
    toggles_.push_back(std::make_unique<Toggle>(Toggle{this, &Settings::discordRpc, pDiscordSwitch}));
    g_signal_connect(pDiscordSwitch, "notify::active", G_CALLBACK(onToggled), toggles_.back().get());
    addRow(card, pRow);

    Card nested;
    nested.pBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(nested.pBox, "tbx-nested-row");
    pDiscordNested_ = nested.pBox;
    gtk_widget_set_visible(pDiscordNested_, FALSE);
    gtk_box_append(GTK_BOX(card.pBox), tbxRowSeparator());
    gtk_box_append(GTK_BOX(card.pBox), pDiscordNested_);

    GtkWidget *pJoin = toggleRow(nested, i18n::tr("Let people join your server"), "",
                                 &Settings::discordJoinButton);
    gtk_widget_set_margin_start(pJoin, 16);
    GtkWidget *pApi = toggleRow(nested, i18n::tr("Let games use the Rich Presence API"), "",
                                &Settings::discordGameStatus);
    gtk_widget_set_margin_start(pApi, 16);

    gtk_box_append(GTK_BOX(card.pBox), tbxRowSeparator());
    toggleRow(card, i18n::tr("Notify server location"),
              i18n::tr("Sends a notification about the server's location whenever you join a game server or a Team Create server"),
              &Settings::serverRegionNotify);
}

void SettingsPage::buildAdvanced() {
    Card card;
    section(i18n::tr("Advanced"), nullptr, card);
    toggleRow(card, i18n::tr("Debug Mode"),
              i18n::tr("Records much more information in session logs. Turn this on if you're reporting a bug."),
              &Settings::debugLogging);

    GtkWidget *pSize = tbxLabel("", "tbx-stat-label");
    pCacheSize_ = GTK_LABEL(pSize);
    pClearCache_ = gtk_button_new_with_label(i18n::tr("Clear cache"));
    gtk_widget_add_css_class(pClearCache_, "tbx-btn-outline");
    gtk_widget_add_css_class(pClearCache_, "tbx-btn-sm");
    g_signal_connect(pClearCache_, "clicked", G_CALLBACK(onClearCache), this);
    GtkWidget *pCache = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_box_append(GTK_BOX(pCache), pSize);
    gtk_box_append(GTK_BOX(pCache), pClearCache_);
    addRow(card, settingRow(i18n::tr("Clear client cache"),
                            i18n::tr("Removes Roblox's cached files. They're created again when needed."),
                            pCache));

    actionRow(card, i18n::tr("Open Registry Editor"), "", i18n::tr("Open"), "tbx-btn-outline",
              G_CALLBACK(onRegistryEditor), nullptr);
    actionRow(card, i18n::tr("Copy MCP Gateway Location"), "", i18n::tr("Copy"), "tbx-btn-outline",
              G_CALLBACK(onCopyMcpPath), nullptr);
}

void SettingsPage::buildDangerZone() {
    Card card;
    GtkWidget *pGroup = section(i18n::tr("Danger zone"), nullptr, card, "tbx-caption-danger");
    gtk_widget_add_css_class(card.pBox, "tbx-danger-card");

    actionRow(card, i18n::tr("Terminate Roblox"),
              i18n::tr("Force-kills any Roblox instance running under TuxBlox. Unsaved work will be lost."),
              i18n::tr("Terminate"), "tbx-btn-danger", G_CALLBACK(onTerminate), &pTerminate_);
    actionRow(card, i18n::tr("Reset the Runtime"),
              i18n::tr("Resets the virtual drive back to defaults. Your settings are kept, and Roblox is downloaded again on the next launch."),
              i18n::tr("Reset"), "tbx-btn-danger", G_CALLBACK(onWipe), &pWipe_);
    actionRow(card, i18n::tr("Uninstall Roblox"),
              i18n::tr("Removes every installed Roblox Player and Studio. TuxBlox and your settings are kept."),
              i18n::tr("Uninstall"), "tbx-btn-danger", G_CALLBACK(onUninstallRoblox), &pUninstallRoblox_);

    if (!isPackaged()) {
        actionRow(card, i18n::tr("Uninstall TuxBlox"), "",
                  i18n::tr("Uninstall"), "tbx-btn-uninstall-solid", G_CALLBACK(onUninstall), &pUninstall_);
    }

    pWipeError_ = errorLabel();
    gtk_box_append(GTK_BOX(pGroup), pWipeError_);
    pUninstallRobloxError_ = errorLabel();
    gtk_box_append(GTK_BOX(pGroup), pUninstallRobloxError_);
    if (!isPackaged()) {
        pUninstallError_ = errorLabel();
        gtk_box_append(GTK_BOX(pGroup), pUninstallError_);
    }
}

// GtkWidget *SettingsPage::buildUnsavedBar() {
    // GtkWidget *pLabel = tbxLabel("", "tbx-unsaved-text");
    // pUnsavedLabel_ = GTK_LABEL(pLabel);
    // gtk_widget_set_hexpand(pLabel, TRUE);
    // gtk_widget_set_valign(pLabel, GTK_ALIGN_CENTER);
    // gtk_label_set_xalign(GTK_LABEL(pLabel), 0.0f);

    // GtkWidget *pCancel = gtk_button_new_with_label(i18n::tr("Cancel"));
    // gtk_widget_add_css_class(pCancel, "tbx-btn-outline");
    // gtk_widget_add_css_class(pCancel, "tbx-btn-sm");
    // g_signal_connect(pCancel, "clicked", G_CALLBACK(onCancel), this);

    // GtkWidget *pSave = gtk_button_new_with_label(i18n::tr("Save"));
    // gtk_widget_add_css_class(pSave, "tbx-btn-primary");
    // gtk_widget_add_css_class(pSave, "tbx-btn-sm");
    // g_signal_connect(pSave, "clicked", G_CALLBACK(onSave), this);

    // pUnsavedBar_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    // gtk_widget_add_css_class(pUnsavedBar_, "tbx-unsaved-bar");
    // gtk_box_append(GTK_BOX(pUnsavedBar_), tbxDot(7, "tbx-dot-amber"));
    // gtk_box_append(GTK_BOX(pUnsavedBar_), pLabel);
    // gtk_box_append(GTK_BOX(pUnsavedBar_), pCancel);
    // gtk_box_append(GTK_BOX(pUnsavedBar_), pSave);
    // gtk_widget_set_visible(pUnsavedBar_, FALSE);
    // return pUnsavedBar_;
// }

void SettingsPage::onToggled(GObject *pSwitch, GParamSpec *, gpointer data) {
    auto *pToggle = static_cast<Toggle *>(data);
    SettingsPage &self = *pToggle->pOwner;
    if (self.seeding_) return;
    self.pending_.*(pToggle->pField) = gtk_switch_get_active(GTK_SWITCH(pSwitch));
    self.commit();
}

void SettingsPage::onChoiceChanged(GObject *pControl, GParamSpec *, gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    if (pSelf->seeding_) return;
    const guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(pControl));
    GtkWidget *pWidget = GTK_WIDGET(pControl);
    bool languageMoved = false;

    if (pWidget == pSelf->pTheme_ && selected < themeCount()) {
        pSelf->pending_.theme = Themes[selected];
        applyLauncherTheme(pSelf->pending_.theme);
    } else if (pWidget == pSelf->pLanguage_ && selected < pSelf->languageTags_.size()) {
        pSelf->pending_.language = pSelf->languageTags_[selected];
        languageMoved = pSelf->pending_.language != pSelf->app_.snapshot().settings.language;
    } else if (pWidget == pSelf->pChannel_ && selected < G_N_ELEMENTS(Channels)) {
        pSelf->pending_.channel = Channels[selected];
    } else if (pWidget == pSelf->pGpu_ && selected <= pSelf->gpus_.size()) {
        pSelf->pending_.gpu = selected == 0 ? "" : pSelf->gpus_[selected - 1].pciAddress;
    } else if (pWidget == pSelf->pDirectx_ && selected < directxRuntimeCount()) {
        pSelf->pending_.directxRuntime = DirectxRuntimes[selected];
    }
    pSelf->commit();
    if (languageMoved) {
        showNotice(pSelf->pRoot_, i18n::tr("Restart required"),
                   i18n::tr("The new language will be used the next time TuxBlox starts."));
    }
}

void SettingsPage::onEnvironmentChanged(GtkEditable *, gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    if (pSelf->seeding_) return;
    pSelf->pending_.envVars = pSelf->environmentText();
    if (pSelf->envTimer_ != 0) g_source_remove(pSelf->envTimer_);
    pSelf->envTimer_ = g_timeout_add(400, onEnvironmentSettled, pSelf);
}

gboolean SettingsPage::onEnvironmentSettled(gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    pSelf->envTimer_ = 0;
    pSelf->commit();
    return G_SOURCE_REMOVE;
}

void SettingsPage::onEnvironmentAdd(GtkButton *, gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    pSelf->addEnvironmentRow("");
    gtk_widget_grab_focus(pSelf->envRows_.back()->pEntry);
}

void SettingsPage::onEnvironmentRemove(GtkButton *, gpointer data) {
    auto *pRow = static_cast<SettingsPage::EnvRow *>(data);
    SettingsPage &self = *pRow->pOwner;
    gtk_box_remove(GTK_BOX(self.pEnvironment_), pRow->pRow);
    for (auto it = self.envRows_.begin(); it != self.envRows_.end(); ++it) {
        if (it->get() != pRow) continue;
        self.envRows_.erase(it);
        break;
    }
    if (self.envTimer_ != 0) {
        g_source_remove(self.envTimer_);
        self.envTimer_ = 0;
    }
    self.pending_.envVars = self.environmentText();
    self.commit();
}

void SettingsPage::commit() {
    Settings updated = app_.snapshot().settings;
    for (const auto &toggle : toggles_) updated.*(toggle->pField) = pending_.*(toggle->pField);
    updated.theme = pending_.theme;
    updated.language = pending_.language;
    updated.channel = pending_.channel;
    updated.gpu = pending_.gpu;
    updated.directxRuntime = pending_.directxRuntime;
    updated.envVars = pending_.envVars;
    pending_ = updated;
    app_.updateSettings(updated);
}

void SettingsPage::onDiscordExpand(GtkButton *, gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    const bool open = !gtk_widget_get_visible(pSelf->pDiscordNested_);
    gtk_widget_set_visible(pSelf->pDiscordNested_, open);
    gtk_button_set_child(GTK_BUTTON(pSelf->pDiscordChevron_),
                         open ? iconImage(kAssetChevronUp, kAssetChevronUpLen, 14)
                              : iconImage(kAssetChevronDown, kAssetChevronDownLen, 14));
}

// int SettingsPage::unsavedCount(const Settings &saved) {
    // int count = 0;
    // for (const auto &toggle : toggles_) {
        // if (pending_.*(toggle->pField) != saved.*(toggle->pField)) ++count;
    // }

    // const bool changed[] = {
        // pending_.theme != saved.theme,
        // pending_.language != saved.language,
        // pending_.channel != saved.channel,
        // pending_.gpu != saved.gpu,
        // pending_.envVars != saved.envVars,
    // };
    // for (bool differs : changed) {
        // if (differs) ++count;
    // }
    // return count;
// }

// void SettingsPage::refreshUnsaved() {
    // const int count = unsavedCount(app_.snapshot().settings);
    // gtk_widget_set_visible(pUnsavedBar_, count > 0);
    // if (count > 0) {
        // gtk_label_set_text(pUnsavedLabel_,
                           // i18n::trn("{} unsaved change", "{} unsaved changes", count).c_str());
    // }
// }

// void SettingsPage::onSave(GtkButton *, gpointer data) {
    // auto *pSelf = static_cast<SettingsPage *>(data);
    // const bool languageMoved = pSelf->pending_.language != pSelf->app_.snapshot().settings.language;
    // pSelf->app_.updateSettings(pSelf->pending_);
    // pSelf->refreshUnsaved();
    // if (languageMoved) {
        // showNotice(pSelf->pRoot_, i18n::tr("Restart required"),
                   // i18n::tr("The new language will be used the next time TuxBlox starts."));
    // }
// }

// void SettingsPage::onCancel(GtkButton *, gpointer data) {
    // auto *pSelf = static_cast<SettingsPage *>(data);
    // pSelf->seed(pSelf->app_.snapshot().settings);
    // applyLauncherTheme(pSelf->pending_.theme);
    // pSelf->refreshUnsaved();
// }

void SettingsPage::onRegistryEditor(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    if (pSelf->app_.openRegistryEditor()) return;
    showNotice(GTK_WIDGET(pButton), i18n::tr("Nothing to open yet"),
               i18n::tr("The virtual drive is built the first time you start Roblox."));
}

void SettingsPage::onCopyMcpPath(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    const std::string path = pSelf->app_.mcpGatewayPath();
    if (path.empty()) {
        showNotice(GTK_WIDGET(pButton), i18n::tr("Nothing to copy yet"),
                   i18n::tr("The Studio MCP gateway is not installed."));
        return;
    }
    gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(pButton)), path.c_str());
    showNotice(GTK_WIDGET(pButton), i18n::tr("Copied"), path);
}

void SettingsPage::onTerminate(GtkButton *pButton, gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    pSelf->terminateAwaited_ = true;
    pSelf->app_.requestTerminateProcesses();
    setButtonLabel(pButton, i18n::tr("Stopping…"));
    gtk_widget_set_sensitive(GTK_WIDGET(pButton), FALSE);
}

gboolean SettingsPage::onTerminateReset(gpointer data) {
    auto *pSelf = static_cast<SettingsPage *>(data);
    setButtonLabel(pSelf->pTerminate_, i18n::tr("Terminate"));
    gtk_widget_set_sensitive(GTK_WIDGET(pSelf->pTerminate_), TRUE);
    return G_SOURCE_REMOVE;
}

void SettingsPage::onWipe(GtkButton *pButton, gpointer data) {
    App *pApp = &static_cast<SettingsPage *>(data)->app_;
    confirmDestructive(GTK_WIDGET(pButton), i18n::tr("Reset the runtime?"),
                       i18n::tr("The virtual drive is built again from scratch. Your settings and engine settings are kept, and Roblox is downloaded again on the next launch."),
                       i18n::tr("Reset"), [pApp] { pApp->requestWipePrefix(); });
}

void SettingsPage::onUninstallRoblox(GtkButton *pButton, gpointer data) {
    App *pApp = &static_cast<SettingsPage *>(data)->app_;
    confirmDestructive(GTK_WIDGET(pButton), i18n::tr("Uninstall Roblox?"),
                       i18n::tr("Every installed Player and Studio is removed. Launching downloads Roblox again."),
                       i18n::tr("Uninstall"), [pApp] { pApp->requestUninstallRoblox(); });
}

void SettingsPage::onClearCache(GtkButton *pButton, gpointer data) {
    App *pApp = &static_cast<SettingsPage *>(data)->app_;
    confirmDestructive(GTK_WIDGET(pButton), i18n::tr("Clear the client cache?"),
                       i18n::tr("Roblox creates these files again when it needs them."),
                       i18n::tr("Clear cache"), [pApp] { pApp->requestClearClientCache(); });
}

void SettingsPage::onUninstall(GtkButton *pButton, gpointer data) {
    App *pApp = &static_cast<SettingsPage *>(data)->app_;
    confirmDestructive(GTK_WIDGET(pButton), i18n::tr("Uninstall TuxBlox?"),
                       i18n::tr("Removes the virtual drive, the shortcuts and TuxBlox itself."),
                       i18n::tr("Uninstall"), [pApp] { pApp->requestUninstall(); });
}

void SettingsPage::seed(const Settings &settings) {
    seeding_ = true;
    pending_ = settings;

    for (size_t i = 0; i < themeCount(); ++i) {
        if (settings.theme == Themes[i]) gtk_drop_down_set_selected(GTK_DROP_DOWN(pTheme_), i);
    }
    for (size_t i = 0; i < languageTags_.size(); ++i) {
        if (settings.language == languageTags_[i]) gtk_drop_down_set_selected(GTK_DROP_DOWN(pLanguage_), i);
    }
    if (!isFlatpak()) {
        for (size_t i = 0; i < G_N_ELEMENTS(Channels); ++i) {
            if (settings.channel == Channels[i]) gtk_drop_down_set_selected(GTK_DROP_DOWN(pChannel_), i);
        }
    }
    guint gpuIndex = 0;
    for (size_t i = 0; i < gpus_.size(); ++i) {
        if (!settings.gpu.empty() && gpus_[i].pciAddress == settings.gpu) gpuIndex = static_cast<guint>(i + 1);
    }
    gtk_drop_down_set_selected(GTK_DROP_DOWN(pGpu_), gpuIndex);

    guint runtimeIndex = 0;
    for (size_t i = 0; i < directxRuntimeCount(); ++i) {
        if (settings.directxRuntime == DirectxRuntimes[i]) runtimeIndex = static_cast<guint>(i);
    }
    // a machine without DXVK runs on wined3d whatever is stored
    if (!dxvkUsable()) runtimeIndex = 1;
    gtk_drop_down_set_selected(GTK_DROP_DOWN(pDirectx_), runtimeIndex);

    seedEnvironmentRows(settings.envVars);
    for (const auto &toggle : toggles_) {
        gtk_switch_set_active(GTK_SWITCH(toggle->pSwitch), settings.*(toggle->pField));
    }

    seeding_ = false;
    seeded_ = true;
}

void SettingsPage::update(const AppSnapshot &snap) {
    if (!seeded_) {
        seed(snap.settings);
        // refreshUnsaved();
    }

    if (!askedCacheSize_) {
        askedCacheSize_ = true;
        app_.requestClientCacheSize();
    }
    if (!snap.clientCacheError.empty()) {
        setLabelText(pCacheSize_, snap.clientCacheError);
    } else if (snap.clientCacheBytes) {
        setLabelText(pCacheSize_, formatBytes(*snap.clientCacheBytes));
    } else {
        setLabelText(pCacheSize_, i18n::tr("measuring"));
    }
    gtk_widget_set_sensitive(pClearCache_, snap.clientCacheBytes.value_or(0) > 0);

    gtk_widget_set_sensitive(GTK_WIDGET(pWipe_), !snap.wipePrefix.inProgress);
    setButtonLabel(pWipe_, snap.wipePrefix.inProgress ? i18n::tr("Resetting…") : i18n::tr("Reset"));
    showError(pWipeError_, snap.wipePrefix.errorMessage);

    gtk_widget_set_sensitive(GTK_WIDGET(pUninstallRoblox_), !snap.uninstallRoblox.inProgress);
    setButtonLabel(pUninstallRoblox_, snap.uninstallRoblox.inProgress ? i18n::tr("Removing…")
                                                                      : i18n::tr("Uninstall"));
    showError(pUninstallRobloxError_, snap.uninstallRoblox.errorMessage);

    if (!isPackaged()) {
        gtk_widget_set_sensitive(GTK_WIDGET(pUninstall_), !snap.uninstall.inProgress);
        setButtonLabel(pUninstall_, snap.uninstall.inProgress ? i18n::tr("Uninstalling…") : i18n::tr("Uninstall"));
        showError(pUninstallError_, snap.uninstall.errorMessage);
    }

    if (terminateAwaited_ && !snap.terminate.inProgress && snap.terminate.signalled >= 0) {
        terminateAwaited_ = false;
        setButtonLabel(pTerminate_, snap.terminate.signalled == 0
                                        ? i18n::tr("Nothing running")
                                        : i18n::trf("Stopped {0}", {std::to_string(snap.terminate.signalled)}));
        g_timeout_add(2500, onTerminateReset, this);
    }
}

} // namespace tuxblox
