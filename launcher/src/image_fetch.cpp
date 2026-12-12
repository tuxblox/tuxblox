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

#include "image_fetch.h"

#include <curl/curl.h>

#include <cstring>
#include <string>

namespace tuxblox {

namespace {

struct Sink {
    std::string body;
    std::size_t cap = 0;
};

std::size_t writeCapped(char* data, std::size_t size, std::size_t count, void* userData) {
    auto* pSink = static_cast<Sink*>(userData);
    const std::size_t bytes = size * count;
    if (!appendCapped(pSink->body, data, bytes, pSink->cap)) return 0;
    return bytes;
}

bool looksLikeImageBody(const std::string& body) {
    if (body.rfind("\x89PNG\r\n\x1a\n", 0) == 0) return true;
    if (body.rfind("\xff\xd8\xff", 0) == 0) return true;
    if (body.rfind("GIF8", 0) == 0) return true;
    return body.size() > 12 && body.rfind("RIFF", 0) == 0 && body.compare(8, 4, "WEBP") == 0;
}

} // namespace

bool imageBytes(const std::string& body) { return looksLikeImageBody(body); }

bool imageUrlAllowed(const std::string& url) {
    if (url.size() < 9 || url.size() > 2048) return false;
    if (url.rfind("https://", 0) != 0) return false;
    for (const unsigned char c : url) {
        if (c < 0x21 || c == 0x7f) return false;
    }
    return true;
}

bool appendCapped(std::string& into, const char* data, std::size_t size, std::size_t cap) {
    if (size > cap || into.size() > cap - size) return false;
    into.append(data, size);
    return true;
}

std::string fetchImage(const std::string& url, std::size_t cap) {
    if (!imageUrlAllowed(url) || cap == 0) return std::string();

    CURL* pCurl = curl_easy_init();
    if (pCurl == nullptr) return std::string();

    Sink sink;
    sink.cap = cap;

    curl_easy_setopt(pCurl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(pCurl, CURLOPT_WRITEFUNCTION, writeCapped);
    curl_easy_setopt(pCurl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(pCurl, CURLOPT_USERAGENT, "TuxBlox");
    curl_easy_setopt(pCurl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(pCurl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(pCurl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(pCurl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(pCurl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(pCurl, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(pCurl, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(cap));
    curl_easy_setopt(pCurl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(pCurl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(pCurl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(pCurl, CURLOPT_ACCEPT_ENCODING, "");

    const CURLcode code = curl_easy_perform(pCurl);
    long status = 0;
    curl_easy_getinfo(pCurl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(pCurl);

    if (code != CURLE_OK || status != 200) return std::string();
    if (!imageBytes(sink.body)) return std::string();
    return sink.body;
}

} // namespace tuxblox
