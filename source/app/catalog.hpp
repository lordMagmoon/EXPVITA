#pragma once

// The homebrew catalog of NeoVitaDB (robin994/NeoVitaDB-Catalog on GitHub),
// which carries on the VitaDB list now that rinnegatamante.eu is gone. Used
// to find the data pack an installed homebrew is missing.
//
// Only homebrew of its own is ever fetched: never a port (whose data is the
// original game's, which only the person can supply), and only a data pack
// published on GitHub by the homebrew's own repository.

#include <cstdint>
#include <string>
#include <vector>

namespace catalog {

constexpr const char *VitaListUrl = "https://robin994.github.io/NeoVitaDB-Catalog/vita.json";

// VitaListUrl, or EXPVITA_CATALOG when set (for tests on a PC).
std::string listUrl();

// The catalog's "type": 1 original game, 2 game port, 4 utility, 5 emulator.
enum class Type { Game, Port, Utility, Emulator, Other };

struct Entry {
    std::string name;
    std::string titleId;
    Type type = Type::Other;
    std::string source;  // "https://github.com/owner/repo" for GitHub projects
    std::string data;    // the data pack's URL, "" for none
    uint64_t dataSize = 0;
    // Shown in the store (VitaHomebrewDB has them all; NeoVitaDB most).
    std::string id, author, version, description, url, icon, date;
    uint64_t size = 0;
    uint64_t downloads = 0;
    // From PS Vita Alive Store's catalog (VegettoSan/PSVitaAlive).
    std::string requirements; // what it needs: plugins, the game's files...
    std::string genres;       // "platformer, puzzle"
    std::string status;       // "Verified", "Legacy", "Archive"
    std::string page;         // the project's page (source or releases)
    std::string sources;      // the catalogs it came from: "PSVitaAlive · VitaHomebrewDB"
};

// Reads vita.json: an array of flat objects whose values are all strings.
// False when the text is not that.
bool parse(const std::string &json, std::vector<Entry> &entries);

enum class Verdict {
    Ok,         // may be downloaded
    NoData,     // the catalog has no data pack for it
    Port,       // a port: its data is the game's own, never downloaded
    NotGitHub,  // the pack is not on the project's own GitHub releases
};

Verdict check(const Entry &entry);

// The entry for a title ID, or nullptr.
const Entry *find(const std::vector<Entry> &entries, const std::string &titleId);

} // namespace catalog
