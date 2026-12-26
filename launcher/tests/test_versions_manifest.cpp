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

#include "versions_manifest.h"

#include "mac_client.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using namespace tuxblox;

namespace {

constexpr LaunchTarget kDrive = LaunchTarget::Studio;

fs::path scratch(const char *name) {
    const fs::path root = fs::temp_directory_path() / name;
    fs::remove_all(root);
    fs::create_directories(root);
    return root;
}

void installVersion(const fs::path &root, const std::string &hash) {
    const fs::path dir = fs::path(prefixVersionsDir(root.string())) / hash;
    fs::create_directories(dir);
    std::ofstream(dir / targetExeName(kDrive)) << "stub";
}

void recordInRegistry(const fs::path &root, const std::string &hash) {
    fs::create_directories(root / "runtime" / "pfx");
    std::ofstream file(root / "runtime" / "pfx" / "user.reg", std::ios::app);
    file << "\n[Software\\\\ROBLOX Corporation\\\\Environments\\\\roblox-studio] 1794745963\n"
         << "\"baseHost\"=\"www.roblox.com\"\n"
         << "\"version\"=\"" << hash << "\"\n";
}

void installMacPlayer(const fs::path &root, const std::string &, const std::string &version) {
    const fs::path app =
        root / "runtime" / "prefix" / "root" / "Applications" / "Roblox.app";
    fs::create_directories(app / "Contents" / "MacOS");
    std::ofstream(app / "Contents" / "MacOS" / "RobloxPlayer") << "stub";
    std::ofstream plist(app / "Contents" / "Info.plist");
    plist << "<plist><dict>\n\t<key>CFBundleShortVersionString</key>\n\t<string>" << version
          << "</string>\n</dict></plist>\n";
}

const AppVersions &drive(const VersionsManifest &m) { return m.studio; }

bool lists(const AppVersions &av, const std::string &hash) {
    return std::any_of(av.installed.begin(), av.installed.end(),
                       [&](const InstalledVersion &v) { return v.hash == hash; });
}

void a_prefix_with_no_roblox_reports_nothing() {
    const fs::path root = scratch("tbx-ver-empty");
    const VersionsManifest m = loadInstalledVersions(root.string());
    assert(drive(m).installed.empty());
    assert(drive(m).activeHash.empty());
    assert(m.player.installed.empty());
    fs::remove_all(root);
}

void every_version_directory_is_listed() {
    const fs::path root = scratch("tbx-ver-list");
    installVersion(root, "version-one");
    installVersion(root, "version-two");
    const VersionsManifest m = loadInstalledVersions(root.string());
    assert(drive(m).installed.size() == 2);
    assert(lists(drive(m), "version-one") && lists(drive(m), "version-two"));
    fs::remove_all(root);
}

void a_version_installed_behind_our_back_appears_on_the_next_read() {
    const fs::path root = scratch("tbx-ver-manual");
    installVersion(root, "version-one");
    assert(drive(loadInstalledVersions(root.string())).installed.size() == 1);

    installVersion(root, "version-two");
    const VersionsManifest after = loadInstalledVersions(root.string());
    assert(drive(after).installed.size() == 2);
    assert(lists(drive(after), "version-two"));
    fs::remove_all(root);
}

void a_version_deleted_behind_our_back_disappears() {
    const fs::path root = scratch("tbx-ver-deleted");
    installVersion(root, "version-one");
    installVersion(root, "version-two");
    fs::remove_all(fs::path(prefixVersionsDir(root.string())) / "version-two");

    const VersionsManifest m = loadInstalledVersions(root.string());
    assert(drive(m).installed.size() == 1);
    assert(!lists(drive(m), "version-two"));
    fs::remove_all(root);
}

void the_version_roblox_records_is_the_active_one() {
    const fs::path root = scratch("tbx-ver-active");
    installVersion(root, "version-old");
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    installVersion(root, "version-new");
    recordInRegistry(root, "version-old");

    assert(drive(loadInstalledVersions(root.string())).activeHash == "version-old");
    fs::remove_all(root);
}

void the_newest_directory_is_active_when_roblox_records_nothing() {
    const fs::path root = scratch("tbx-ver-newest");
    installVersion(root, "version-old");
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    installVersion(root, "version-new");
    assert(drive(loadInstalledVersions(root.string())).activeHash == "version-new");
    fs::remove_all(root);
}

void a_recorded_version_that_is_gone_falls_back_to_the_newest() {
    const fs::path root = scratch("tbx-ver-stale");
    installVersion(root, "version-here");
    recordInRegistry(root, "version-deleted");
    assert(drive(loadInstalledVersions(root.string())).activeHash == "version-here");
    fs::remove_all(root);
}

void the_channel_comes_off_the_prefix() {
    const fs::path root = scratch("tbx-ver-channel");
    installVersion(root, "version-one");
    fs::create_directories(root / "runtime" / "pfx");
    {
        std::ofstream file(root / "runtime" / "pfx" / "user.reg");
        file << "WINE REGISTRY Version 2\n\n"
             << "[Software\\\\ROBLOX Corporation\\\\Environments\\\\roblox-studio] 1794745963\n"
             << "\"baseHost\"=\"www.roblox.com\"\n"
             << "\"version\"=\"version-one\"\n\n"
             << "[Software\\\\ROBLOX Corporation\\\\Environments\\\\RobloxStudio\\\\Channel] 1794836230\n"
             << "\"www.roblox.com\"=\"zcanary\"\n";
    }
    assert(drive(loadInstalledVersions(root.string())).installed.front().channel == "zcanary");
    fs::remove_all(root);
}

void an_unreadable_versions_directory_still_reports_what_roblox_recorded() {
    const fs::path root = scratch("tbx-ver-unreadable");
    installVersion(root, "version-one");
    recordInRegistry(root, "version-one");
    const fs::path dir = fs::path(prefixVersionsDir(root.string()));
    fs::permissions(dir, fs::perms::none);

    const VersionsManifest m = loadInstalledVersions(root.string());
    fs::permissions(dir, fs::perms::owner_all);

    assert(drive(m).installed.size() == 1);
    assert(drive(m).activeHash == "version-one");
    fs::remove_all(root);
}

void the_player_comes_from_the_mac_client_not_the_drive() {
    const fs::path root = scratch("tbx-ver-macplayer");
    installMacPlayer(root, "version-b1d67a8b6a484cff", "0.749.0.7491426");

    const fs::path stray = fs::path(prefixVersionsDir(root.string())) / "version-leftoverwindows";
    fs::create_directories(stray);
    std::ofstream(stray / targetExeName(LaunchTarget::Player)) << "stub";

    const VersionsManifest m = loadInstalledVersions(root.string());
    assert(m.player.installed.size() == 1);
    assert(m.player.activeHash == "0.749.0.7491426");
    assert(m.player.installed.front().versionString == "0.749.0.7491426");
    assert(!lists(m.player, "version-leftoverwindows"));
    fs::remove_all(root);
}

void a_player_with_no_mac_client_reports_nothing() {
    const fs::path root = scratch("tbx-ver-nomac");
    const VersionsManifest m = loadInstalledVersions(root.string());
    assert(m.player.installed.empty());
    assert(m.player.activeHash.empty());
    fs::remove_all(root);
}

void appVersionsFor_picks_the_right_half() {
    VersionsManifest m;
    m.player.activeHash = "p";
    m.studio.activeHash = "s";
    assert(appVersionsFor(m, LaunchTarget::Player).activeHash == "p");
    assert(appVersionsFor(m, LaunchTarget::Studio).activeHash == "s");
}

void newestAddedVersion_names_what_an_update_put_there() {
    const fs::path root = scratch("tbx-ver-added");
    installVersion(root, "version-before");
    const std::vector<std::string> before = scanPrefixVersions(root.string(), kDrive);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    installVersion(root, "version-after");
    const std::vector<std::string> after = scanPrefixVersions(root.string(), kDrive);

    assert(newestAddedVersion(root.string(), before, after) == "version-after");
    assert(newestAddedVersion(root.string(), after, after).empty());
    fs::remove_all(root);
}

// The layer links Roblox's data to <root>/RobloxStudio whatever the drive calls the account, and
// a drive holding more than one account folder used to send the scan to the wrong one.
void studio_is_found_when_the_account_folder_cannot_be_guessed() {
    const fs::path root = scratch("tbx-versions-two-accounts");
    const fs::path users = root / "runtime" / "pfx" / "drive_c" / "users";
    fs::create_directories(users / "someoneelse" / "AppData" / "Local");
    fs::create_directories(users / "alsonotyou" / "AppData" / "Local");

    const fs::path data = root / "RobloxStudio";
    const fs::path dir = data / "Versions" / "version-outside";
    fs::create_directories(dir);
    std::ofstream(dir / targetExeName(kDrive)) << "stub";
    fs::create_directory_symlink(data, users / "someoneelse" / "AppData" / "Local" / "Roblox");

    const VersionsManifest manifest = loadInstalledVersions(root.string());
    assert(manifest.studio.installed.size() == 1);
    assert(manifest.studio.installed.front().hash == "version-outside");
    fs::remove_all(root);
}

} // namespace

int main() {
    a_prefix_with_no_roblox_reports_nothing();
    every_version_directory_is_listed();
    a_version_installed_behind_our_back_appears_on_the_next_read();
    a_version_deleted_behind_our_back_disappears();
    the_version_roblox_records_is_the_active_one();
    the_newest_directory_is_active_when_roblox_records_nothing();
    a_recorded_version_that_is_gone_falls_back_to_the_newest();
    the_channel_comes_off_the_prefix();
    an_unreadable_versions_directory_still_reports_what_roblox_recorded();
    the_player_comes_from_the_mac_client_not_the_drive();
    a_player_with_no_mac_client_reports_nothing();
    appVersionsFor_picks_the_right_half();
    newestAddedVersion_names_what_an_update_put_there();
    studio_is_found_when_the_account_folder_cannot_be_guessed();
    std::printf("test_versions_manifest: all passed\n");
    return 0;
}
