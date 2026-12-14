#include "update.hpp"

#include <cstdio>

namespace update {

namespace {

// The string value after "key": in GitHub's JSON, starting at from. Escapes
// are left as they are: tags and URLs have none worth decoding.
std::string valueAfter(const std::string &json, const std::string &key, size_t from, size_t &at)
{
    const std::string quoted = "\"" + key + "\"";
    at = json.find(quoted, from);
    if (at == std::string::npos) return "";
    size_t i = json.find(':', at + quoted.size());
    if (i == std::string::npos) return "";
    i = json.find('"', i);
    if (i == std::string::npos) return "";
    const size_t end = json.find('"', i + 1);
    if (end == std::string::npos) return "";
    at = end;
    return json.substr(i + 1, end - i - 1);
}

bool numbers(std::string text, int v[3])
{
    if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.erase(0, 1);
    v[0] = v[1] = v[2] = 0;
    return std::sscanf(text.c_str(), "%d.%d.%d", &v[0], &v[1], &v[2]) >= 2;
}

} // namespace

bool parse(const std::string &json, Release &release)
{
    size_t at = 0;
    std::string tag = valueAfter(json, "tag_name", 0, at);
    int v[3];
    if (tag.empty() || !numbers(tag, v)) return false;
    release.version = std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]);
    release.vpkUrl.clear();
    for (size_t from = 0;;) {
        const std::string url = valueAfter(json, "browser_download_url", from, at);
        if (url.empty()) break;
        from = at;
        const std::string tail = "/EXPVITA.vpk";
        if (url.size() > tail.size() && url.compare(url.size() - tail.size(), tail.size(), tail) == 0 &&
            url.compare(0, 19, "https://github.com/") == 0) {
            release.vpkUrl = url;
            break;
        }
    }
    return !release.vpkUrl.empty();
}

bool newer(const std::string &a, const std::string &b)
{
    int x[3], y[3];
    if (!numbers(a, x) || !numbers(b, y)) return false;
    for (int i = 0; i < 3; ++i) {
        if (x[i] != y[i]) return x[i] > y[i];
    }
    return false;
}

std::string appVer(const std::string &version)
{
    int v[3];
    if (!numbers(version, v)) return "";
    char text[16];
    std::snprintf(text, sizeof(text), "%02d.%02d", v[0], v[1] * 10 + v[2]);
    return text;
}

} // namespace update
