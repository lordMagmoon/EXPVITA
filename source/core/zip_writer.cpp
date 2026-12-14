#include "zip_writer.hpp"

#include "fs_util.hpp"

#include <archive.h>
#include <archive_entry.h>

#include <cstdio>
#include <ctime>
#include <fstream>

namespace archives {

namespace {

struct Walk {
    struct archive *zip;
    fileops::Observer &observer;
    uint64_t done = 0, total = 0;
    std::string error;
    std::vector<char> buffer = std::vector<char>(1u << 20);
};

bool addFile(Walk &walk, const std::string &path, const std::string &name)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        walk.error = "open " + path;
        return false;
    }
    const int64_t size = fs::fileSize(path);
    struct archive_entry *entry = archive_entry_new();
    archive_entry_set_pathname(entry, name.c_str());
    archive_entry_set_size(entry, size < 0 ? 0 : size);
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    const int64_t mtime = fs::modifiedTime(path);
    archive_entry_set_mtime(entry, mtime > 0 ? static_cast<time_t>(mtime) : std::time(nullptr), 0);
    if (archive_write_header(walk.zip, entry) != ARCHIVE_OK) {
        walk.error = archive_error_string(walk.zip) ? archive_error_string(walk.zip) : "header";
        archive_entry_free(entry);
        return false;
    }
    archive_entry_free(entry);
    while (in) {
        if (walk.observer.cancelRequested()) return false;
        in.read(walk.buffer.data(), static_cast<std::streamsize>(walk.buffer.size()));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        if (archive_write_data(walk.zip, walk.buffer.data(), static_cast<size_t>(got)) < 0) {
            walk.error = archive_error_string(walk.zip) ? archive_error_string(walk.zip) : "write";
            return false;
        }
        walk.done += static_cast<uint64_t>(got);
        walk.observer.onProgress(walk.done, walk.total, path);
    }
    return true;
}

bool addFolder(Walk &walk, const std::string &path, const std::string &name)
{
    struct archive_entry *entry = archive_entry_new();
    archive_entry_set_pathname(entry, (name + "/").c_str());
    archive_entry_set_filetype(entry, AE_IFDIR);
    archive_entry_set_perm(entry, 0755);
    archive_entry_set_mtime(entry, std::time(nullptr), 0);
    const bool ok = archive_write_header(walk.zip, entry) == ARCHIVE_OK;
    archive_entry_free(entry);
    if (!ok) {
        walk.error = "folder header";
        return false;
    }
    bool listed = false;
    for (const fs::Entry &e : fs::listEntries(path, &listed, true, false)) {
        if (walk.observer.cancelRequested()) return false;
        const std::string child = path + "/" + e.name;
        if (!(e.folder ? addFolder(walk, child, name + "/" + e.name) : addFile(walk, child, name + "/" + e.name))) {
            return false;
        }
    }
    return true;
}

} // namespace

fileops::Result compress(const std::vector<std::string> &sources, const std::string &zipPath,
                         fileops::Observer &observer, bool fast)
{
    fileops::Result result;
    Walk walk{archive_write_new(), observer, 0, 0, std::string(), std::vector<char>(1u << 20)};
    for (const std::string &source : sources) walk.total += fileops::measure(source).bytes;
    archive_write_set_format_zip(walk.zip);
    archive_write_set_options(walk.zip, fast ? "zip:compression-level=1" : "zip:compression-level=6");
    // Sizes are known up front, so ZIP64 is used only where it is needed.
    const std::string part = zipPath + ".part";
    if (archive_write_open_filename(walk.zip, part.c_str()) != ARCHIVE_OK) {
        result.status = fileops::Status::Failed;
        result.message = archive_error_string(walk.zip) ? archive_error_string(walk.zip) : "open";
        archive_write_free(walk.zip);
        return result;
    }
    bool ok = true;
    for (const std::string &source : sources) {
        const std::string name = fileops::name(source);
        ok = fileops::isFolder(source) ? addFolder(walk, source, name) : addFile(walk, source, name);
        if (!ok) break;
    }
    const bool closed = archive_write_close(walk.zip) == ARCHIVE_OK;
    archive_write_free(walk.zip);
    if (!ok || !closed) {
        std::remove(part.c_str());
        result.status = observer.cancelRequested() ? fileops::Status::Cancelled : fileops::Status::Failed;
        result.message = walk.error.empty() ? "zip" : walk.error;
        return result;
    }
    fs::removeFile(zipPath);
    if (!fs::renameFile(part, zipPath)) {
        std::remove(part.c_str());
        result.status = fileops::Status::Failed;
        result.message = "rename";
    }
    return result;
}

} // namespace archives
