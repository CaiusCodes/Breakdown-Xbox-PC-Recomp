// breakdown-recomp patch: the parts of F1 > Check for updates both hosts share: the GitHub release JSON read by name,
// version numbers compared, the update source. Windows downloads and installs in update.cpp, Linux in
// platform/linux/update_linux.cpp.
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "app/app.h"
#include "app/update.h"
#include "core/log.h"

namespace app {

namespace {

// the numbers of a version: v0.5.1 -> 0 5 1; up to '+', ' ' or '-' (v0.4+21 (abc) -> 0 4)
std::vector<int> Numbers(const std::string& v) {
    std::vector<int> out;
    size_t p = 0;
    while (p < v.size() && (v[p] == 'v' || v[p] == 'V')) p++;
    while (p < v.size() && v[p] >= '0' && v[p] <= '9') {
        int n = 0;
        while (p < v.size() && v[p] >= '0' && v[p] <= '9') n = n * 10 + (v[p++] - '0');
        out.push_back(n);
        if (p < v.size() && v[p] == '.') p++;
        else break;
    }
    return out;
}

}  // namespace

std::string CurrentVersion() { return kGame.version ? Utf8(kGame.version) : std::string(); }

bool NewerVersion(const std::string& tag, const std::string& current) {
    std::vector<int> a = Numbers(tag), b = Numbers(current);
    if (a.empty()) return false;
    size_t n = std::max(a.size(), b.size());
    a.resize(n);
    b.resize(n);
    return a > b;
}

namespace release {

// the string after "key": at or after from; empty when missing. Escapes are undone (\/ and \" in URLs and tags).
std::string JsonString(const std::string& json, const char* key, size_t from, size_t* end) {
    std::string quoted = std::string("\"") + key + "\"";
    for (size_t at = json.find(quoted, from); at != std::string::npos; at = json.find(quoted, at + 1)) {
        size_t p = at + quoted.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) p++;
        if (p >= json.size() || json[p] != ':') continue;
        p++;
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) p++;
        if (p >= json.size() || json[p] != '"') continue;
        std::string out;
        for (p++; p < json.size() && json[p] != '"'; p++) {
            if (json[p] == '\\' && p + 1 < json.size()) p++;
            out += json[p];
        }
        if (end) *end = p;
        return out;
    }
    return {};
}

// the first name in names that a browser_download_url ends in (/name), that URL
std::string AssetUrl(const std::string& json, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        std::string suffix = std::string("/") + name;
        size_t at = 0;
        for (;;) {
            std::string url = JsonString(json, "browser_download_url", at, &at);
            if (url.empty()) break;
            if (url.size() > suffix.size() && url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0)
                return url;
        }
    }
    return {};
}

// the "size" of the asset object holding url (GitHub puts it before browser_download_url), 0 when not found
uint64_t AssetSize(const std::string& json, const std::string& url) {
    std::string escaped;  // GitHub writes URLs with plain slashes; a JSON writer may escape them
    size_t at = json.find("\"" + url + "\"");
    if (at == std::string::npos) {
        for (char c : url) {
            if (c == '/') escaped += '\\';
            escaped += c;
        }
        at = json.find("\"" + escaped + "\"");
    }
    if (at == std::string::npos) return 0;
    size_t open = json.rfind('{', at), size = json.rfind("\"size\"", at);
    if (size == std::string::npos || open == std::string::npos || size < open) return 0;
    size_t p = json.find(':', size);
    if (p == std::string::npos) return 0;
    p++;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) p++;
    uint64_t n = 0;
    while (p < json.size() && json[p] >= '0' && json[p] <= '9') n = n * 10 + uint64_t(json[p++] - '0');
    return n;
}

// the release's own html_url (it comes before the author's in GitHub's answer), only a github.com release page
std::string PageUrl(const std::string& json) {
    std::string page = JsonString(json, "html_url");
    return page.rfind("https://github.com/", 0) == 0 && page.find("/releases/") != std::string::npos ? page : "";
}

std::string ApiUrl() {
    if (const char* url = std::getenv("BREAKDOWN_UPDATE_URL"); url && *url) return url;
    if (!kGame.update_repo || !*kGame.update_repo) return {};
    return std::string("https://api.github.com/repos/") + kGame.update_repo + "/releases/latest";
}

bool VersionChecks() {
    struct Case {
        const char *tag, *current;
        bool newer;
    };
    for (const Case& c : {Case{"v0.5", "v0.4+21 (4c75c3d)", true}, Case{"v0.4", "v0.4+21 (4c75c3d)", false},
                          Case{"v0.4.1", "v0.4", true}, Case{"v0.4", "v0.4.1", false}, Case{"v1.0", "v0.10", true},
                          Case{"v0.10", "v0.9", true}, Case{"v0.5", "build 4c75c3d", true}, Case{"latest", "v0.4", false},
                          Case{"v0.5.0", "v0.5", false}})
        if (NewerVersion(c.tag, c.current) != c.newer) {
            LOGR("update: version check wrong: %s against %s", c.tag, c.current);
            return false;
        }
    // the asset lookups on a small answer shaped like GitHub's
    const std::string json =
        R"({"html_url":"https://github.com/o/r/releases/tag/v9","tag_name":"v9","assets":[{"url":"x","size":12,)"
        R"("browser_download_url":"https://github.com/o/r/releases/download/v9/Breakdown-Windows-x64.zip"},)"
        R"({"size": 345,"browser_download_url":"https:\/\/github.com\/o\/r\/releases\/download\/v9\/)"
        R"(Breakdown-Linux-x64.tar.gz"}]})";
    std::string linux_url = AssetUrl(json, {"Breakdown-Linux-x64.tar.gz"});
    if (linux_url != "https://github.com/o/r/releases/download/v9/Breakdown-Linux-x64.tar.gz" ||
        AssetSize(json, linux_url) != 345 ||
        AssetSize(json, AssetUrl(json, {"Breakdown-Windows-x64.zip", "Breakdown.zip"})) != 12 ||
        !AssetUrl(json, {"Breakdown.zip"}).empty() || PageUrl(json) != "https://github.com/o/r/releases/tag/v9") {
        LOGR("update: release JSON check wrong");
        return false;
    }
    LOGR("update: version checks passed");
    return true;
}

}  // namespace release

}  // namespace app
