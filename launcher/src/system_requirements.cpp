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

#include "system_requirements.h"
#include "FlagManager.h"
#include "i18n.h"
#include "install_paths.h"
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

namespace tuxblox {

namespace {

bool g_vulkanRunsDxvk = true;

// The published floors, as documented at tuxblox.net/docs.
constexpr int kMinimumKernelMajor = 3;
constexpr int kMinimumKernelMinor = 17;
const char* const kMinimumNvidiaDriver = "418.49.04";
const char* const kVulkanLibrary = "libvulkan.so.1";

// Dot-separated numbers, stopping at anything that is not one -- a kernel release carries a distribution
// suffix ("6.14.2-arch1-1") and a driver version does not, so both end up as just their numbers.
std::vector<int> versionParts(const std::string& text) {
    std::vector<int> parts;
    size_t at = 0;
    while (at < text.size()) {
        if (text[at] < '0' || text[at] > '9') break;
        int value = 0;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
            value = value * 10 + (text[at] - '0');
            ++at;
        }
        parts.push_back(value);
        if (at < text.size() && text[at] == '.') {
            ++at;
            continue;
        }
        break;
    }
    return parts;
}

int partAt(const std::vector<int>& parts, size_t index) {
    return index < parts.size() ? parts[index] : 0;
}

std::string readWholeFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return "";
    std::ostringstream out;
    out << file.rdbuf();
    return out.str();
}

struct MiniInstanceCreateInfo {
    uint32_t sType;
    const void* pNext;
    uint32_t flags;
    const void* pApplicationInfo;
    uint32_t enabledLayerCount;
    const char* const* ppEnabledLayerNames;
    uint32_t enabledExtensionCount;
    const char* const* ppEnabledExtensionNames;
};

// returns 0 when some device reports Vulkan 1.3 or newer
int probeVulkanInChild() {
    void* pLib = dlopen(kVulkanLibrary, RTLD_LAZY | RTLD_LOCAL);
    if (pLib == nullptr) return 1;

    using CreateFn = int32_t (*)(const MiniInstanceCreateInfo*, const void*, void**);
    using EnumerateFn = int32_t (*)(void*, uint32_t*, void**);
    using PropertiesFn = void (*)(void*, void*);

    auto create = reinterpret_cast<CreateFn>(dlsym(pLib, "vkCreateInstance"));
    auto enumerate = reinterpret_cast<EnumerateFn>(dlsym(pLib, "vkEnumeratePhysicalDevices"));
    auto properties = reinterpret_cast<PropertiesFn>(dlsym(pLib, "vkGetPhysicalDeviceProperties"));
    if (create == nullptr || enumerate == nullptr || properties == nullptr) return 1;

    MiniInstanceCreateInfo info{};
    info.sType = 1;
    void* pInstance = nullptr;
    if (create(&info, nullptr, &pInstance) != 0 || pInstance == nullptr) return 1;

    uint32_t count = 0;
    if (enumerate(pInstance, &count, nullptr) != 0 || count == 0) return 1;
    if (count > 16) count = 16;
    void* devices[16] = {};
    if (enumerate(pInstance, &count, devices) != 0) return 1;

    for (uint32_t at = 0; at < count; ++at) {
        // apiVersion is the first field of the properties struct in every Vulkan
        alignas(8) unsigned char buffer[2048];
        std::memset(buffer, 0, sizeof(buffer));
        properties(devices[at], buffer);

        uint32_t version = 0;
        std::memcpy(&version, buffer, sizeof(version));
        const uint32_t major = (version >> 22) & 0x7F;
        const uint32_t minor = (version >> 12) & 0x3FF;
        if (major > 1 || (major == 1 && minor >= 3)) return 0;
    }
    return 1;
}

// a driver that hangs or faults must not take the launcher with it
bool vulkanDevicesReach13() {
    const pid_t child = fork();
    if (child < 0) return true;
    if (child == 0) {
        alarm(10);
        _exit(probeVulkanInChild());
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool canLoadLibrary(const char* pName) {
    void* pHandle = dlopen(pName, RTLD_LAZY | RTLD_LOCAL);
    if (pHandle == nullptr) return false;
    dlclose(pHandle);
    return true;
}

} // namespace

bool kernelIsOlderThan(const std::string& release, int major, int minor) {
    const std::vector<int> parts = versionParts(release);
    // One number alone is not a kernel version -- "6" could be 6.0 or 6.99, so it proves nothing.
    if (parts.size() < 2) return false;
    if (parts[0] != major) return parts[0] < major;
    return parts[1] < minor;
}

std::string nvidiaDriverVersion(const std::string& procContent) {
    const size_t eol = procContent.find('\n');
    const std::string line = procContent.substr(0, eol == std::string::npos ? procContent.size() : eol);
    if (line.find("NVRM version") == std::string::npos) return "";

    // The first word that is nothing but digits and dots, because the open and the proprietary module
    // put a different number of words in front of the version.
    std::istringstream words(line);
    std::string word;
    while (words >> word) {
        if (word.find('.') == std::string::npos) continue;
        if (word.find_first_not_of("0123456789.") != std::string::npos) continue;
        if (versionParts(word).size() >= 2) return word;
    }
    return "";
}

bool versionIsOlder(const std::string& version, const std::string& minimum) {
    const std::vector<int> have = versionParts(version);
    const std::vector<int> want = versionParts(minimum);
    if (have.empty() || want.empty()) return false;

    const size_t count = have.size() > want.size() ? have.size() : want.size();
    for (size_t i = 0; i < count; ++i) {
        const int a = partAt(have, i);
        const int b = partAt(want, i);
        if (a != b) return a < b;
    }
    return false;
}

std::vector<UnmetRequirement> unmetRequirements(const SystemFacts& facts) {
    std::vector<UnmetRequirement> unmet;

    if (kernelIsOlderThan(facts.kernelRelease, kMinimumKernelMajor, kMinimumKernelMinor)) {
        const std::string floor = std::to_string(kMinimumKernelMajor) + "." + std::to_string(kMinimumKernelMinor);
        unmet.push_back({i18n::trf("Linux {0} or newer", {floor}), facts.kernelRelease});
    }

    // Only when there is an NVIDIA driver to read. Mesa does not publish its version anywhere TuxBlox
    // can read without glxinfo installed, so an AMD or Intel machine is never held to a driver floor.
    const std::string nvidia = nvidiaDriverVersion(facts.nvidiaProcContent);
    if (!nvidia.empty() && versionIsOlder(nvidia, kMinimumNvidiaDriver)) {
        unmet.push_back({i18n::trf("NVIDIA driver {0} or newer", {kMinimumNvidiaDriver}), nvidia});
    }

    if (!facts.vulkanLoadable) {
        unmet.push_back({i18n::tr("A graphics driver with Vulkan support"), ""});
    }

    return unmet;
}

SystemFacts collectSystemFacts() {
    SystemFacts facts;

    utsname name{};
    if (uname(&name) == 0) facts.kernelRelease = name.release;

    facts.nvidiaProcContent = readWholeFile("/proc/driver/nvidia/version");
    // Opened, not used: this asks whether a Vulkan driver is installed at all, which is cheap. Creating
    // an instance to ask whether it works would mean loading the graphics driver into the launcher.
    facts.vulkanLoadable = canLoadLibrary(kVulkanLibrary);
    facts.vulkanRunsDxvk = facts.vulkanLoadable && vulkanDevicesReach13();
    g_vulkanRunsDxvk = facts.vulkanRunsDxvk;

    return facts;
}

bool bypassesSystemRequirements() {
    std::string dir;
    try {
        dir = installDir();
    } catch (...) {
    }
    return flagBoolOffline(dir, "tuxbloxBypassSystemRequirements");
}

bool vulkanRunsDxvk() { return g_vulkanRunsDxvk; }

std::string unsupportedSystemMessage(const std::vector<UnmetRequirement>& unmet) {
    if (unmet.empty()) return "";

    std::string message = i18n::tr("TuxBlox needs:");
    message += "\n";
    for (const UnmetRequirement& item : unmet) {
        message += "\n\xE2\x80\xA2 " + item.requirement;
        if (!item.found.empty()) {
            message += " \xE2\x80\x94 " + i18n::trf("this computer has {0}", {item.found});
        }
    }
    message += "\n\n";
    message += i18n::tr("See tuxblox.net/docs for the full requirements.");
    return message;
}

} // namespace tuxblox
