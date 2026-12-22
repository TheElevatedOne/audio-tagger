#include "fetch.hpp"

#include <glib.h>

#include <chrono>
#include <map>
#include <mutex>
#include <thread>

#ifdef AT_HAVE_CURL
#include <curl/curl.h>
#endif

namespace at {

std::string userAgent() { return std::string("AudioTagger/") + AT_VERSION + " ( https://github.com/TheElevatedOne/audio-tagger )"; }

std::string urlEncode(const std::string& s) {
    gchar* r = g_uri_escape_string(s.c_str(), nullptr, FALSE);
    std::string o = r;
    g_free(r);
    return o;
}

#ifdef AT_HAVE_CURL

bool httpAvailable() { return true; }

namespace {

size_t writeCb(char* p, size_t size, size_t n, void* user) {
    static_cast<std::string*>(user)->append(p, size * n);
    return size * n;
}

std::string hostOf(const std::string& url) {
    size_t a = url.find("://");
    if (a == std::string::npos) return url;
    size_t b = url.find('/', a + 3);
    return url.substr(a + 3, b == std::string::npos ? std::string::npos : b - a - 3);
}

void throttle(const std::string& host, int minIntervalMs) {
    if (minIntervalMs <= 0) return;
    static std::mutex m;
    static std::map<std::string, std::chrono::steady_clock::time_point> last;
    std::unique_lock<std::mutex> lk(m);
    auto now = std::chrono::steady_clock::now();
    auto it = last.find(host);
    if (it != last.end()) {
        auto next = it->second + std::chrono::milliseconds(minIntervalMs);
        if (next > now) {
            lk.unlock();
            std::this_thread::sleep_until(next);
            lk.lock();
        }
    }
    last[host] = std::chrono::steady_clock::now();
}

}  // namespace

bool httpGetOnce(const std::string& url, std::string& out, std::string& err, const std::vector<std::string>& headers,
                 int minIntervalMs, long& code);

bool httpGet(const std::string& url, std::string& out, std::string& err, const std::vector<std::string>& headers,
             int minIntervalMs) {
    // Rate-limited services (MusicBrainz, Discogs) answer 503/429 when busy: back off and retry.
    for (int attempt = 0;; attempt++) {
        long code = 0;
        if (httpGetOnce(url, out, err, headers, minIntervalMs, code)) return true;
        if (!(code == 503 || code == 429) || attempt >= 2) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2000 * (attempt + 1)));
    }
}

bool httpGetOnce(const std::string& url, std::string& out, std::string& err, const std::vector<std::string>& headers,
                 int minIntervalMs, long& code) {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    throttle(hostOf(url), minIntervalMs);
    CURL* c = curl_easy_init();
    if (!c) {
        err = "Cannot initialise libcurl";
        return false;
    }
    out.clear();
    std::string ua = userAgent();
    struct curl_slist* hl = nullptr;
    for (const auto& h : headers) hl = curl_slist_append(hl, h.c_str());
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, ua.c_str());
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 40L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, writeCb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    CURLcode r = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    curl_slist_free_all(hl);
    if (r != CURLE_OK) {
        err = std::string("Error connecting to server: ") + curl_easy_strerror(r);
        return false;
    }
    if (code >= 400) {
        err = code == 503 ? "The server is busy (HTTP 503), please try again later: " + url
                          : "HTTP " + std::to_string(code) + " for " + url;
        return false;
    }
    return true;
}

#else

bool httpAvailable() { return false; }

bool httpGet(const std::string& url, std::string&, std::string& err, const std::vector<std::string>&, int) {
    err = "This build has no network support (built without libcurl): " + url;
    return false;
}

#endif

}  // namespace at
