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

#include "FlagManager.h"

#include "ca_bundle.h"
#include "json.hpp"
#include "tuxblox_default_flags.h"
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <curl/curl.h>

namespace tuxblox {

namespace {

constexpr std::array<const char*, 2> kPrefixes = {{"tuxblox", "tbx"}};

constexpr std::array<const char*, 4> kLocalOnly = {{
    "tuxbloxDisableUpdater",
    "tuxbloxBypassSystemRequirements",
    "tbxFlagDisableUpdater",
    "tbxFlagBypassSystemRequirements",
}};

bool startsWith(const std::string& name, const char* prefix) {
    const std::string p = prefix;
    return name.size() > p.size() && name.compare(0, p.size(), p) == 0;
}

} // namespace

bool isFlagName(const std::string& name) {
    for (const char* prefix : kPrefixes) {
        if (startsWith(name, prefix)) return true;
    }
    return false;
}

bool isLocalOnlyFlag(const std::string& name) {
    for (const char* local : kLocalOnly) {
        if (name == local) return true;
    }
    return false;
}

FlagTable parseFlagJson(const std::string& json, bool fromServer) {
    FlagTable table;
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(json);
    } catch (const nlohmann::json::exception& failure) {
        if (!json.empty()) {
            fprintf(stderr, "TuxBlox: ignoring flags that are not valid JSON (%s)\n", failure.what());
        }
        return table;
    }
    if (!parsed.is_object()) {
        fprintf(stderr, "TuxBlox: ignoring flags that are not a JSON object\n");
        return table;
    }

    for (auto it = parsed.begin(); it != parsed.end(); ++it) {
        if (!isFlagName(it.key())) {
            fprintf(stderr, "TuxBlox: ignoring \"%s\": it is not one of TuxBlox's flags\n",
                    it.key().c_str());
            continue;
        }
        if (fromServer && isLocalOnlyFlag(it.key())) {
            fprintf(stderr, "TuxBlox: ignoring the flag \"%s\" from the server: it can only be "
                            "set on this machine\n", it.key().c_str());
            continue;
        }

        FlagValue value;
        if (it->is_boolean()) {
            value.type = FlagType::Bool;
            value.boolean = it->get<bool>();
        } else if (it->is_string()) {
            value.type = FlagType::String;
            value.text = it->get<std::string>();
        } else if (it->is_number_integer() &&
                   !(it->is_number_unsigned() &&
                     it->get<uint64_t>() > static_cast<uint64_t>(INT64_MAX))) {
            value.type = FlagType::Int;
            value.integer = it->get<int64_t>();
        } else {
            fprintf(stderr, "TuxBlox: ignoring the flag \"%s\" because its value doesnt match "
                            "the type\n", it.key().c_str());
            continue;
        }
        table[it.key()] = value;
    }
    return table;
}

FlagTable parseEnvironmentFlags() {
    FlagTable table;
    for (char **entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        const std::string text = *entry;
        const std::size_t equals = text.find('=');
        if (equals == std::string::npos) continue;

        const std::string name = text.substr(0, equals);
        if (!isFlagName(name)) continue;

        FlagValue value;
        value.type = FlagType::Raw;
        value.text = text.substr(equals + 1);
        table[name] = value;
    }
    return table;
}

void mergeFlagsOver(FlagTable& base, const FlagTable& higher) {
    for (const auto& entry : higher) base[entry.first] = entry.second;
}


namespace {

bool hostEndsWith(const std::string& host, const char* suffix) {
    const std::string tail = suffix;
    return host.size() >= tail.size() &&
           host.compare(host.size() - tail.size(), tail.size(), tail) == 0;
}

std::string hostOf(const std::string& url) {
    const std::string::size_type scheme = url.find("://");
    if (scheme == std::string::npos) return std::string();
    const std::string::size_type start = scheme + 3;
    const std::string::size_type end = url.find_first_of("/?#", start);
    std::string host = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
    const std::string::size_type at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    const std::string::size_type colon = host.rfind(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    for (char& c : host) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return host;
}

} // namespace

HttpDestination httpDestinationFor(const std::string& url) {
    const std::string host = hostOf(url);
    if (hostEndsWith(host, "rbxcdn.com")) return HttpDestination::RobloxCdn;
    if (hostEndsWith(host, "tuxblox.net") && host.compare(0, 5, "setup") == 0) {
        return HttpDestination::TuxbloxCdn;
    }
    return HttpDestination::Other;
}

void applyFlaggedHttpVersion(void* curl, const std::string& url) {
    if (curl == nullptr) return;
    std::string asked;
    switch (httpDestinationFor(url)) {
        case HttpDestination::RobloxCdn: asked = flagString("tuxbloxHttpProtocolRbxCdn"); break;
        case HttpDestination::TuxbloxCdn: asked = flagString("tuxbloxHttpProtocolCdn"); break;
        case HttpDestination::Other: asked = flagString("tuxbloxHttpProtocolOther"); break;
    }
    long version = 0;
    if (asked == "1.0") version = CURL_HTTP_VERSION_1_0;
    else if (asked == "1.1") version = CURL_HTTP_VERSION_1_1;
    else if (asked == "2") version = CURL_HTTP_VERSION_2TLS;
    else if (asked == "3") version = CURL_HTTP_VERSION_3;
    if (version == 0) return;
    curl_easy_setopt(static_cast<CURL*>(curl), CURLOPT_HTTP_VERSION, version);
}


namespace {

const char* const kConfigBase = "https://config.tuxblox.net";
const char* const kFallbackUserAgent = "TuxBlox";
constexpr long kMaxBody = 64 * 1024;

struct Pending {
    std::mutex mutex;
    std::condition_variable done;
    bool finished = false;
    std::string body;
};

struct State {
    FlagTable table;
    std::shared_ptr<Pending> pending;
    std::string installDir;
    int timeoutSeconds = 5;
    bool sealed = false;
    bool initialised = false;
};

std::mutex& stateMutex() {
    static std::mutex m;
    return m;
}

State& state() {
    static State s;
    return s;
}

FlagTable defaultTable() {
    return parseFlagJson(kTuxBloxDefaultFlagsJson, false);
}

size_t writeToString(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    if (out->size() + size * nmemb > static_cast<size_t>(kMaxBody)) return 0;
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

std::string curlFetch(const std::string& url, int timeoutSeconds, const std::string& agent) {
    CURL* curl = curl_easy_init();
    if (!curl) return {};
    std::string body;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    applyCaBundle(curl);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str());
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(timeoutSeconds));
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2TLS);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeoutSeconds));
    const CURLcode result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    if (result != CURLE_OK || status < 200 || status >= 300) return {};
    return body;
}

std::string readFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

void sealLocked(State& s) {
    if (s.sealed) return;
    s.sealed = true;

    if (s.pending) {
        std::unique_lock<std::mutex> lock(s.pending->mutex);
        s.pending->done.wait_until(lock, std::chrono::system_clock::now() + std::chrono::seconds(s.timeoutSeconds),
                                   [&] { return s.pending->finished; });
        if (s.pending->finished && !s.pending->body.empty()) {
            mergeFlagsOver(s.table, parseFlagJson(s.pending->body, true));
        }
    }
    if (!s.installDir.empty()) {
        const std::string override = readFile(s.installDir + "/flags.json");
        if (!override.empty()) mergeFlagsOver(s.table, parseFlagJson(override, false));
    }
    mergeFlagsOver(s.table, parseEnvironmentFlags());
}

std::optional<FlagValue> lookup(const std::string& name) {
    std::lock_guard<std::mutex> lock(stateMutex());
    State& s = state();
    if (s.table.empty() && !s.sealed) s.table = defaultTable();
    sealLocked(s);
    auto it = s.table.find(name);
    if (it == s.table.end()) return std::nullopt;
    return it->second;
}

} // namespace

FlagTable resolvedFlags() {
    std::lock_guard<std::mutex> lock(stateMutex());
    State& s = state();
    if (s.table.empty() && !s.sealed) s.table = defaultTable();
    sealLocked(s);
    return s.table;
}

const char* flagArch() {
#if defined(__aarch64__)
    return "arm64";
#else
    return "x86_64";
#endif
}

std::string clientFlagsUrl(const std::string& channel, const std::string& arch) {
    return std::string(kConfigBase) + "/v1/tuxblox/client/" + channel + "/" + arch + "/flags";
}

void resetFlags() {
    std::lock_guard<std::mutex> lock(stateMutex());
    State& s = state();
    s.table.clear();
    s.pending.reset();
    s.installDir.clear();
    s.sealed = false;
    s.initialised = false;
}

void initFlags(const std::string& installDir, const std::string& channel,
               bool isRecordedRelease, int timeoutSeconds,
               FlagFetch fetch, const std::string& baseUrl, const std::string& userAgent) {
    std::lock_guard<std::mutex> lock(stateMutex());
    State& s = state();
    if (s.initialised || s.sealed) {
        fprintf(stderr, "TuxBlox: flags are already loaded; this call is ignored\n");
        return;
    }
    s.initialised = true;
    s.table = defaultTable();
    s.installDir = installDir;
    s.timeoutSeconds = timeoutSeconds > 0 ? timeoutSeconds : 5;
    s.sealed = false;
    s.pending.reset();

    if (!isRecordedRelease) return;

    (void)caBundlePath();

    const std::string base = baseUrl.empty() ? kConfigBase : baseUrl;
    const std::string url = base + "/v1/tuxblox/client/" + channel + "/" + flagArch() + "/flags";
    auto pending = std::make_shared<Pending>();
    s.pending = pending;
    const std::string agent = userAgent.empty() ? kFallbackUserAgent : userAgent;
    FlagFetch run = fetch ? fetch
                          : FlagFetch([agent](const std::string& target, int seconds) {
                                return curlFetch(target, seconds, agent);
                            });

    std::thread([pending, run, url, seconds = s.timeoutSeconds] {
        std::string body;
        try {
            body = run(url, seconds);
        } catch (...) {
        }
        {
            std::lock_guard<std::mutex> guard(pending->mutex);
            pending->body = std::move(body);
            pending->finished = true;
        }
        pending->done.notify_all();
    }).detach();
}

bool asBool(const FlagValue& value) {
    if (value.type == FlagType::Bool) return value.boolean;
    return value.type == FlagType::Raw && (value.text == "true" || value.text == "1");
}

int64_t asInt(const FlagValue& value) {
    if (value.type == FlagType::Int) return value.integer;
    if (value.type != FlagType::Raw) return 0;
    try {
        std::size_t used = 0;
        const int64_t parsed = std::stoll(value.text, &used);
        return used == value.text.size() ? parsed : 0;
    } catch (...) {
        return 0;
    }
}

std::string asString(const FlagValue& value) {
    if (value.type == FlagType::String || value.type == FlagType::Raw) return value.text;
    return std::string();
}

bool flagBool(const std::string& name) {
    const std::optional<FlagValue> value = lookup(name);
    return value && asBool(*value);
}

bool flagBoolOffline(const std::string& installDir, const std::string& name) {
    FlagTable table = defaultTable();
    if (!installDir.empty()) {
        mergeFlagsOver(table, parseFlagJson(readFile(installDir + "/flags.json"), false));
    }
    mergeFlagsOver(table, parseEnvironmentFlags());
    const auto found = table.find(name);
    return found != table.end() && asBool(found->second);
}

int64_t flagInt(const std::string& name) {
    const std::optional<FlagValue> value = lookup(name);
    return value ? asInt(*value) : 0;
}

std::string flagString(const std::string& name) {
    const std::optional<FlagValue> value = lookup(name);
    return value ? asString(*value) : std::string();
}

} // namespace tuxblox
