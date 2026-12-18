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

#include "crash_report.h"
#include "FlagManager.h"
#include "packaged_form.h"
#include "release_file.h"
#include "release_stamp.h"
#include "user_agent.h"
#include "ca_bundle.h"
#include "i18n.h"
#include <cctype>
#include <cstdio>
#include <ctime>
#include <curl/curl.h>
#include <fstream>
#include <sstream>

namespace tuxblox {

namespace {

constexpr const char* kTelemetryUrl = "https://telemetry.tuxblox.net/report";
// Matches the server's own accepted-body cap (see the telemetry.js module) --
// keeping the client cap in sync avoids uploading data the server will just
// reject.
constexpr long kMaxLogTailBytes = 1 * 1024 * 1024;

std::string isoTimestampUtc() {
    std::time_t t = std::time(nullptr);
    std::tm tmBuf{};
    gmtime_r(&t, &tmBuf);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmBuf);
    return buf;
}

constexpr size_t kMaxResponseBytes = 8 * 1024;

size_t curlCollectResponse(char* ptr, size_t size, size_t nmemb, void* userdata) {
    const size_t bytes = size * nmemb;
    auto* body = static_cast<std::string*>(userdata);
    if (body->size() + bytes <= kMaxResponseBytes) body->append(ptr, bytes);
    return bytes;
}

std::string referenceIdFrom(const std::string& body) {
    const auto parsed = nlohmann::json::parse(body, nullptr, false);
    if (!parsed.is_object()) return "";
    const auto found = parsed.find("reference_id");
    if (found == parsed.end() || !found->is_string()) return "";
    const std::string id = found->get<std::string>();
    if (id.empty() || id.size() > 64) return "";
    for (unsigned char c : id) {
        if (!std::isalnum(c) && c != '-') return "";
    }
    return id;
}

} // namespace

std::string readLogTail(const std::string& path, long maxBytes) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return "";

    std::streamoff size = file.tellg();
    std::streamoff start = size > maxBytes ? size - maxBytes : 0;
    file.seekg(start);

    std::ostringstream buf;
    buf << file.rdbuf();
    return buf.str();
}

bool namesASecret(const std::string& name) {
    std::string upper;
    for (char c : name) upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    for (const char* word : {"ROBLOSECURITY", "SECRET", "TOKEN", "PASSWORD", "PASSWD", "PWD",
                             "CREDENTIAL", "COOKIE", "AUTH", "PRIVATE", "APIKEY", "API_KEY",
                             "BEARER"}) {
        if (upper.find(word) != std::string::npos) return true;
    }
    return false;
}

nlohmann::json envVarsJson(const std::string& envVars) {
    nlohmann::json out = nlohmann::json::object();
    for (const std::string& pair : parseEnvPairs(envVars)) {
        if (out.size() >= 32) break;
        const size_t eq = pair.find('=');
        if (eq == 0 || eq > 64) continue;
        const std::string name = pair.substr(0, eq);
        if (!std::isalpha(static_cast<unsigned char>(name[0])) && name[0] != '_') continue;
        if (name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") !=
            std::string::npos) continue;
        out[name] = namesASecret(name) ? std::string("<redacted>") : pair.substr(eq + 1, 256);
    }
    return out;
}

bool isFastFlagShaped(const std::string& name) {
    static const char* const kPrefixes[] = {"FFlag", "DFFlag", "SFFlag", "FInt", "DFInt",
                                            "SFInt", "FString", "DFString", "FLog", "DFLog"};
    bool known = false;
    for (const char* prefix : kPrefixes) known = known || name.rfind(prefix, 0) == 0;
    if (!known || name.size() > 96) return false;
    return name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") ==
           std::string::npos;
}

nlohmann::json fastFlagsJson(const std::vector<FastFlag>& flags, int& dropped) {
    nlohmann::json out = nlohmann::json::object();
    for (const FastFlag& flag : flags) {
        if (out.size() >= 64 || !isFastFlagShaped(flag.name)) {
            ++dropped;
            continue;
        }
        const bool stringFlag = flag.name.rfind("FString", 0) == 0 || flag.name.rfind("DFString", 0) == 0;
        out[flag.name] = stringFlag ? std::string("<string>") : flag.value.substr(0, 32);
    }
    return out;
}

nlohmann::json tuxbloxFlagsJson() {
    nlohmann::json out = nlohmann::json::object();
    for (const auto& [name, value] : resolvedFlags()) {
        switch (value.type) {
        case FlagType::Bool: out[name] = value.boolean; break;
        case FlagType::Int: out[name] = value.integer; break;
        case FlagType::String:
        case FlagType::Raw: out[name] = "<string>"; break;
        }
    }
    return out;
}

nlohmann::json buildReportJson(const CrashReport& report, const std::string& timestampIso) {
    const SystemInfo& system = report.systemInfo;
    const Settings& settings = report.settings;

    nlohmann::json j;
    j["schema_version"] = 2;
    j["timestamp"] = timestampIso;
    j["target"] = report.target == LaunchTarget::Player ? "player" : "studio";
    j["root_privileges"] = system.hasRootPrivileges;
    j["session_seconds"] = report.sessionSeconds;

    j["tuxblox"]["release"] = releaseVersion().empty() ? "Unknown" : releaseVersion();
    j["tuxblox"]["launcher_version"] = report.launcherVersion;
    j["tuxblox"]["compat_version"] = report.compatVersion.empty() ? "Unknown" : report.compatVersion;
    j["tuxblox"]["channel"] = settings.channel;
    j["tuxblox"]["packaging"] = packagedFormName();
    j["tuxblox"]["flags"] = tuxbloxFlagsJson();

    j["system_information"]["os"] = system.os;
    j["system_information"]["arch"] = hostArch();
    j["system_information"]["display_server"] = system.displayServer;
    j["system_information"]["desktop_environment"] = system.desktopEnvironment;

    j["hardware_information"]["gpu"] = system.gpu;

    j["roblox_info"]["player_version"] = "Unknown";
    j["roblox_info"]["studio_version"] = "Unknown";

    int droppedFlags = 0;
    j["settings"]["tuxblox"]["channel"] = settings.channel;
    j["settings"]["tuxblox"]["gpu"] = settings.gpu;
    j["settings"]["tuxblox"]["language"] = settings.language;
    j["settings"]["tuxblox"]["theme"] = settings.theme;
    j["settings"]["tuxblox"]["vsync"] = settings.vsync;
    j["settings"]["tuxblox"]["parallel_shader_compile"] = settings.parallelShaderCompile;
    j["settings"]["tuxblox"]["webview_gpu"] = settings.webviewGpu;
    j["settings"]["tuxblox"]["virtual_desktop"] = settings.virtualDesktop;
    j["settings"]["tuxblox"]["wine_file_dialog"] = settings.wineFileDialog;
    j["settings"]["tuxblox"]["debug_logging"] = settings.debugLogging;
    j["settings"]["tuxblox"]["env_vars"] = envVarsJson(settings.envVars);
    j["settings"]["tuxblox"]["fast_flags"]["player"] =
        fastFlagsJson(settings.fastFlags.player, droppedFlags);
    j["settings"]["tuxblox"]["fast_flags"]["studio"] =
        fastFlagsJson(settings.fastFlags.studio, droppedFlags);
    j["settings"]["tuxblox"]["fast_flags_dropped"] = droppedFlags;
    j["settings"]["engine"] = nlohmann::json::object();

    j["sync_mode"] = "Unknown";
    j["tuxblox_exit_code"] = report.tuxbloxExitCode;
    j["roblox_exit_code"] =
        report.robloxExitCode ? nlohmann::json(*report.robloxExitCode) : nlohmann::json(nullptr);

    j["log"]["bytes"] = nullptr;
    j["log"]["truncated"] = false;
    j["log"]["fault_lines"] = nlohmann::json::array();
    return j;
}

ReportResult uploadCrashReport(const CrashReport& report) {
    CURL* curl = curl_easy_init();
    if (!curl) return {};
    tuxblox::applyCaBundle(curl);

    std::string jsonBody = buildReportJson(report, isoTimestampUtc()).dump();
    std::string logTail = readLogTail(report.logPath, kMaxLogTailBytes);

    // multipart/form-data, not a JSON body -- the log travels as an actual
    // file part instead of being escaped into a JSON string field.
    curl_mime* mime = curl_mime_init(curl);

    curl_mimepart* dataPart = curl_mime_addpart(mime);
    curl_mime_name(dataPart, "data");
    curl_mime_type(dataPart, "application/json");
    curl_mime_data(dataPart, jsonBody.c_str(), jsonBody.size());

    curl_mimepart* logPart = curl_mime_addpart(mime);
    curl_mime_name(logPart, "logfile");
    curl_mime_filename(logPart, "log.txt");
    curl_mime_type(logPart, "text/plain");
    curl_mime_data(logPart, logTail.c_str(), logTail.size());

    curl_easy_setopt(curl, CURLOPT_URL, kTelemetryUrl);
    applyFlaggedHttpVersion(curl, kTelemetryUrl);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, userAgent().c_str());
    curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
    std::string responseBody;
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlCollectResponse);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);

    const CURLcode outcome = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    curl_mime_free(mime);
    curl_easy_cleanup(curl);

    if (outcome == CURLE_OPERATION_TIMEDOUT) return {ReportOutcome::Timeout, ""};
    if (outcome == CURLE_COULDNT_RESOLVE_HOST || outcome == CURLE_COULDNT_RESOLVE_PROXY) {
        return {ReportOutcome::Offline, ""};
    }
    if (outcome != CURLE_OK) return {ReportOutcome::Unknown, ""};
    if (status == 429) return {ReportOutcome::RateLimited, ""};
    if (status >= 500 && status < 600) return {ReportOutcome::ServerError, ""};
    if (status != 200) return {ReportOutcome::Unknown, ""};
    return {ReportOutcome::Sent, referenceIdFrom(responseBody)};
}

static std::string reportFailureBody(ReportOutcome outcome) {
    switch (outcome) {
    case ReportOutcome::RateLimited:
        return i18n::tr("Failed to send the bug report because you are currently being rate limited by the "
                        "server. Please try again later.");
    case ReportOutcome::ServerError:
        return i18n::tr("Failed to send the bug report due to a server error. This is most likely not an "
                        "issue on your side. Please try again later.");
    case ReportOutcome::Timeout:
        return i18n::tr("Failed to send the bug report because the server took too long to respond. Please "
                        "try again later.");
    default:
        return i18n::tr("Failed to send the bug report because of an unknown error. Please try again later.");
    }
}

ReportMessage reportResultMessage(const ReportResult& result) {
    if (result.outcome != ReportOutcome::Sent) {
        return {i18n::tr("Failed to Send Bug Report"), reportFailureBody(result.outcome)};
    }
    return {i18n::tr("Bug Report Sent"),
            i18n::trf("Bug report has been sent successfully. Thanks for helping TuxBlox.\n"
                      "Reference ID: {0}",
                      {result.referenceId})};
}

bool telemetryReachable() {
    CURL* curl = curl_easy_init();
    if (!curl) return false;
    tuxblox::applyCaBundle(curl);

    curl_easy_setopt(curl, CURLOPT_URL, kTelemetryUrl);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, userAgent().c_str());
    curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);

    const CURLcode outcome = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    return outcome == CURLE_OK;
}

} // namespace tuxblox
