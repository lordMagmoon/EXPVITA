#pragma once

// The homebrew store: VitaHomebrewDB (DrDecki, MIT), the catalog that
// carries VitaDB's list on (Vita and PSP homebrew), read from its GitHub
// repository. Apps are installed from their authors' own release links.

#include "catalog.hpp"

#include <pthread.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace store {

constexpr const char *VitaListUrl =
    "https://raw.githubusercontent.com/DrDecki/VitaHomebrewDB/main/apps.json";
constexpr const char *PspListUrl =
    "https://raw.githubusercontent.com/DrDecki/VitaHomebrewDB/main/psp_apps.json";
constexpr const char *IconBase =
    "https://raw.githubusercontent.com/DrDecki/VitaHomebrewDB/main/icons/";

// A catalog file, from the network or (when that fails) the copy kept in
// cacheFile from the last time. Sorted by downloads, most first.
bool load(const std::string &url, const std::string &cacheFile, const std::string &caFile,
          std::vector<catalog::Entry> &apps, std::string &error, bool &fromCache);

// For a PSP homebrew archive: where an entry goes under ux0:pspemu/PSP/GAME,
// or "" to leave it out. Every folder holding an EBOOT.PBP is a game, kept
// under its own name; an EBOOT.PBP at the top goes in a folder named
// fallback.
std::string pspPlace(const std::vector<std::string> &ebootFolders, const std::string &entry,
                     const std::string &fallback);

// The folders (inside the archive) that hold an EBOOT.PBP; "" for the top.
std::vector<std::string> ebootFolders(const std::vector<std::string> &entries);

// A name that is safe as a folder: letters, digits, space, - and _.
std::string safeName(const std::string &name);

// App icons, fetched on a thread of their own and kept in a folder.
class Icons {
public:
    Icons(std::string folder, std::string caFile);
    ~Icons();
    // The icon's file once it is on the card, "" while it is not (asked for).
    std::string file(const std::string &icon);

private:
    static void *loop(void *self);
    std::string folder_, caFile_;
    std::mutex mutex_;
    std::deque<std::string> queue_;
    std::set<std::string> ready_, asked_;
    pthread_t thread_{};
    bool started_ = false;
    std::atomic<bool> stop_{false};
};

} // namespace store
