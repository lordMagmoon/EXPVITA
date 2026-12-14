#include "shellplugin.hpp"

#include "fs_util.hpp"

#include <cstring>
#include <vector>

namespace shellplugin {

namespace {

std::string trim(const std::string &text)
{
    size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r' ||
                     text[b - 1] == '\n'))
        --b;
    return text.substr(a, b - a);
}

bool isOurLine(const std::string &line)
{
    const std::string t = trim(line);
    return !t.empty() && t[0] != '#' && t.find(FileName) != std::string::npos;
}

// The lines of a file, each with its own line ending.
std::vector<std::string> linesOf(const std::string &text)
{
    std::vector<std::string> lines;
    size_t start = 0;
    while (start < text.size()) {
        const size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, end - start + 1));
        start = end + 1;
    }
    return lines;
}

bool editable(const std::string &config)
{
    const auto *u = reinterpret_cast<const unsigned char *>(config.data());
    if (config.size() >= 2 && ((u[0] == 0xFF && u[1] == 0xFE) || (u[0] == 0xFE && u[1] == 0xFF))) {
        return false; // UTF-16: taiHEN reads bytes
    }
    return config.find('\0') == std::string::npos && config.size() <= 64 * 1024;
}

std::string configPath(const Places &places)
{
    if (fs::fileExists(places.ux0 + "/tai/config.txt")) return places.ux0 + "/tai/config.txt";
    if (fs::fileExists(places.ur0 + "/tai/config.txt")) return places.ur0 + "/tai/config.txt";
    return "";
}

// Where the plugin file goes, and the line naming it in the config (always
// written the usual way, "ur0:tai/...", whatever the folder is called here).
std::string fileFor(const Places &places) { return places.ur0 + "/tai/" + FileName; }
std::string configLine() { return std::string("ur0:tai/") + FileName; }

bool sameFile(const std::string &path, const std::string &data)
{
    std::string back;
    return fs::readFile(path, back) && back == data;
}

bool swap(const std::string &path, const std::string &old, const std::string &text,
          std::string &error)
{
    const std::string backup = path + ".before-expvita";
    const std::string fresh = path + ".expvita-new";
    const std::string aside = path + ".expvita-old";
    if (!fs::fileExists(backup) && (!fs::writeFile(backup, old) || !sameFile(backup, old))) {
        fs::removeFile(backup);
        error = "backup";
        return false;
    }
    if (fs::fileExists(aside) && !fs::removeFile(aside)) {
        error = "write";
        return false;
    }
    if (!fs::writeFile(fresh, text) || !sameFile(fresh, text)) {
        fs::removeFile(fresh);
        error = "write";
        return false;
    }
    if (!fs::renameFile(path, aside)) {
        fs::removeFile(fresh);
        error = "write";
        return false;
    }
    if (!fs::renameFile(fresh, path) || !sameFile(path, text)) {
        fs::removeFile(path);
        if (!fs::renameFile(aside, path)) {
            error = "stranded:" + aside; // the old config is safe under this name
            return false;
        }
        fs::removeFile(fresh);
        error = "write";
        return false;
    }
    fs::removeFile(aside);
    return true;
}

bool copyPlugin(const Places &places, std::string &error)
{
    std::string data;
    if (!fs::readFile(places.bundled, data) || data.size() < 1024) {
        error = "bundled";
        return false;
    }
    fs::makeDirectories(places.ur0 + "/tai");
    const std::string target = fileFor(places);
    const std::string part = target + ".part";
    if (!fs::writeFile(part, data) || !sameFile(part, data)) {
        fs::removeFile(part);
        error = "copy";
        return false;
    }
    fs::removeFile(target);
    if (!fs::renameFile(part, target)) {
        fs::removeFile(part);
        error = "copy";
        return false;
    }
    return true;
}

} // namespace

bool listedIn(const std::string &config)
{
    std::string section;
    for (const std::string &line : linesOf(config)) {
        const std::string t = trim(line);
        if (!t.empty() && t[0] == '*') {
            section = t.substr(1);
            continue;
        }
        if (section == "main" && isOurLine(line)) return true;
    }
    return false;
}

std::string edited(const std::string &config, bool add, const std::string &line)
{
    if (add && listedIn(config)) return config;
    const std::string nl = config.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string out;
    bool done = !add;
    for (const std::string &raw : linesOf(config)) {
        if (!add && isOurLine(raw)) continue;
        out += raw;
        if (add && !done && trim(raw) == "*main") {
            if (raw.empty() || raw.back() != '\n') out += nl; // "*main" was the last line
            out += line + nl;
            done = true;
        }
    }
    if (!done) {
        if (!out.empty() && out.back() != '\n') out += nl;
        out += "*main" + nl + line + nl;
    }
    return out;
}

State state(const Places &places)
{
    State s;
    s.config = configPath(places);
    s.bundled = fs::fileExists(places.bundled);
    s.file = fs::fileExists(fileFor(places));
    if (!s.config.empty()) {
        std::string config;
        if (fs::readFile(s.config, config)) {
            s.odd = !editable(config);
            s.listed = !s.odd && listedIn(config);
        }
    }
    if (s.file && s.bundled) {
        std::string a, b;
        s.current = fs::readFile(fileFor(places), a) && fs::readFile(places.bundled, b) && a == b;
    }
    return s;
}

bool install(const Places &places, std::string &error)
{
    const std::string path = configPath(places);
    if (path.empty()) {
        error = "noconfig";
        return false;
    }
    std::string config;
    if (!fs::readFile(path, config)) {
        error = "read";
        return false;
    }
    if (!editable(config)) {
        error = "odd";
        return false;
    }
    if (!copyPlugin(places, error)) return false;
    if (listedIn(config)) return true; // only the file was refreshed
    return swap(path, config, edited(config, true, configLine()), error);
}

bool remove(const Places &places, std::string &error)
{
    const std::string path = configPath(places);
    if (path.empty()) return true;
    std::string config;
    if (!fs::readFile(path, config)) {
        error = "read";
        return false;
    }
    if (!editable(config)) {
        error = "odd";
        return false;
    }
    const std::string text = edited(config, false, configLine());
    if (text == config) return true;
    return swap(path, config, text, error);
}

void recover(const Places &places)
{
    for (const std::string &dir : {places.ux0 + "/tai", places.ur0 + "/tai"}) {
        const std::string config = dir + "/config.txt";
        const std::string aside = config + ".expvita-old", fresh = config + ".expvita-new";
        if (fs::fileExists(config)) {
            if (fs::fileExists(fresh)) fs::removeFile(fresh); // never got used
            continue;
        }
        if (fs::fileExists(aside)) fs::renameFile(aside, config);
        else if (fs::fileExists(fresh)) fs::renameFile(fresh, config);
    }
}

} // namespace shellplugin
