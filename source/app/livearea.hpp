#pragma once

// "Refresh LiveArea", as in VitaShell: apps whose folder is in ux0:app but
// that the system no longer lists (after "Rebuild database", for one) get
// their bubble back. Each is moved to ux0:temp/app and handed to the
// system's installer, which puts it back in ux0:app and lists it; when the
// installer refuses, the folder is moved back where it was.
//
// Unlike VitaShell, apps the system still lists are left alone.

#include <functional>
#include <string>
#include <vector>

namespace livearea {

struct App {
    std::string titleId, title, folder;
};

// The folders of ux0:app with a param.sfo (and a title ID that fits),
// except ownTitleId.
std::vector<App> installed(const std::string &ux0, const std::string &ownTitleId);

struct Outcome {
    std::vector<std::string> restored; // titles that got their bubble back
    std::vector<std::string> failed;   // "title: why"
    std::string stuck; // a folder left in ux0:temp/app (could not be moved back), "" for none
};

// registered[i] is platform::registeredApps' answer for apps[i].
Outcome refresh(const std::string &ux0, const std::vector<App> &apps, const std::vector<int> &registered,
                const std::function<void(size_t done, size_t total, const std::string &title)> &progress);

} // namespace livearea
