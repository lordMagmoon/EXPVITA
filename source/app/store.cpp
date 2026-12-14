#include "store.hpp"

#include "fs_util.hpp"
#include "http.hpp"
#include "tls.hpp"

#include <curl/curl.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>

namespace store {

bool load(const std::string &url, const std::string &cacheFile, const std::string &caFile,
          std::vector<catalog::Entry> &apps, std::string &error, bool &fromCache)
{
    std::string json;
    fromCache = false;
    std::string netError;
    if (http::getToString(url, json, caFile, 16u << 20, netError) && catalog::parse(json, apps)) {
        fs::writeFile(cacheFile, json);
    } else if (fs::readFile(cacheFile, json) && catalog::parse(json, apps)) {
        fromCache = true;
    } else {
        error = netError.empty() ? "catalog" : netError;
        return false;
    }
    // Only what can be installed from here: a link to the app itself.
    apps.erase(std::remove_if(apps.begin(), apps.end(),
                              [](const catalog::Entry &e) {
                                  return e.url.compare(0, 8, "https://") != 0 || e.name.empty();
                              }),
               apps.end());
    std::stable_sort(apps.begin(), apps.end(), [](const catalog::Entry &a, const catalog::Entry &b) {
        return a.downloads > b.downloads;
    });
    return true;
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

std::string Icons::file(const std::string &icon)
{
    if (icon.empty() || icon.find('/') != std::string::npos || icon.find("..") != std::string::npos) {
        return "";
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (ready_.count(icon)) return folder_ + "/" + icon;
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
        const std::string path = icons.folder_ + "/" + icon;
        bool ok = fs::fileExists(path);
        if (!ok) {
            if (curl == nullptr) curl = curl_easy_init();
            std::string body;
            if (curl != nullptr) {
                const std::string url = std::string(IconBase) + icon;
                curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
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
