#include "tweaks.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <sstream>

namespace vitagrafix {

namespace {

std::string trim(const std::string &text)
{
    const size_t a = text.find_first_not_of(" \t\r");
    if (a == std::string::npos) return "";
    const size_t b = text.find_last_not_of(" \t\r");
    return text.substr(a, b + 1 - a);
}

std::string upper(std::string text)
{
    for (char &c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

// "[PCSE00120, eboot.bin, 0x1234] # comment" -> "PCSE00120"; "" for a line
// that is not a section header.
std::string sectionId(const std::string &line)
{
    const std::string t = trim(line);
    if (t.empty() || t[0] != '[') return "";
    const size_t close = t.find(']');
    if (close == std::string::npos) return "";
    std::string inside = t.substr(1, close - 1);
    const size_t comma = inside.find(',');
    return upper(trim(comma == std::string::npos ? inside : inside.substr(0, comma)));
}

// True for "[PCSE00120]" exactly: the section EXP VITA writes.
bool ownSection(const std::string &line, const std::string &titleId)
{
    const std::string t = trim(line);
    return upper(t) == "[" + upper(titleId) + "]";
}

// The option name of a line ("IB" for "ib = 960x544"), upper case.
std::string optionOf(const std::string &line)
{
    const std::string t = trim(line);
    const size_t eq = t.find('=');
    if (eq == std::string::npos) return "";
    return upper(trim(t.substr(0, eq)));
}

std::string valueOf(const std::string &line)
{
    const size_t eq = line.find('=');
    std::string v = trim(line.substr(eq + 1));
    const size_t hash = v.find('#');
    if (hash != std::string::npos) v = trim(v.substr(0, hash));
    return v;
}

std::vector<std::string> splitLines(const std::string &text)
{
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

bool off(const std::string &v)
{
    const std::string u = upper(v);
    return u == "0" || u == "OFF" || u == "FALSE";
}

} // namespace

std::map<std::string, Support> parsePatchlist(const std::string &text)
{
    std::map<std::string, Support> games;
    std::vector<std::string> group; // the headers the next features belong to
    bool lastWasHeader = false;
    for (const std::string &raw : splitLines(text)) {
        const std::string line = trim(raw);
        if (line.empty() || line[0] == '#') continue;
        const std::string id = sectionId(line);
        if (!id.empty()) {
            if (!lastWasHeader) group.clear();
            group.push_back(id);
            lastWasHeader = true;
            continue;
        }
        lastWasHeader = false;
        if (line[0] != '@') continue;
        const std::string feature = upper(line.substr(0, line.find_first_of(" \t#")));
        for (const std::string &game : group) {
            Support &s = games[game];
            if (feature == "@FB") s.fb = true;
            if (feature == "@IB") s.ib = true;
            if (feature == "@FPS") s.fps = true;
            if (feature == "@MSAA") s.msaa = true;
        }
    }
    return games;
}

Settings read(const std::string &config, const std::string &titleId)
{
    Settings s;
    bool inside = false;
    std::string fb;
    for (const std::string &line : splitLines(config)) {
        if (!sectionId(line).empty() || trim(line).rfind("[", 0) == 0) {
            inside = ownSection(line, titleId);
            continue;
        }
        if (!inside) continue;
        const std::string option = optionOf(line);
        if (option.empty()) continue;
        const std::string v = valueOf(line);
        if (option == "IB") s.resolution = off(v) ? "" : v;
        if (option == "FB") fb = off(v) ? "" : v;
        if (option == "FPS") s.fps = off(v) ? "" : v;
        if (option == "MSAA") s.msaa = upper(v) == "OFF" || v == "0" ? "OFF" : v;
    }
    if (s.resolution.empty()) s.resolution = fb;
    return s;
}

std::string write(const std::string &config, const std::string &titleId, const Settings &settings,
                  const Support &support)
{
    std::vector<std::string> lines = splitLines(config);
    std::vector<std::string> wanted;
    if (!settings.resolution.empty()) {
        if (support.ib) wanted.push_back("IB=" + settings.resolution);
        if (support.fb) wanted.push_back("FB=" + settings.resolution);
    }
    if (!settings.fps.empty() && support.fps) wanted.push_back("FPS=" + settings.fps);
    if (!settings.msaa.empty() && support.msaa) wanted.push_back("MSAA=" + settings.msaa);

    // Find the game's section: [start, end).
    size_t start = lines.size(), end = lines.size();
    for (size_t i = 0; i < lines.size(); ++i) {
        if (start == lines.size()) {
            if (ownSection(lines[i], titleId)) start = i;
        } else if (trim(lines[i]).rfind("[", 0) == 0) {
            end = i;
            break;
        }
    }
    std::vector<std::string> body;
    if (start < lines.size()) {
        for (size_t i = start + 1; i < end; ++i) {
            const std::string option = optionOf(lines[i]);
            if (option == "IB" || option == "FB" || option == "FPS" || option == "MSAA") continue;
            body.push_back(lines[i]);
        }
        // Blank lines at the end of the section are kept after it.
        while (!body.empty() && trim(body.back()).empty()) body.pop_back();
    }
    std::vector<std::string> section;
    bool hasOptions = !wanted.empty();
    for (const std::string &line : body) {
        if (!optionOf(line).empty()) hasOptions = true;
    }
    if (hasOptions) {
        section.push_back("[" + upper(titleId) + "]");
        section.insert(section.end(), body.begin(), body.end());
        section.insert(section.end(), wanted.begin(), wanted.end());
    }

    std::vector<std::string> out;
    if (start < lines.size()) {
        out.assign(lines.begin(), lines.begin() + start);
        out.insert(out.end(), section.begin(), section.end());
        if (!section.empty() && end < lines.size()) out.push_back("");
        for (size_t i = end; i < lines.size(); ++i) {
            if (section.empty() && i == end && !out.empty() && trim(out.back()).empty() &&
                trim(lines[i]).empty()) {
                continue;
            }
            out.push_back(lines[i]);
        }
        // Drop the blank lines the old section left right before the next one.
    } else {
        out = lines;
        if (!section.empty()) {
            while (!out.empty() && trim(out.back()).empty()) out.pop_back();
            if (!out.empty()) out.push_back("");
            out.insert(out.end(), section.begin(), section.end());
        }
    }
    std::string text;
    for (size_t i = 0; i < out.size(); ++i) text += out[i] + "\n";
    return text;
}

const std::vector<std::string> &resolutions()
{
    static const std::vector<std::string> list{"", "720x408", "840x476", "960x544"};
    return list;
}
const std::vector<std::string> &framerates()
{
    static const std::vector<std::string> list{"", "30", "60"};
    return list;
}
const std::vector<std::string> &msaaModes()
{
    static const std::vector<std::string> list{"", "OFF", "2x", "4x"};
    return list;
}

} // namespace vitagrafix

namespace psvshell {

const std::vector<int> &steps(Device device)
{
    static const std::vector<int> cpu{41, 83, 111, 166, 222, 333, 444, 500};
    static const std::vector<int> gpu{41, 55, 83, 111, 166, 222};
    static const std::vector<int> bus{55, 83, 111, 166, 222};
    static const std::vector<int> xbar{83, 111, 166};
    switch (device) {
    case Cpu: return cpu;
    case Gpu: return gpu;
    case Bus: return bus;
    default: return xbar;
    }
}

int defaultMhz(Device device)
{
    switch (device) {
    case Cpu: return 333;
    case Gpu: return 111;
    case Bus: return 222;
    default: return 111;
    }
}

namespace {
void put32(std::string &out, uint32_t v)
{
    for (int i = 0; i < 4; ++i) out += static_cast<char>((v >> (8 * i)) & 0xFF);
}
uint32_t get32(const std::string &in, size_t at)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(static_cast<unsigned char>(in[at + i])) << (8 * i);
    return v;
}
} // namespace

std::string encode(const Profile &profile)
{
    std::string out(Version, 8);
    for (int d = 0; d < DeviceCount; ++d) put32(out, profile.mhz[d] > 0 ? 1u : 0u);
    for (int d = 0; d < DeviceCount; ++d) {
        put32(out, static_cast<uint32_t>(profile.mhz[d] > 0 ? profile.mhz[d]
                                                            : defaultMhz(static_cast<Device>(d))));
    }
    return out;
}

bool decode(const std::string &bytes, Profile &profile)
{
    if (bytes.size() != 40 || bytes.compare(0, 8, Version) != 0) return false;
    for (int d = 0; d < DeviceCount; ++d) {
        const uint32_t mode = get32(bytes, 8 + 4 * d);
        const uint32_t mhz = get32(bytes, 24 + 4 * d);
        profile.mhz[d] = mode == 1 ? static_cast<int>(mhz) : 0;
    }
    return true;
}

} // namespace psvshell
