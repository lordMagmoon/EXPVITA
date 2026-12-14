#include "livearea.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"
#include "platform.hpp"
#include "sfo.hpp"
#include "vpk.hpp"

namespace livearea {

std::vector<App> installed(const std::string &ux0, const std::string &ownTitleId)
{
    std::vector<App> apps;
    bool ok = false;
    for (const fs::Entry &e : fs::listEntries(ux0 + "/app", &ok, false, false)) {
        if (!e.folder || e.name == ownTitleId || !vpk::validTitleId(e.name)) continue;
        const std::string folder = ux0 + "/app/" + e.name;
        sfo::Values values;
        std::string error;
        if (!sfo::read(folder + "/sce_sys/param.sfo", values, error)) continue;
        App app;
        app.titleId = e.name;
        app.title = values.get("TITLE").empty() ? e.name : values.get("TITLE");
        app.folder = folder;
        apps.push_back(app);
    }
    return apps;
}

Outcome refresh(const std::string &ux0, const std::vector<App> &apps, const std::vector<int> &registered,
                const std::function<void(size_t, size_t, const std::string &)> &progress)
{
    Outcome outcome;
    std::vector<size_t> todo;
    for (size_t i = 0; i < apps.size() && i < registered.size(); ++i) {
        if (registered[i] == 0) todo.push_back(i);
    }
    const std::string tempRoot = ux0 + "/temp";
    const std::string temp = tempRoot + "/app";
    struct Quiet : fileops::Observer {
        bool cancelRequested() override { return false; }
    } quiet;
    for (size_t n = 0; n < todo.size(); ++n) {
        const App &app = apps[todo[n]];
        if (progress) progress(n, todo.size(), app.title);
        sfo::Values values;
        std::string error;
        sfo::read(app.folder + "/sce_sys/param.sfo", values, error);
        // A homebrew installed by hand may have no head.bin: the installer
        // needs one (the same file a VPK install makes). A retail game's is
        // its own and is never made up.
        const bool retail = app.titleId.compare(0, 3, "PCS") == 0;
        if (retail && !fs::fileExists(app.folder + "/sce_sys/package/head.bin")) {
            outcome.failed.push_back(app.title + ": no head.bin");
            continue;
        }
        if (!retail && !vpk::makeHeadBin(app.folder, app.titleId, values.get("CONTENT_ID"), error)) {
            outcome.failed.push_back(app.title + ": head.bin (" + error + ")");
            continue;
        }
        // Whatever an earlier attempt left in temp goes first.
        if (fileops::exists(temp)) {
            uint64_t done = 0;
            fileops::remove(temp, quiet, done, 0);
        }
        fs::makeDirectories(tempRoot);
        std::string moveError;
        if (!fileops::move(app.folder, temp, moveError)) {
            outcome.failed.push_back(app.title + ": " + moveError);
            continue;
        }
        const int code = platform::installApp(temp, app.titleId, error);
        if (code < 0) {
            // Back where it was.
            if (!fileops::move(temp, app.folder, moveError)) {
                outcome.stuck = temp;
                outcome.failed.push_back(app.title + ": " + error);
                break; // ux0:temp/app is taken: nothing else can go through it
            }
            outcome.failed.push_back(app.title + ": " + error);
            continue;
        }
        // The installer moves the folder into ux0:app; on a PC it copies.
        if (fileops::exists(temp) && fileops::exists(app.folder)) {
            uint64_t done = 0;
            fileops::remove(temp, quiet, done, 0);
        }
        outcome.restored.push_back(app.title);
    }
    if (progress) progress(todo.size(), todo.size(), "");
    return outcome;
}

} // namespace livearea
