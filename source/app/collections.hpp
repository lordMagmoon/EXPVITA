#pragma once

// What the Games screen remembers about games: the ones played last
// (opened from EXP VITA), Favorites and the person's own collections.
// Kept as text in the data folder:
//   recent.txt       "<seconds>\t<game key>" per line, newest first
//   collections.txt  "<collection>\t<game key>", or "<collection>\t" for an empty one
// A game key is library::keyOf: "id:PCSE00001" or "path:ux0:/..."

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace collections {

constexpr const char *Favorites = "*favorites";
constexpr size_t MaxRecent = 30;

class Book {
public:
    explicit Book(std::string folder);

    void load();

    // A game was opened now (seconds since 1970).
    void played(const std::string &key, int64_t when);
    // Newest first.
    const std::vector<std::string> &recent() const { return recent_; }
    int64_t lastPlayed(const std::string &key) const;

    // The person's collections, in the order made; Favorites is not listed.
    std::vector<std::string> names() const;
    bool contains(const std::string &name, const std::string &key) const;
    // Adds the game, or takes it out when it is there. True when it is in now.
    bool toggle(const std::string &name, const std::string &key);
    // False when the name is empty, taken or has a tab or line break.
    bool create(const std::string &name);
    void remove(const std::string &name);
    std::vector<std::string> keys(const std::string &name) const;

private:
    void save() const;
    std::string folder_;
    std::vector<std::string> recent_;
    std::map<std::string, int64_t> when_;
    std::vector<std::string> order_; // collection names, Favorites first
    std::map<std::string, std::vector<std::string>> members_;
};

} // namespace collections
