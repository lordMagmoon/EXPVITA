#pragma once

// Downloads the covers RetroFlow would download, from the same place
// (jimbob4000/hexflow-covers), into the same folders
// (ux0:data/RetroFlow/COVERS/<system>), so both apps share them. Only
// covers that are missing are fetched; what is there is never replaced.

#include "library.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace covers {

struct Wanted {
    std::string title;
    std::string url;
    std::string file;
};

// The games in systems that have an online cover and no RetroFlow cover yet.
std::vector<Wanted> missing(const std::vector<library::System> &systems);

struct Summary {
    int saved = 0;
    int notFound = 0; // no cover online under that name
    int failed = 0;   // the connection or the memory card failed
    bool offline = false; // stopped: nothing could be reached
    std::string lastError;
};

// Fetches every wanted cover over one connection. progress(done, total,
// title) is called before each; cancel stops between covers.
Summary download(const std::vector<Wanted> &wanted, const std::string &caFile,
                 const std::atomic<bool> &cancel,
                 const std::function<void(size_t, size_t, const std::string &)> &progress);

} // namespace covers
