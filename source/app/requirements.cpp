#include "requirements.hpp"

#include "fs_util.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace requirements {

namespace {

std::string lower(std::string text)
{
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool wordChar(char c)
{
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// The sentence around position at: from the last ". " or line break before
// it to the next one.
std::string sentenceAt(const std::string &text, size_t at)
{
    size_t start = 0;
    for (size_t i = at; i > 0; --i) {
        if (text[i - 1] == '\n' || (text[i - 1] == ' ' && i >= 2 && text[i - 2] == '.')) {
            start = i;
            break;
        }
    }
    size_t end = text.size();
    for (size_t i = at; i < text.size(); ++i) {
        if (text[i] == '\n' || (text[i] == '.' && (i + 1 >= text.size() || text[i + 1] == ' ' || text[i + 1] == '\n'))) {
            end = i;
            break;
        }
    }
    return text.substr(start, end - start);
}

// A sentence saying something is not needed ("No kubridge ... is required").
bool negative(const std::string &sentence, size_t wordAt)
{
    for (const char *phrase : {"not required", "not needed", "isn't required", "isn't needed",
                               "no longer", "not necessary", "doesn't need", "does not need",
                               "without "}) {
        if (sentence.find(phrase) != std::string::npos) return true;
    }
    // "No kubridge or libshacccg plugin is required": a "no" before it in the sentence.
    const std::string before = " " + sentence.substr(0, wordAt);
    return before.find(" no ") != std::string::npos || before.find("-no ") != std::string::npos;
}

// word appears in text (both lowercase) with no letter, digit or "_" around
// it, in a sentence that does not say it is not needed.
bool hasWord(const std::string &text, const std::string &word)
{
    for (size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
        const bool before = at == 0 || !wordChar(text[at - 1]);
        const size_t end = at + word.size();
        const bool after = end >= text.size() || !wordChar(text[end]) ||
                           text.compare(end, 6, ".skprx") == 0 || text.compare(end, 6, ".suprx") == 0;
        if (!before || !after) continue;
        const std::string sentence = sentenceAt(text, at);
        const size_t inSentence = sentence.find(word);
        if (!negative(sentence, inSentence == std::string::npos ? 0 : inSentence)) return true;
    }
    return false;
}

// Plugins ports ask for, by the word they are known by and the start of
// their file's name.
const struct {
    const char *word, *file, *label;
} Known[] = {
    {"kubridge", "kubridge", "kubridge"},
    {"fd_fix", "fd_fix", "fd_fix"},
    {"repatch", "repatch", "rePatch"},
    {"dmr", "dmr", "DMR"},
    {"ioplus", "ioplus", "ioPlus"},
    {"kuio", "kuio", "kuio"},
    {"ref00d", "ref00d", "reF00D"},
    {"0syscall6", "0syscall6", "0syscall6"},
    {"vitagrafix", "vitagrafix", "VitaGrafix"},
    {"vitacompanion", "vitacompanion", "vitacompanion"},
    {"udcd_uvc", "udcd_uvc", "udcd_uvc"},
    {"ds4touch", "ds4touch", "ds4touch"},
    {"minivitatv", "minivitatv", "MiniVitaTV"},
};

} // namespace

std::string activeConfig(const std::string &ux0, const std::string &ur0)
{
    const std::string ux = ux0 + "/tai/config.txt";
    if (fs::fileExists(ux)) return ux;
    const std::string ur = ur0 + "/tai/config.txt";
    return fs::fileExists(ur) ? ur : "";
}

std::set<std::string> enabledPlugins(const std::string &config)
{
    std::set<std::string> found;
    std::istringstream lines(config);
    std::string line;
    while (std::getline(lines, line)) {
        size_t start = line.find_first_not_of(" \t\r");
        if (start == std::string::npos || line[start] == '#' || line[start] == '*') continue;
        size_t end = line.find_last_not_of(" \t\r");
        std::string path = line.substr(start, end + 1 - start);
        const size_t slash = path.find_last_of("/:");
        found.insert(lower(slash == std::string::npos ? path : path.substr(slash + 1)));
    }
    return found;
}

std::vector<std::string> pathsIn(const std::string &text)
{
    std::vector<std::string> paths;
    const std::string low = lower(text);
    for (size_t at = low.find("ux0:"); at != std::string::npos; at = low.find("ux0:", at + 4)) {
        size_t end = at + 4;
        while (end < text.size()) {
            const char c = text[end];
            if (std::isspace(static_cast<unsigned char>(c)) || c == '`' || c == '"' || c == '\'' ||
                c == ')' || c == ',' || c == ';' || c == '*' || c == '<' || c == '>') {
                break;
            }
            ++end;
        }
        std::string path = text.substr(at, end - at);
        while (!path.empty() && (path.back() == '.' || path.back() == ':' || path.back() == '/')) path.pop_back();
        // Only data folders (where ports keep their files), not loose examples.
        const std::string lp = lower(path);
        if (lp.compare(0, 9, "ux0:data/") != 0 && lp.compare(0, 10, "ux0:/data/") != 0) continue;
        if (lp.find('<') != std::string::npos || lp.find("...") != std::string::npos ||
            lp.find("..") != std::string::npos || path.size() <= 9) {
            continue;
        }
        if (std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
    }
    return paths;
}

std::vector<Item> check(const std::string &text, const std::set<std::string> &plugins,
                        const std::string &ur0,
                        const std::function<bool(const std::string &)> &exists)
{
    std::vector<Item> items;
    const std::string low = lower(text);
    for (const auto &known : Known) {
        if (!hasWord(low, known.word)) continue;
        Item item;
        item.label = known.label;
        item.plugin = true;
        for (const std::string &file : plugins) {
            if (file.compare(0, std::char_traits<char>::length(known.file), known.file) == 0) {
                item.present = true;
            }
        }
        items.push_back(item);
    }
    if (hasWord(low, "libshacccg")) {
        Item item;
        item.label = "libshacccg.suprx";
        item.present = exists(ur0 + "/data/libshacccg.suprx") ||
                       exists(ur0 + "/data/external/libshacccg.suprx");
        items.push_back(item);
    }
    for (const std::string &path : pathsIn(text)) {
        Item item;
        item.label = path;
        std::string real = path;
        if (lower(real).compare(0, 5, "ux0:/") == 0) real = "ux0:" + real.substr(5);
        item.present = exists(real);
        items.push_back(item);
    }
    return items;
}

} // namespace requirements
