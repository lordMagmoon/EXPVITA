#include "saves.hpp"

#include "fs_util.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace saves {

namespace {

// Deletes a file or folder with everything in it (nothing when it is not there).
void erase(const std::string &path)
{
    if (!fileops::exists(path)) return;
    struct Quiet : fileops::Observer {
        bool cancelRequested() override { return false; }
    } quiet;
    uint64_t done = 0;
    fileops::remove(path, quiet, done, 0);
}

} // namespace

std::vector<std::string> folders(const std::string &savedataRoot, const std::string &id, bool psp)
{
    std::vector<std::string> found;
    if (id.empty()) return found;
    if (!psp) {
        const std::string folder = savedataRoot + "/" + id;
        if (fs::directoryExists(folder)) found.push_back(folder);
        return found;
    }
    for (const std::string &name : fs::listFolders(savedataRoot)) {
        if (name.compare(0, id.size(), id) == 0) found.push_back(savedataRoot + "/" + name);
    }
    std::sort(found.begin(), found.end());
    return found;
}

std::vector<Copy> copies(const std::string &backupRoot, const std::string &id)
{
    std::vector<Copy> list;
    const std::string root = backupRoot + "/" + id;
    for (const std::string &name : fs::listFolders(root)) {
        if (name.find(".part") != std::string::npos) continue;
        Copy copy;
        copy.name = name;
        copy.path = root + "/" + name;
        copy.bytes = fileops::measure(copy.path).bytes;
        list.push_back(copy);
    }
    std::sort(list.begin(), list.end(), [](const Copy &a, const Copy &b) { return a.name > b.name; });
    return list;
}

fileops::Result backup(const std::vector<std::string> &saveFolders, const std::string &backupRoot,
                       const std::string &id, const std::string &stamp,
                       fileops::Observer &observer)
{
    fileops::Result result;
    if (saveFolders.empty()) {
        result.status = fileops::Status::Failed;
        result.message = "no save";
        return result;
    }
    const std::string target = backupRoot + "/" + id + "/" + stamp;
    const std::string part = target + ".part";
    erase(part);
    fs::makeDirectories(part);
    uint64_t total = 0, done = 0;
    for (const std::string &folder : saveFolders) total += fileops::measure(folder).bytes;
    for (const std::string &folder : saveFolders) {
        result = fileops::copy(folder, part + "/" + fileops::name(folder), observer, done, total);
        if (result.status != fileops::Status::Ok) {
            erase(part);
            return result;
        }
    }
    // Only a whole copy takes its name.
    if (!fs::renameFile(part, target)) {
        erase(part);
        result.status = fileops::Status::Failed;
        result.message = "rename";
    }
    return result;
}

fileops::Result restore(const Copy &copy, const std::string &savedataRoot,
                        fileops::Observer &observer)
{
    fileops::Result result;
    const auto names = fs::listFolders(copy.path);
    if (names.empty()) {
        result.status = fileops::Status::Failed;
        result.message = "empty";
        return result;
    }
    fs::makeDirectories(savedataRoot);
    uint64_t total = fileops::measure(copy.path).bytes, done = 0;
    for (const std::string &name : names) {
        const std::string live = savedataRoot + "/" + name;
        const std::string incoming = live + ".expvita-new";
        const std::string old = live + ".expvita-old";
        erase(incoming);
        result = fileops::copy(copy.path + "/" + name, incoming, observer, done, total);
        if (result.status != fileops::Status::Ok) {
            erase(incoming);
            return result;
        }
        erase(old);
        const bool had = fs::directoryExists(live);
        if (had && !fs::renameFile(live, old)) {
            erase(incoming);
            result.status = fileops::Status::Failed;
            result.message = "rename";
            return result;
        }
        if (!fs::renameFile(incoming, live)) {
            if (had) fs::renameFile(old, live); // the save as it was
            erase(incoming);
            result.status = fileops::Status::Failed;
            result.message = "rename";
            return result;
        }
        if (had) erase(old);
    }
    return result;
}

std::string stamp(int64_t seconds)
{
    const time_t t = static_cast<time_t>(seconds);
    struct tm parts {};
    gmtime_r(&t, &parts);
    char text[80];
    std::snprintf(text, sizeof text, "%04d-%02d-%02d %02d.%02d.%02d", parts.tm_year + 1900,
                  parts.tm_mon + 1, parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec);
    return text;
}

} // namespace saves
