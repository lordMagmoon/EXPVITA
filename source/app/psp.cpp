#include "psp.hpp"

#include "fs_util.hpp"

#include <zlib.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace psp {

namespace {

uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

std::string lower(std::string text)
{
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// A PARAM.SFO value by key.
std::string sfoValue(const std::string &sfo, const char *want)
{
    const auto *b = reinterpret_cast<const unsigned char *>(sfo.data());
    const size_t n = sfo.size();
    if (n < 20 || std::memcmp(b, "\0PSF", 4) != 0) return "";
    const uint32_t keys = le32(b + 8), data = le32(b + 12), count = le32(b + 16);
    for (uint32_t i = 0; i < count && 20 + i * 16 + 16 <= n; ++i) {
        const unsigned char *e = b + 20 + i * 16;
        const uint32_t key = e[0] | e[1] << 8, len = le32(e + 4), at = le32(e + 12);
        if (keys + key >= n || data + at + len > n) continue;
        if (std::strcmp(reinterpret_cast<const char *>(b) + keys + key, want) == 0) {
            std::string value(reinterpret_cast<const char *>(b) + data + at, len);
            value = value.substr(0, value.find('\0'));
            for (char &c : value) if (c == '\n') c = ' ';
            return value;
        }
    }
    return "";
}

// A disc image, plain ISO or CSO (each 2048-byte sector deflated on its own).
class Disc {
public:
    explicit Disc(const std::string &path) : file_(std::fopen(path.c_str(), "rb"))
    {
        unsigned char h[24];
        if (file_ == nullptr || std::fread(h, 1, 24, file_) != 24) return;
        if (std::memcmp(h, "CISO", 4) == 0) {
            uint64_t total = 0;
            for (int i = 0; i < 8; ++i) total |= uint64_t(h[8 + i]) << (8 * i);
            if (le32(h + 16) != 2048) return;
            cso_ = true;
            align_ = h[21];
            blocks_ = static_cast<uint32_t>(total / 2048);
        }
        ok_ = true;
    }
    ~Disc()
    {
        if (file_ != nullptr) std::fclose(file_);
    }
    bool ok() const { return ok_; }

    bool sector(uint32_t lba, unsigned char *out)
    {
        if (!cso_) {
            return seek(uint64_t(lba) * 2048) && std::fread(out, 1, 2048, file_) == 2048;
        }
        unsigned char index[8];
        if (lba >= blocks_ || !seek(0x18 + uint64_t(lba) * 4) || std::fread(index, 1, 8, file_) != 8)
            return false;
        const uint32_t a = le32(index), b = le32(index + 4);
        const uint64_t from = uint64_t(a & 0x7FFFFFFF) << align_, to = uint64_t(b & 0x7FFFFFFF) << align_;
        if (to <= from || to - from > 4096) return false;
        unsigned char raw[4096];
        const size_t len = static_cast<size_t>(to - from);
        if (!seek(from) || std::fread(raw, 1, len, file_) != len) return false;
        if (a & 0x80000000) { // stored as it is
            std::memcpy(out, raw, 2048);
            return true;
        }
        z_stream z{};
        if (inflateInit2(&z, -15) != Z_OK) return false; // raw deflate
        z.next_in = raw;
        z.avail_in = static_cast<uInt>(len);
        z.next_out = out;
        z.avail_out = 2048;
        const int r = inflate(&z, Z_FINISH);
        inflateEnd(&z);
        return r == Z_STREAM_END || z.avail_out == 0;
    }

    // A file in the disc's PSP_GAME folder, whole (at most max bytes).
    bool file(const char *name, std::string &out, size_t max = 1 << 20)
    {
        unsigned char s[2048];
        if (!sector(16, s) || std::memcmp(s + 1, "CD001", 5) != 0) return false;
        uint32_t dir = le32(s + 156 + 2), size = le32(s + 156 + 10);
        for (int level = 0; level < 2; ++level) {
            const char *want = level ? name : "PSP_GAME";
            const size_t wl = std::strlen(want);
            uint32_t found = 0, foundSize = 0;
            for (uint32_t at = 0; at < size && !found; at += 2048) {
                if (!sector(dir + at / 2048, s)) return false;
                for (int i = 0; i < 2048 && s[i];) {
                    const int rl = s[i], nl = s[i + 32];
                    if (rl < 34 || i + rl > 2048) break;
                    const char *nm = reinterpret_cast<const char *>(s) + i + 33;
                    if (size_t(nl) >= wl && strncasecmp(nm, want, wl) == 0 &&
                        (size_t(nl) == wl || nm[wl] == ';')) {
                        found = le32(s + i + 2);
                        foundSize = le32(s + i + 10);
                        break;
                    }
                    i += rl;
                }
            }
            if (!found) return false;
            dir = found;
            size = foundSize;
        }
        if (size > max) return false;
        out.clear();
        for (uint32_t at = 0; at < size; at += 2048) {
            if (!sector(dir + at / 2048, s)) return false;
            out.append(reinterpret_cast<char *>(s), std::min<uint32_t>(2048, size - at));
        }
        return true;
    }

private:
    bool seek(uint64_t at) { return fseeko(file_, static_cast<off_t>(at), SEEK_SET) == 0; }
    FILE *file_;
    bool ok_ = false, cso_ = false;
    uint32_t align_ = 0, blocks_ = 0;
};

bool readPbp(const std::string &path, Info &info)
{
    FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    unsigned char h[40];
    bool ok = std::fread(h, 1, 40, file) == 40 && std::memcmp(h, "\0PBP", 4) == 0;
    if (ok) {
        uint32_t at[8];
        for (int i = 0; i < 8; ++i) at[i] = le32(h + 8 + i * 4);
        // at[0] PARAM.SFO, at[1] ICON0.PNG, at[2] ICON1.PMF
        const auto part = [&](uint32_t from, uint32_t to, std::string &out) {
            if (to <= from || to - from > (1u << 20)) return false;
            out.resize(to - from);
            return fseeko(file, from, SEEK_SET) == 0 &&
                   std::fread(&out[0], 1, out.size(), file) == out.size();
        };
        std::string sfo;
        ok = part(at[0], at[1], sfo);
        if (ok) {
            info.title = sfoValue(sfo, "TITLE");
            info.id = normalizeId(sfoValue(sfo, "DISC_ID"));
            info.category = sfoValue(sfo, "CATEGORY");
            if (!part(at[1], at[2], info.icon) || info.icon.compare(0, 4, "\x89PNG") != 0) info.icon.clear();
        }
    }
    std::fclose(file);
    return ok && !info.title.empty();
}

} // namespace

std::string normalizeId(const std::string &id)
{
    std::string out;
    for (char c : id) {
        if (std::isalnum(static_cast<unsigned char>(c))) out += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return out;
}

bool isGameFile(const std::string &name)
{
    const std::string l = lower(name);
    for (const char *ext : {".iso", ".cso", ".zso", ".dax", ".pbp"}) {
        const size_t n = std::strlen(ext);
        if (l.size() > n && l.compare(l.size() - n, n, ext) == 0) return true;
    }
    return false;
}

bool read(const std::string &path, Info &info)
{
    info = Info();
    const std::string l = lower(path);
    if (l.size() > 4 && l.compare(l.size() - 4, 4, ".pbp") == 0) return readPbp(path, info);
    Disc disc(path);
    if (!disc.ok()) return false;
    std::string sfo;
    if (!disc.file("PARAM.SFO", sfo)) return false;
    info.title = sfoValue(sfo, "TITLE");
    info.id = normalizeId(sfoValue(sfo, "DISC_ID"));
    info.category = sfoValue(sfo, "CATEGORY");
    if (!disc.file("ICON0.PNG", info.icon) || info.icon.compare(0, 4, "\x89PNG") != 0) info.icon.clear();
    return !info.title.empty();
}

bool writeLauncherBoot(const std::string &ux0, const std::string &gamePath, std::string &error)
{
    std::string boot;
    if (!fs::fileExists(ux0 + "/app/RETROLNCR/eboot.bin") ||
        !fs::readFile(ux0 + "/app/RETROFLOW/payloads/boot.bin", boot) || boot.size() < 0x140) {
        error = "nolauncher";
        return false;
    }
    // 0x40: the game's path, 256 bytes, lowercase, "ux0:/pspemu/" written
    // "ux0:pspemu/" (as RetroFlow writes it).
    std::string path = lower(gamePath);
    const size_t slash = path.find(":/pspemu/");
    if (slash != std::string::npos) path.erase(slash + 1, 1);
    if (path.size() > 255) {
        error = "path";
        return false;
    }
    std::memset(&boot[0x40], 0, 0x100);
    std::memcpy(&boot[0x40], path.data(), path.size());
    const uint32_t driver = 1, executable = 0; // Inferno, EBOOT.BIN: RetroFlow's defaults
    std::memcpy(&boot[0x04], &driver, 4);
    std::memcpy(&boot[0x08], &executable, 4);
    const std::string data = ux0 + "/app/RETROLNCR/data";
    fs::makeDirectories(data);
    fs::removeFile(data + "/boot.inf");
    fs::removeFile(data + "/config.bin");
    if (!fs::writeFile(data + "/boot.bin", boot)) {
        error = "write";
        return false;
    }
    return true;
}

} // namespace psp
