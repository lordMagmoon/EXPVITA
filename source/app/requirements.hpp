#pragma once

// What a port or homebrew needs before it runs, read from the catalog's
// text (PS Vita Alive's "req") and checked on this Vita: the taiHEN plugins
// it names (enabled in the config taiHEN reads), libshacccg, and the
// ux0:data folders it names.
//
// Nothing here changes the config: plugins are installed with AutoPlugin II
// or VitaShell, the way their authors describe.

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace requirements {

// The config taiHEN reads: ux0:tai/config.txt when it exists, else ur0:'s.
std::string activeConfig(const std::string &ux0, const std::string &ur0);

// The plugin files a config enables (not commented out), as lowercase file
// names: "kubridge.skprx".
std::set<std::string> enabledPlugins(const std::string &config);

struct Item {
    std::string label; // "kubridge", "libshacccg", "ux0:data/xash3d"
    bool present = false;
    bool plugin = false; // a taiHEN plugin (else a file or folder)
};

// Every plugin, file and folder the text names, and whether each is there.
// exists answers for paths.
std::vector<Item> check(const std::string &text, const std::set<std::string> &plugins,
                        const std::string &ur0,
                        const std::function<bool(const std::string &)> &exists);

// Paths like "ux0:data/xash3d" (also "ux0:/data/..."), as written.
std::vector<std::string> pathsIn(const std::string &text);

} // namespace requirements
