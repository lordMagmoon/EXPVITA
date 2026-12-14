#include "store.hpp"

#include "alive.hpp"
#include "fs_util.hpp"
#include "http.hpp"
#include "sha1.hpp"
#include "tls.hpp"

#include <curl/curl.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <mutex>
#include <unordered_map>

namespace store {

namespace {

std::mutex authorsMutex;
std::map<std::string, std::string> aliveAuthors;

std::string lower(std::string text)
{
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool startsWith(const std::string &text, const char *prefix)
{
    return text.compare(0, std::char_traits<char>::length(prefix), prefix) == 0;
}

void sortByDownloads(std::vector<catalog::Entry> &apps)
{
    std::stable_sort(apps.begin(), apps.end(), [](const catalog::Entry &a, const catalog::Entry &b) {
        return a.downloads > b.downloads;
    });
}

} // namespace

bool excluded(const catalog::Entry &app)
{
    const std::string id = lower(app.titleId), name = lower(app.name);
    return id == "pkgj00000" || id == "pkgi00000" || name == "pkgj" || name == "pkgi" ||
           startsWith(name, "pkgj ") || startsWith(name, "pkgi ");
}

bool read(Source source, const std::string &text, std::vector<catalog::Entry> &apps)
{
    if (source == Source::PSVitaAlive) {
        std::lock_guard<std::mutex> lock(authorsMutex);
        if (!alive::parse(text, aliveAuthors, apps)) return false;
    } else if (!catalog::parse(text, apps)) {
        return false;
    }
    const char *label = source == Source::VitaHomebrewDB ? "VitaHomebrewDB"
                        : source == Source::NeoVitaDB    ? "NeoVitaDB"
                                                         : "PSVitaAlive";
    const char *iconBase = source == Source::VitaHomebrewDB ? IconBase
                           : source == Source::NeoVitaDB    ? NeoIconBase
                                                            : "";
    for (catalog::Entry &e : apps) {
        e.sources = label;
        if (!e.icon.empty() && !startsWith(e.icon, "https://") && !startsWith(e.icon, "http://")) {
            // A bare file name is the catalog's own icon folder.
            e.icon = *iconBase ? std::string(iconBase) + e.icon : "";
        }
    }
    // Only what can be installed from here: a link to the app itself.
    apps.erase(std::remove_if(apps.begin(), apps.end(),
                              [](const catalog::Entry &e) {
                                  return !startsWith(e.url, "https://") || e.name.empty() ||
                                         excluded(e);
                              }),
               apps.end());
    sortByDownloads(apps);
    return true;
}

bool load(Source source, const std::string &url, const std::string &cacheFile,
          const std::string &caFile, std::vector<catalog::Entry> &apps, std::string &error,
          bool &fromCache)
{
    std::string json;
    fromCache = false;
    std::string netError;
    if (http::getToString(url, json, caFile, 16u << 20, netError) && read(source, json, apps)) {
        fs::writeFile(cacheFile, json);
    } else if (fs::readFile(cacheFile, json) && read(source, json, apps)) {
        fromCache = true;
    } else {
        error = netError.empty() ? "catalog" : netError;
        return false;
    }
    return true;
}

void loadAliveAuthors(const std::string &cacheFile, const std::string &caFile, bool network)
{
    std::string json, error;
    if (network && http::getToString(alive::AuthorsUrl, json, caFile, 8u << 20, error)) {
        fs::writeFile(cacheFile, json);
    } else if (!fs::readFile(cacheFile, json)) {
        return;
    }
    auto names = alive::parseAuthors(json);
    std::lock_guard<std::mutex> lock(authorsMutex);
    aliveAuthors.swap(names);
}

int compareVersions(const std::string &a, const std::string &b)
{
    auto numbers = [](const std::string &text) {
        std::vector<long> out;
        for (size_t i = 0; i < text.size();) {
            if (std::isdigit(static_cast<unsigned char>(text[i]))) {
                size_t end = i;
                while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end]))) ++end;
                out.push_back(std::strtol(text.substr(i, std::min<size_t>(end - i, 9)).c_str(), nullptr, 10));
                i = end;
            } else {
                ++i;
            }
        }
        return out;
    };
    const auto x = numbers(a), y = numbers(b);
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        const long p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p < q ? -1 : 1;
    }
    // "1.0" against "" (no version): the one that has a version is newer.
    if (x.empty() != y.empty()) return x.empty() ? -1 : 1;
    return 0;
}

std::string keyOf(const catalog::Entry &app)
{
    std::string id;
    for (char c : app.titleId) {
        if (std::isalnum(static_cast<unsigned char>(c))) id += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    if (id.size() == 9) return id;
    std::string name;
    for (char c : app.name) {
        if (std::isalnum(static_cast<unsigned char>(c))) name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return "n:" + name;
}

std::vector<catalog::Entry> merge(const std::vector<std::vector<catalog::Entry>> &lists)
{
    std::vector<catalog::Entry> out;
    std::unordered_map<std::string, size_t> byKey;
    auto fill = [](std::string &mine, const std::string &theirs) {
        if (mine.empty()) mine = theirs;
    };
    auto mirror = [](const std::string &url) { return url.find("archive.org/") != std::string::npos; };
    for (const auto &list : lists) {
        for (const catalog::Entry &app : list) {
            const std::string key = keyOf(app);
            const auto found = byKey.find(key);
            if (found == byKey.end()) {
                byKey.emplace(key, out.size());
                out.push_back(app);
                continue;
            }
            catalog::Entry &have = out[found->second];
            const int newer = compareVersions(app.version, have.version);
            if (newer > 0 || (newer == 0 && mirror(have.url) && !mirror(app.url))) {
                have.url = app.url;
                have.version = app.version.empty() ? have.version : app.version;
                if (newer > 0 || have.date.empty()) have.date = app.date;
                if (app.size) have.size = app.size;
            }
            fill(have.titleId, app.titleId);
            fill(have.author, app.author);
            fill(have.description, app.description);
            fill(have.icon, app.icon);
            fill(have.requirements, app.requirements);
            fill(have.genres, app.genres);
            fill(have.status, app.status);
            fill(have.page, app.page);
            fill(have.source, app.source);
            fill(have.id, app.id);
            if (have.data.empty() && !app.data.empty()) {
                have.data = app.data;
                have.dataSize = app.dataSize;
            }
            if (have.type == catalog::Type::Other || app.type == catalog::Type::Port) have.type = app.type;
            have.downloads = std::max(have.downloads, app.downloads);
            if (have.sources.find(app.sources) == std::string::npos) have.sources += " · " + app.sources;
        }
    }
    sortByDownloads(out);
    return out;
}

std::string safeName(const std::string &name)
{
    std::string out;
    for (unsigned char c : name) {
        if (std::isalnum(c) || c == ' ' || c == '-' || c == '_') out += static_cast<char>(c);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? "HOMEBREW" : out.substr(0, 48);
}

std::vector<std::string> ebootFolders(const std::vector<std::string> &entries)
{
    std::vector<std::string> folders;
    for (const std::string &entry : entries) {
        const size_t slash = entry.find_last_of('/');
        const std::string name = slash == std::string::npos ? entry : entry.substr(slash + 1);
        std::string lower = name;
        for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "eboot.pbp") {
            folders.push_back(slash == std::string::npos ? "" : entry.substr(0, slash));
        }
    }
    // Longest first, so a game inside another's folder is matched as itself.
    std::sort(folders.begin(), folders.end(),
              [](const std::string &a, const std::string &b) { return a.size() > b.size(); });
    return folders;
}

std::string pspPlace(const std::vector<std::string> &ebootFolders, const std::string &entry,
                     const std::string &fallback)
{
    for (const std::string &folder : ebootFolders) {
        if (folder.empty()) {
            return fallback + "/" + entry; // EBOOT.PBP at the top
        }
        if (entry.size() > folder.size() + 1 && entry.compare(0, folder.size(), folder) == 0 &&
            entry[folder.size()] == '/') {
            const size_t slash = folder.find_last_of('/');
            const std::string game = slash == std::string::npos ? folder : folder.substr(slash + 1);
            return game + entry.substr(folder.size());
        }
    }
    return ""; // not part of any game (readme files and the like)
}

Icons::Icons(std::string folder, std::string caFile)
    : folder_(std::move(folder)), caFile_(std::move(caFile))
{
    fs::makeDirectories(folder_);
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 256 * 1024);
    started_ = pthread_create(&thread_, &attributes, loop, this) == 0;
    pthread_attr_destroy(&attributes);
}

Icons::~Icons()
{
    stop_ = true;
    if (started_) pthread_join(thread_, nullptr);
}

std::string Icons::localName(const std::string &url)
{
    uint8_t digest[20];
    sha1::hash(url.data(), url.size(), digest);
    static const char hex[] = "0123456789abcdef";
    std::string name;
    for (int i = 0; i < 10; ++i) {
        name += hex[digest[i] >> 4];
        name += hex[digest[i] & 15];
    }
    return name + ".png";
}

std::string Icons::file(const std::string &icon)
{
    if (!startsWith(icon, "https://")) return "";
    std::lock_guard<std::mutex> lock(mutex_);
    if (ready_.count(icon)) return folder_ + "/" + localName(icon);
    if (asked_.insert(icon).second) {
        queue_.push_back(icon);
    }
    return "";
}

void *Icons::loop(void *self)
{
    Icons &icons = *static_cast<Icons *>(self);
    CURL *curl = nullptr;
    const net::Trust trust(icons.caFile_);
    while (!icons.stop_) {
        std::string icon;
        {
            std::lock_guard<std::mutex> lock(icons.mutex_);
            if (!icons.queue_.empty()) {
                icon = icons.queue_.back(); // newest first: what is on the screen
                icons.queue_.pop_back();
            }
        }
        if (icon.empty()) {
            usleep(30 * 1000);
            continue;
        }
        const std::string path = icons.folder_ + "/" + localName(icon);
        bool ok = fs::fileExists(path);
        if (!ok) {
            if (curl == nullptr) curl = curl_easy_init();
            std::string body;
            if (curl != nullptr) {
                body.clear();
                curl_easy_setopt(curl, CURLOPT_URL, icon.c_str());
                curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
                curl_easy_setopt(curl, CURLOPT_USERAGENT, "EXPVITA");
                curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
                curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
                curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
                curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
                                 +[](char *data, size_t size, size_t count, void *out) -> size_t {
                                     auto &text = *static_cast<std::string *>(out);
                                     if (text.size() > (2u << 20)) return 0;
                                     text.append(data, size * count);
                                     return size * count;
                                 });
                curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
                trust.use(curl);
                long status = 0;
                if (curl_easy_perform(curl) == CURLE_OK) {
                    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
                }
                ok = status == 200 && body.compare(0, 4, "\x89PNG") == 0 &&
                     fs::writeFile(path + ".part", body) && fs::renameFile(path + ".part", path);
            }
        }
        if (ok) {
            std::lock_guard<std::mutex> lock(icons.mutex_);
            icons.ready_.insert(icon);
        }
    }
    if (curl != nullptr) curl_easy_cleanup(curl);
    return nullptr;
}

} // namespace store
