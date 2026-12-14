#include "alive.hpp"

#include "json.hpp"

#include <cctype>
#include <cstdlib>

namespace alive {

namespace {

// Calls each(text) for every element of a top-level JSON array, without
// reading the elements themselves. False when json is not an array.
template <typename Each>
bool forEachElement(const std::string &json, Each each)
{
    size_t i = 0;
    while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
    if (i >= json.size() || json[i] != '[') return false;
    ++i;
    size_t start = std::string::npos;
    int depth = 0;
    bool inString = false;
    for (; i < json.size(); ++i) {
        const char c = json[i];
        if (inString) {
            if (c == '\\') ++i;
            else if (c == '"') inString = false;
            continue;
        }
        if (c == '"') {
            inString = true;
            if (depth == 0 && start == std::string::npos) start = i;
        } else if (c == '{' || c == '[') {
            if (depth == 0) start = i;
            ++depth;
        } else if (c == '}' || c == ']') {
            if (depth == 0) {
                // The array's own end.
                if (start != std::string::npos) each(json.substr(start, i - start));
                return c == ']';
            }
            --depth;
            if (depth == 0) {
                each(json.substr(start, i + 1 - start));
                start = std::string::npos;
            }
        } else if (c == ',' && depth == 0) {
            start = std::string::npos;
        }
    }
    return false;
}

catalog::Type typeOf(const std::string &category)
{
    if (category == "games" || category == "demos") return catalog::Type::Game;
    if (category == "ports") return catalog::Type::Port;
    if (category == "emulators") return catalog::Type::Emulator;
    if (category.empty()) return catalog::Type::Other;
    return catalog::Type::Utility;
}

std::string lower(std::string text)
{
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// The link to download: the one marked as recommended, else the first
// "Download" one.
std::string downloadLink(const json::Value &links)
{
    for (const json::Value &link : links.items) {
        if (link["rec"].type == json::Type::Bool && link["rec"].boolean &&
            link["t"].text() == "Download") {
            return link["u"].text();
        }
    }
    for (const json::Value &link : links.items) {
        if (link["t"].text() == "Download") return link["u"].text();
    }
    return "";
}

} // namespace

std::map<std::string, std::string> parseAuthors(const std::string &text)
{
    std::map<std::string, std::string> names;
    forEachElement(text, [&names](const std::string &element) {
        json::Value v;
        std::string error;
        if (!json::parse(element, v, error)) return;
        const std::string id = v["id"].text(), name = v["n"].text();
        if (!id.empty()) names[id] = name.empty() ? id : name;
    });
    return names;
}

bool parse(const std::string &text, const std::map<std::string, std::string> &authors,
           std::vector<catalog::Entry> &entries)
{
    entries.clear();
    return forEachElement(text, [&](const std::string &element) {
        json::Value v;
        std::string error;
        if (!json::parse(element, v, error) || v.type != json::Type::Object) return;
        catalog::Entry e;
        e.id = v["id"].text();
        e.titleId = v["tid"].text();
        e.name = v["n"].text();
        e.description = v["d"].text();
        e.type = typeOf(v["cid"].text());
        for (const json::Value &id : v["aids"].items) {
            const auto found = authors.find(id.text());
            if (!e.author.empty()) e.author += ", ";
            e.author += found != authors.end() ? found->second : id.text();
        }
        for (const json::Value &genre : v["sids"].items) {
            if (genre.text() == "other") continue;
            if (!e.genres.empty()) e.genres += ", ";
            e.genres += genre.text();
        }
        e.version = v["v"].text();
        e.date = v["vd"].text();
        e.size = static_cast<uint64_t>(v["sz"].integer(0));
        e.status = v["st"].text();
        std::string req = v["req"].text();
        if (lower(req) == "not specified" || lower(req) == "none") req.clear();
        e.requirements = req;
        e.icon = v["ic"].text();
        e.url = downloadLink(v["l"]);
        e.source = v["su"].text();
        e.page = v["rp"].text().empty() ? e.source : v["rp"].text();
        e.sources = "PSVitaAlive";
        if (!e.name.empty()) entries.push_back(std::move(e));
    });
}

} // namespace alive
