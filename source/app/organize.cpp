#include "organize.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"
#include "sfo.hpp"
#include "text.hpp"

#include <zlib.h>

#include <algorithm>
#include <functional>
#include <cstdio>
#include <cstring>

namespace organize {

namespace {

// Folders at the top of ux0: that the system, the homebrew enabler or other
// apps keep, empty or not.
const char *const SystemFolders[] = {
    "app",      "appmeta", "addcont", "bgdl",    "cache",   "calendar",
    "data",     "id.dat",  "iconlayout.ini",     "license", "mms",
    "music",    "patch",   "picture", "pspemu",  "savedata", "sce_pfs",
    "sce_sys",  "tai",     "temp",    "theme",   "user",    "video",
    "vpk",      "download", "vsh",    "rePatch", "reAddcont", "repatch",
    "readdcont", "ptmp",
};

// Files at the top of ux0: that are the system's own.
bool systemFile(const std::string &name)
{
    const std::string lower = text::lower(name);
    return lower == "id.dat" || lower == "iconlayout.ini" ||
           lower.rfind("sce_", 0) == 0 || lower.rfind('.', 0) == 0;
}

std::string extension(const std::string &name)
{
    const size_t dot = name.rfind('.');
    return dot == std::string::npos ? "" : text::lower(name.substr(dot + 1));
}

// Where a loose file belongs, or "" to leave it.
std::string homeFor(const std::string &root, const std::string &name)
{
    const std::string ext = extension(name);
    if (ext == "vpk") {
        return root + "/vpk";
    }
    // Only what a person downloads: archives and media. Never text or
    // settings (.txt, .ini, .json, .xml, .cfg, .log): a plugin or the
    // system may read one at the top of ux0: and break without it.
    static const char *const ToDownloads[] = {
        "zip", "7z", "rar", "tar", "gz", "xz", "bz2", "zst",
        "png", "jpg", "jpeg", "gif", "bmp", "mp3", "mp4", "ogg", "pdf",
    };
    for (const char *known : ToDownloads) {
        if (ext == known) {
            return root + "/download";
        }
    }
    return "";
}

bool emptyFolder(const std::string &path)
{
    bool ok = false;
    const auto entries = fs::listEntries(path, &ok, true, false);
    return ok && entries.empty();
}

// Empty folders below folder, deepest first, depth levels down.
// Lists folder once and says whether it is empty. Going on down depth levels,
// the empty folders below it are added to out, deepest first. visited counts
// the folders listed, for the progress shown.
bool findEmpty(const std::string &folder, int depth, std::vector<std::string> &out,
               const std::atomic<bool> *cancel, unsigned &visited,
               const std::function<void(unsigned)> &tick)
{
    if (cancel != nullptr && cancel->load()) {
        return false;
    }
    bool ok = false;
    const auto entries = fs::listEntries(folder, &ok, true, false);
    ++visited;
    if (tick && visited % 25 == 0) {
        tick(visited);
    }
    if (!ok) {
        return false;
    }
    if (entries.empty()) {
        return true;
    }
    if (depth <= 0) {
        return false;
    }
    for (const fs::Entry &entry : entries) {
        if (!entry.folder || text::lower(entry.name).rfind("sce_", 0) == 0) {
            continue;
        }
        const std::string path = folder + "/" + entry.name;
        if (findEmpty(path, depth - 1, out, cancel, visited, tick)) {
            out.push_back(path);
        }
    }
    return false;
}

// Looks for "ux0:data/<name>" in bytes that arrive in pieces. A name that
// runs into the end of a piece is left for the next one, which starts with
// the last bytes of this one.
class Finder {
public:
    explicit Finder(std::set<std::string> &folders) : folders_(folders) {}

    void feed(const char *bytes, size_t size)
    {
        window_.assign(tail_);
        window_.append(bytes, size);
        static const char *const Prefixes[] = {"ux0:data/", "ux0:/data/"};
        for (const char *prefix : Prefixes) {
            const size_t length = std::strlen(prefix);
            size_t at = 0;
            while ((at = window_.find(prefix, at)) != std::string::npos) {
                at += length;
                std::string name;
                bool ended = false;
                while (at < window_.size()) {
                    const char c = window_[at];
                    if (c == '/' || c == '\\' || c == '\0' || c == '"' ||
                        static_cast<unsigned char>(c) < 0x20) {
                        ended = true;
                        break;
                    }
                    name += c;
                    ++at;
                }
                if (ended && !name.empty() && name.find('%') == std::string::npos &&
                    name.size() <= 64) {
                    folders_.insert(name);
                }
            }
        }
        const size_t keep = std::min<size_t>(window_.size(), 96);
        tail_.assign(window_, window_.size() - keep, keep);
    }

private:
    std::set<std::string> &folders_;
    std::string tail_;
    std::string window_;
};

uint64_t le64(const unsigned char *at)
{
    uint64_t value = 0;
    for (int i = 7; i >= 0; --i) {
        value = (value << 8) | at[i];
    }
    return value;
}

bool readAt(FILE *file, uint64_t offset, void *out, size_t size)
{
    return std::fseek(file, static_cast<long>(offset), SEEK_SET) == 0 &&
           std::fread(out, 1, size, file) == size;
}

// Feeds length bytes from offset to the finder, unpacking them with zlib
// when packed. 64 KB at a time: a port's eboot.bin can be bigger than the
// memory EXP VITA has.
void scanPart(FILE *file, uint64_t offset, uint64_t length, bool packed, Finder &finder,
              const std::atomic<bool> *cancel)
{
    if (std::fseek(file, static_cast<long>(offset), SEEK_SET) != 0) {
        return;
    }
    std::vector<unsigned char> input(64 * 1024), output(64 * 1024);
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (packed && inflateInit(&stream) != Z_OK) {
        return;
    }
    int result = Z_OK;
    while (length > 0 && result == Z_OK && !(cancel != nullptr && cancel->load())) {
        const size_t chunk = static_cast<size_t>(std::min<uint64_t>(length, input.size()));
        const size_t got = std::fread(input.data(), 1, chunk, file);
        if (got == 0) {
            break;
        }
        length -= got;
        if (!packed) {
            finder.feed(reinterpret_cast<const char *>(input.data()), got);
            continue;
        }
        stream.next_in = input.data();
        stream.avail_in = static_cast<uInt>(got);
        while (stream.avail_in > 0 && result == Z_OK) {
            stream.next_out = output.data();
            stream.avail_out = static_cast<uInt>(output.size());
            result = ::inflate(&stream, Z_NO_FLUSH);
            finder.feed(reinterpret_cast<const char *>(output.data()),
                        output.size() - stream.avail_out);
        }
    }
    if (packed) {
        inflateEnd(&stream);
    }
}

std::string titleOf(const std::string &appFolder)
{
    sfo::Values values;
    std::string error;
    if (sfo::read(appFolder + "/sce_sys/param.sfo", values, error)) {
        const std::string title = values.get("TITLE");
        if (!title.empty()) {
            return title;
        }
    }
    return fileops::name(appFolder);
}

} // namespace

size_t Report::count(Kind kind) const
{
    return static_cast<size_t>(std::count_if(
        findings.begin(), findings.end(),
        [kind](const Finding &f) { return f.kind == kind; }));
}

bool systemFolder(const std::string &name)
{
    const std::string lower = text::lower(name);
    if (lower.rfind("sce_", 0) == 0 || lower.rfind('.', 0) == 0) {
        return true;
    }
    for (const char *folder : SystemFolders) {
        if (lower == text::lower(folder)) {
            return true;
        }
    }
    return false;
}

std::set<std::string> dataFoldersIn(const std::string &ebootPath,
                                    const std::atomic<bool> *cancel)
{
    std::set<std::string> folders;
    FILE *file = std::fopen(ebootPath.c_str(), "rb");
    if (file == nullptr) {
        return folders;
    }
    Finder finder(folders);
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    // A SELF: "SCE\0", then the offsets of the ELF header (0x40) and of the
    // table that says where each segment is and whether it is packed
    // (0x58). Anything else is searched as it is.
    unsigned char header[0x80];
    if (size < 0x80 || !readAt(file, 0, header, sizeof(header)) ||
        std::memcmp(header, "SCE\0", 4) != 0) {
        scanPart(file, 0, std::min<uint64_t>(size > 0 ? static_cast<uint64_t>(size) : 0,
                                             96ull * 1024 * 1024),
                 false, finder, cancel);
        std::fclose(file);
        return folders;
    }
    // At most 96 MB of each eboot.bin: a port names its data folders in its
    // read-only data, long before that.
    uint64_t budget = 96ull * 1024 * 1024;
    const uint64_t elfOffset = le64(header + 0x40);
    const uint64_t sectionInfo = le64(header + 0x58);
    unsigned char count[2] = {0, 0};
    unsigned segments = 0;
    if (readAt(file, elfOffset + 0x2C, count, 2)) {
        segments = count[0] | (count[1] << 8);
    }
    for (unsigned i = 0; i < segments && i < 64; ++i) {
        unsigned char entry[32];
        if (!readAt(file, sectionInfo + i * 32, entry, sizeof(entry))) {
            break;
        }
        const uint64_t offset = le64(entry);
        const uint64_t length = le64(entry + 8);
        const uint64_t compression = le64(entry + 16);
        const uint64_t encryption = le64(entry + 24);
        if (offset > static_cast<uint64_t>(size) ||
            length > static_cast<uint64_t>(size) - offset) {
            continue;
        }
        // Encrypted (a retail game's eboot.bin): nothing readable in it, and
        // reading it is what took minutes per game.
        if (encryption == 1) {
            continue;
        }
        if (budget == 0) {
            break;
        }
        const uint64_t take = std::min<uint64_t>(length, budget);
        budget -= take;
        scanPart(file, offset, take, compression == 2, finder, cancel);
    }
    std::fclose(file);
    return folders;
}

Report scan(const std::string &root,
            const std::function<void(const std::string &, unsigned, unsigned)>
                &progress,
            const std::atomic<bool> *cancel)
{
    Report report;
    const auto stopped = [cancel] { return cancel != nullptr && cancel->load(); };

    // Loose files at the top.
    bool ok = false;
    const auto top = fs::listEntries(root, &ok, true, false);
    if (progress) {
        progress("files", 0, static_cast<unsigned>(top.size()));
    }
    for (const fs::Entry &entry : top) {
        if (entry.folder || systemFile(entry.name)) {
            continue;
        }
        const std::string home = homeFor(root, entry.name);
        if (home.empty()) {
            continue;
        }
        Finding finding;
        finding.kind = Kind::LooseFile;
        finding.path = root + "/" + entry.name;
        finding.destination = home;
        finding.size = entry.size > 0 ? static_cast<uint64_t>(entry.size) : 0;
        report.findings.push_back(finding);
    }

    // Apps and the data folders their eboot.bin names, first: the folders
    // they use are never offered for deletion below, even when empty.
    std::set<std::string> used = {"expvita", "pkg"};
    bool appsOk = false;
    const auto apps = fs::listEntries(root + "/app", &appsOk, false, false);
    unsigned done = 0;
    for (const fs::Entry &app : apps) {
        if (stopped()) {
            return report;
        }
        if (progress) {
            progress("apps", done, static_cast<unsigned>(apps.size()));
        }
        ++done;
        if (!app.folder) {
            continue;
        }
        const std::string folder = root + "/app/" + app.name;
        const std::string eboot = folder + "/eboot.bin";
        if (!fileops::exists(eboot)) {
            continue;
        }
        ++report.appsChecked;
        const auto wanted = dataFoldersIn(eboot, cancel);
        for (const std::string &name : wanted) {
            used.insert(text::lower(name));
        }
        if (wanted.empty()) {
            continue;
        }
        const std::string title = titleOf(folder);
        for (const std::string &name : wanted) {
            const std::string data = root + "/data/" + name;
            Finding finding;
            finding.path = data;
            finding.appTitle = title;
            finding.titleId = app.name;
            finding.selected = false;
            if (!fileops::exists(data)) {
                finding.kind = Kind::MissingData;
            } else if (fileops::isFolder(data) && emptyFolder(data)) {
                finding.kind = Kind::EmptyData;
            } else {
                continue;
            }
            report.findings.push_back(finding);
        }
    }
    if (progress) {
        progress("apps", done, done);
    }

    // Empty folders: in the top's own folders, and inside data, download
    // and vpk, where apps and people leave them.
    if (progress) {
        progress("folders", 0, 0);
    }
    std::vector<std::string> empty;
    unsigned visited = 0;
    const auto tick = [&progress](unsigned count) {
        if (progress) {
            progress("folders", count, 0);
        }
    };
    for (const fs::Entry &entry : top) {
        if (stopped()) {
            return report;
        }
        if (!entry.folder) {
            continue;
        }
        const std::string path = root + "/" + entry.name;
        const std::string lower = text::lower(entry.name);
        // Only the person's own folders. A folder at the top of ux0: or in
        // ux0:data may be empty on purpose (the system, a plugin, an app
        // that never creates it again), and deleting one broke a Vita.
        if (lower == "download" || lower == "vpk") {
            findEmpty(path, 3, empty, cancel, visited, tick);
        }
    }
    const std::string dataRoot = text::lower(root + "/data/");
    for (const std::string &path : empty) {
        const std::string lower = text::lower(path);
        if (lower.compare(0, dataRoot.size(), dataRoot) == 0) {
            const std::string rest = lower.substr(dataRoot.size());
            if (used.count(rest.substr(0, rest.find('/')))) {
                continue;
            }
        }
        Finding finding;
        finding.kind = Kind::EmptyFolder;
        finding.path = path;
        report.findings.push_back(finding);
    }

    return report;
}

Applied apply(const Report &report, const std::string &logPath)
{
    Applied applied;
    // Everything done, line by line, so undo() can put it back.
    std::string log;
    const auto record = [&](const std::string &line) {
        log += line + "\n";
        if (!logPath.empty()) {
            fs::writeFile(logPath, log);
        }
    };
    for (const Finding &finding : report.findings) {
        if (!finding.selected) {
            continue;
        }
        if (finding.kind == Kind::LooseFile) {
            fs::makeDirectories(finding.destination);
            std::string target =
                finding.destination + "/" + fileops::name(finding.path);
            // Never over something already there: "a (2).vpk" instead.
            if (fileops::exists(target)) {
                const std::string name = fileops::name(finding.path);
                const size_t dot = name.rfind('.');
                const std::string stem = dot == std::string::npos ? name : name.substr(0, dot);
                const std::string ext = dot == std::string::npos ? "" : name.substr(dot);
                for (int n = 2; n < 1000 && fileops::exists(target); ++n) {
                    target = finding.destination + "/" + stem + " (" +
                             std::to_string(n) + ")" + ext;
                }
            }
            std::string error;
            if (fileops::move(finding.path, target, error)) {
                ++applied.moved;
                record("MOVE\t" + finding.path + "\t" + target);
            } else {
                applied.failed.push_back(finding.path + ": " + error);
            }
        } else if (finding.kind == Kind::EmptyFolder) {
            // Only if still empty: something may have arrived since the scan.
            if (emptyFolder(finding.path) && fs::removeFile(finding.path)) {
                ++applied.removed;
                record("RMDIR\t" + finding.path);
            } else if (emptyFolder(finding.path)) {
                class Quiet : public fileops::Observer {
                public:
                    bool cancelRequested() override { return false; }
                } quiet;
                uint64_t done = 0;
                if (fileops::remove(finding.path, quiet, done, 0).status ==
                    fileops::Status::Ok) {
                    ++applied.removed;
                    record("RMDIR\t" + finding.path);
                } else {
                    applied.failed.push_back(finding.path);
                }
            }
        }
    }
    return applied;
}

Undone undo(const std::string &logPath)
{
    Undone undone;
    std::string log;
    if (!fs::readFile(logPath, log)) {
        return undone;
    }
    std::vector<std::string> lines;
    size_t start = 0;
    while (start < log.size()) {
        const size_t end = log.find('\n', start);
        lines.push_back(log.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    // Last done, first undone.
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        const std::string &line = *it;
        if (line.rfind("RMDIR\t", 0) == 0) {
            const std::string path = line.substr(6);
            if (fs::makeDirectories(path)) {
                ++undone.folders;
            } else {
                undone.failed.push_back(path);
            }
        } else if (line.rfind("MOVE\t", 0) == 0) {
            const std::string rest = line.substr(5);
            const size_t tab = rest.find('\t');
            if (tab == std::string::npos) continue;
            const std::string from = rest.substr(0, tab), to = rest.substr(tab + 1);
            std::string error;
            if (!fileops::exists(from) && fileops::exists(to) && fileops::move(to, from, error)) {
                ++undone.files;
            } else {
                undone.failed.push_back(from);
            }
        }
    }
    fs::removeFile(logPath + ".undone");
    fs::renameFile(logPath, logPath + ".undone");
    return undone;
}

} // namespace organize
