#include "catalog.hpp"

#include <cctype>
#include <cstdlib>

namespace catalog {

namespace {

// Just enough JSON for the catalog's rigid shape (see FIELD_ORDER in its
// tools/build_catalog.py): [ { "key": "value", ... }, ... ].
class Reader {
public:
    explicit Reader(const std::string &text) : s_(text) {}

    void space()
    {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    bool take(char c)
    {
        space();
        if (i_ < s_.size() && s_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }
    bool string(std::string &out)
    {
        out.clear();
        if (!take('"')) return false;
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i_ >= s_.size()) return false;
            const char e = s_[i_++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                if (i_ + 4 > s_.size()) return false;
                unsigned code = std::strtoul(s_.substr(i_, 4).c_str(), nullptr, 16);
                i_ += 4;
                // A surrogate pair makes one character past U+FFFF.
                if (code >= 0xD800 && code < 0xDC00 && i_ + 6 <= s_.size() &&
                    s_[i_] == '\\' && s_[i_ + 1] == 'u') {
                    const unsigned low = std::strtoul(s_.substr(i_ + 2, 4).c_str(), nullptr, 16);
                    i_ += 6;
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                }
                if (code < 0x80) {
                    out += static_cast<char>(code);
                } else if (code < 0x800) {
                    out += static_cast<char>(0xC0 | (code >> 6));
                    out += static_cast<char>(0x80 | (code & 0x3F));
                } else if (code < 0x10000) {
                    out += static_cast<char>(0xE0 | (code >> 12));
                    out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (code & 0x3F));
                } else {
                    out += static_cast<char>(0xF0 | (code >> 18));
                    out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                    out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (code & 0x3F));
                }
                break;
            }
            default: out += e; break; // \" \\ \/
            }
        }
        return false;
    }
    bool atEnd()
    {
        space();
        return i_ >= s_.size();
    }

private:
    const std::string &s_;
    size_t i_ = 0;
};

std::string lower(std::string text)
{
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

} // namespace

bool parse(const std::string &json, std::vector<Entry> &entries)
{
    entries.clear();
    Reader in(json);
    if (!in.take('[')) return false;
    if (in.take(']')) return in.atEnd();
    do {
        if (!in.take('{')) return false;
        Entry entry;
        if (!in.take('}')) {
            do {
                std::string key, value;
                if (!in.string(key) || !in.take(':') || !in.string(value)) return false;
                if (key == "name") entry.name = value;
                else if (key == "titleid") entry.titleId = value;
                else if (key == "source") entry.source = value;
                else if (key == "data") entry.data = value;
                else if (key == "data_size") entry.dataSize = std::strtoull(value.c_str(), nullptr, 10);
                else if (key == "id") entry.id = value;
                else if (key == "author") entry.author = value;
                else if (key == "version") entry.version = value;
                else if (key == "description") entry.description = value;
                else if (key == "url") entry.url = value;
                else if (key == "icon") entry.icon = value;
                else if (key == "date") entry.date = value;
                else if (key == "size") entry.size = std::strtoull(value.c_str(), nullptr, 10);
                else if (key == "downloads") entry.downloads = std::strtoull(value.c_str(), nullptr, 10);
                else if (key == "type") {
                    entry.type = value == "1"   ? Type::Game
                                 : value == "2" ? Type::Port
                                 : value == "4" ? Type::Utility
                                 : value == "5" ? Type::Emulator
                                                : Type::Other;
                }
            } while (in.take(','));
            if (!in.take('}')) return false;
        }
        entries.push_back(std::move(entry));
    } while (in.take(','));
    return in.take(']') && in.atEnd();
}

Verdict check(const Entry &entry)
{
    if (entry.data.empty()) return Verdict::NoData;
    if (entry.type == Type::Port || entry.type == Type::Other) return Verdict::Port;
    // Only the project's own releases: https://github.com/owner/repo/releases/download/...
    const std::string source = lower(entry.source);
    const std::string prefix = "https://github.com/";
    if (source.compare(0, prefix.size(), prefix) != 0 ||
        source.find('/', prefix.size()) == std::string::npos) {
        return Verdict::NotGitHub;
    }
    const std::string wanted = source + "/releases/download/";
    if (lower(entry.data).compare(0, wanted.size(), wanted) != 0 ||
        entry.data.find("..") != std::string::npos) {
        return Verdict::NotGitHub;
    }
    return Verdict::Ok;
}

std::string listUrl()
{
    const char *custom = std::getenv("EXPVITA_CATALOG");
    return custom != nullptr && *custom ? custom : VitaListUrl;
}

const Entry *find(const std::vector<Entry> &entries, const std::string &titleId)
{
    for (const Entry &entry : entries) {
        if (entry.titleId == titleId) return &entry;
    }
    return nullptr;
}

} // namespace catalog
