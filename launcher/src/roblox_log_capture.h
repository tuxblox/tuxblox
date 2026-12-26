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
#include <ctime>
#include <string>
#include <vector>

namespace tuxblox {

// The logs this session wrote, picked out of a folder that also holds other sessions' logs, earlier
// runs' logs and files that are not logs at all. A name is the only reliable evidence: every
// modification time in the folder moves while any session is running.
std::vector<std::string> selectSessionLogFiles(const std::vector<std::string>& names,
                                               std::time_t sessionStart, bool player);

// The log file names the layer announced in this session's own capture, in creation order. Only the last part of each path. Empty for a capture that announces none.
std::vector<std::string> announcedLogFileNames(const std::string& capturedLogPath);

// The same announcements, each as the layer spelled it. A Wine target names a path inside the virtual drive, the macOS client names one on the host, so a caller that needs to open the file has to tell them apart.
std::vector<std::string> announcedLogPaths(const std::string& capturedLogPath);

// Every log this session announced, ready to open, in the order they were named. Taken from the announcements rather than by searching a directory, because only the session itself knows which logs are its own, and the macOS client does not write where the Wine one does. Roblox and the parts it loads each announce their own, and which one carries what is Roblox's to change, so the caller follows all of them rather than guessing by name. The crash reporter's is the one exception, since its contents are a fault report rather than a session.
std::vector<std::string> announcedClientLogPaths(const std::string& installDir, const std::string& capturedLogPath);

// The layer's rbxlogfile marker, shared so the test cannot drift from it.
extern const char* const kCreatedLogFileLine;

std::string robloxLogsDir(const std::string& installDir);

std::vector<std::string> appendRobloxSessionLogs(const std::string& installDir, std::time_t sessionStart,
                                                  const std::string& destLogPath, bool player);

// Removes the logs appendRobloxSessionLogs() copied, so a session leaves one file holding both halves instead of two holding the same lines. Every name is checked against this target once more before it goes, because losing somebody else's log is far worse than leaving a copy behind.
int removeAppendedRobloxLogs(const std::string& installDir, const std::vector<std::string>& appended,
                             bool player);

} // namespace tuxblox
