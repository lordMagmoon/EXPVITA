#include "organize.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"
#include "sfo.hpp"
#include "text.hpp"

#include <zlib.h>

#include <algorithm>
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
    static const char *const ToDownloads[] = {
        "zip", "7z", "rar", "tar", "gz", "xz", "bz2", "zst",
        "png", "jpg", "jpeg", "gif", "bmp", "mp3", "mp4", "ogg",
        "txt", "pdf", "ini", "json", "xml", "log",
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
void findEmpty(const std::string &folder, int depth, std::vector<std::string> &out,
               const std::atomic<bool> *cancel)
{
    if (depth <= 0 || (cancel != nullptr && cancel->load())) {
        return;
    }
    bool ok = false;
    for (const fs::Entry &entry : fs::listEntries(folder, &ok, true, false)) {
        if (!entry.folder) {
            continue;
        }
        const std::string path = folder + "/" + entry.name;
        if (text::lower(entry.name).rfind("sce_", 0) == 0) {
            continue;
        }
        findEmpty(path, depth - 1, out, cancel);
        if (emptyFolder(path)) {
            out.push_back(path);
        }
    }
}

uint64_t le64(const std::string &data, size_t at)
{
    uint64_t value = 0;
    for (int i = 7; i >= 0; --i) {
        value = (value << 8) | uint8_t(data[at + i]);
    }
    return value;
}

uint16_t le16(const std::string &data, size_t at)
{
    return uint16_t(uint8_t(data[at]) | (uint8_t(data[at + 1]) << 8));
}

bool inflate(const std::string &data, size_t offset, size_t length,
             std::string &out)
{
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (inflateInit(&stream) != Z_OK) {
        return false;
    }
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data() + offset));
    stream.avail_in = static_cast<uInt>(length);
    char buffer[64 * 1024];
    int result = Z_OK;
    while (result == Z_OK) {
        stream.next_out = reinterpret_cast<Bytef *>(buffer);
        stream.avail_out = sizeof(buffer);
        result = ::inflate(&stream, Z_NO_FLUSH);
        out.append(buffer, sizeof(buffer) - stream.avail_out);
        if (out.size() > 256u * 1024 * 1024) {
            break; // not a real segment
        }
    }
    inflateEnd(&stream);
    return result == Z_STREAM_END;
}

void collect(const std::string &bytes, std::set<std::string> &folders)
{
    static const char *const Prefixes[] = {"ux0:data/", "ux0:/data/"};
    for (const char *prefix : Prefixes) {
        const size_t length = std::strlen(prefix);
        size_t at = 0;
        while ((at = bytes.find(prefix, at)) != std::string::npos) {
            at += length;
            std::string name;
            while (at < bytes.size()) {
                const char c = bytes[at];
                if (c == '/' || c == '\\' || c == '\0' || c == '"' ||
                    static_cast<unsigned char>(c) < 0x20) {
                    break;
                }
                name += c;
                ++at;
            }
            if (!name.empty() && name.find('%') == std::string::npos &&
                name.size() <= 64) {
                folders.insert(name);
            }
        }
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

std::set<std::string> dataFoldersIn(const std::string &eboot)
{
    std::set<std::string> folders;
    // A SELF: "SCE\0", then the offsets of the ELF header (0x40) and of the
    // table that says where each segment is and whether it is compressed
    // (0x58). Anything else is searched as it is.
    if (eboot.size() < 0x80 || eboot.compare(0, 4, "SCE\0", 4) != 0) {
        collect(eboot, folders);
        return folders;
    }
    const uint64_t elfOffset = le64(eboot, 0x40);
    const uint64_t sectionInfo = le64(eboot, 0x58);
    if (elfOffset + 0x30 > eboot.size()) {
        collect(eboot, folders);
        return folders;
    }
    const unsigned segments = le16(eboot, elfOffset + 0x2C);
    for (unsigned i = 0; i < segments && i < 64; ++i) {
        const size_t entry = sectionInfo + i * 32;
        if (entry + 32 > eboot.size()) {
            break;
        }
        const uint64_t offset = le64(eboot, entry);
        const uint64_t length = le64(eboot, entry + 8);
        const uint64_t compression = le64(eboot, entry + 16);
        if (offset > eboot.size() || length > eboot.size() - offset) {
            continue;
        }
        if (compression == 2) {
            std::string plain;
            inflate(eboot, offset, length, plain);
            collect(plain, folders);
        } else {
            collect(eboot.substr(offset, length), folders);
        }
    }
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
        std::string eboot;
        if (!fs::readFile(folder + "/eboot.bin", eboot)) {
            continue;
        }
        ++report.appsChecked;
        const auto wanted = dataFoldersIn(eboot);
        for (const std::string &name : wanted) {
            used.insert(text::lower(name));
        }
        eboot.clear();
        eboot.shrink_to_fit();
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
    for (const fs::Entry &entry : top) {
        if (stopped()) {
            return report;
        }
        if (!entry.folder) {
            continue;
        }
        const std::string path = root + "/" + entry.name;
        const std::string lower = text::lower(entry.name);
        if (lower == "data" || lower == "download" || lower == "vpk") {
            findEmpty(path, 3, empty, cancel);
        } else if (!systemFolder(entry.name)) {
            findEmpty(path, 3, empty, cancel);
            if (emptyFolder(path)) {
                empty.push_back(path);
            }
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

Applied apply(const Report &report)
{
    Applied applied;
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
            } else {
                applied.failed.push_back(finding.path + ": " + error);
            }
        } else if (finding.kind == Kind::EmptyFolder) {
            // Only if still empty: something may have arrived since the scan.
            if (emptyFolder(finding.path) && fs::removeFile(finding.path)) {
                ++applied.removed;
            } else if (emptyFolder(finding.path)) {
                class Quiet : public fileops::Observer {
                public:
                    bool cancelRequested() override { return false; }
                } quiet;
                uint64_t done = 0;
                if (fileops::remove(finding.path, quiet, done, 0).status ==
                    fileops::Status::Ok) {
                    ++applied.removed;
                } else {
                    applied.failed.push_back(finding.path);
                }
            }
        }
    }
    return applied;
}

} // namespace organize
