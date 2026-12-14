#pragma once

// PS Vita Alive Store's catalog (VegettoSan/PSVitaAlive on GitHub): about
// 1,650 Vita homebrews, ports and tools, with what each one needs. Its
// curation is offered under CC BY 4.0 (credited on the About screen).
//
// catalog.json is about 3 MB: it is read one app at a time, so the whole
// file never becomes a tree in memory.

#include "catalog.hpp"

#include <map>
#include <string>
#include <vector>

namespace alive {

constexpr const char *CatalogUrl =
    "https://raw.githubusercontent.com/VegettoSan/PSVitaAlive/main/catalog.json";
constexpr const char *AuthorsUrl =
    "https://raw.githubusercontent.com/VegettoSan/PSVitaAlive/main/authors.json";

// authors.json: author id -> the name to show.
std::map<std::string, std::string> parseAuthors(const std::string &json);

// catalog.json into entries. False when it is not a JSON array of apps.
bool parse(const std::string &json, const std::map<std::string, std::string> &authors,
           std::vector<catalog::Entry> &entries);

} // namespace alive
