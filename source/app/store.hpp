#pragma once

// The homebrew store: three community catalogs read as one list.
//  - VitaHomebrewDB (DrDecki, MIT): Vita and PSP homebrew, with download counts.
//  - NeoVitaDB (robin994): carries the VitaDB list on.
//  - PS Vita Alive Store (VegettoSan, CC BY 4.0): ports and what each app needs.
// Apps are installed from the links the catalogs give. Only homebrew: the
// two PKG downloaders for commercial games (PKGj, PKGi) are left out.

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
constexpr const char *NeoIconBase =
    "https://raw.githubusercontent.com/robin994/NeoVitaDB-Catalog/main/icons_vita/";

// The catalogs that make up the Vita store, in the order they are read.
enum class Source { VitaHomebrewDB, NeoVitaDB, PSVitaAlive };

// A catalog file, from the network or (when that fails) the copy kept in
// cacheFile from the last time. Icons become full URLs and every entry says
// where it came from. Sorted by downloads, most first.
bool load(Source source, const std::string &url, const std::string &cacheFile,
          const std::string &caFile, std::vector<catalog::Entry> &apps, std::string &error,
          bool &fromCache);
// The same, for a catalog file already in text.
bool read(Source source, const std::string &text, std::vector<catalog::Entry> &apps);
// PS Vita Alive's authors (names for its author ids), from the network or the cache.
void loadAliveAuthors(const std::string &cacheFile, const std::string &caFile, bool network = true);

// Apps a store of homebrew does not offer: PKG downloaders for commercial games.
bool excluded(const catalog::Entry &app);

// "v1.10" vs "1.9": the numbers in each, compared in turn. <0, 0, >0.
int compareVersions(const std::string &a, const std::string &b);

// Several catalogs as one list. The same app (the same title ID, else the
// same name) shows once: the newest version's link, a GitHub link before
// an archive.org mirror of the same version, the other fields filled in
// from whichever catalog has them. Sorted by downloads, most first.
std::vector<catalog::Entry> merge(const std::vector<std::vector<catalog::Entry>> &lists);

// The key two catalogs share for the same app.
std::string keyOf(const catalog::Entry &app);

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
    // The icon's file (icon is its https URL) once it is on the card, ""
    // while it is not (then it is asked for).
    std::string file(const std::string &icon);
    // Where an icon is kept: a name made from its URL.
    static std::string localName(const std::string &url);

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
