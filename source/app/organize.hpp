#pragma once

// Auto Organize: finds what is out of place on the memory card and says what
// it would do, so the person can choose. Nothing is changed by scan(); apply()
// does only the findings it is given.
//
// - Loose files at the top of ux0: (a VPK, an archive) that belong in a
//   folder of their own.
// - Empty folders inside ux0:/download and ux0:/vpk only (the person's own).
// - Installed apps whose eboot.bin names a data folder (ports keep their
//   game files in ux0:data/<name>) that is missing or empty.

#include <atomic>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace organize {

enum class Kind { LooseFile, EmptyFolder, MissingData, EmptyData };

struct Finding {
    Kind kind = Kind::LooseFile;
    std::string path;        // the file or folder found
    std::string destination; // LooseFile: the folder it would move into
    std::string appTitle;    // Missing/EmptyData: the app that asks for it
    std::string titleId;
    uint64_t size = 0;
    bool selected = true; // what apply() acts on
};

struct Report {
    std::vector<Finding> findings;
    unsigned appsChecked = 0;
    size_t count(Kind kind) const;
};

// root is ux0: ("ux0:" on the Vita, a folder standing for it on a PC).
// progress, when set, sees the step ("files", "folders", "apps") and a count.
Report scan(const std::string &root,
            const std::function<void(const std::string &step, unsigned done,
                                     unsigned total)> &progress = nullptr,
            const std::atomic<bool> *cancel = nullptr);

struct Applied {
    unsigned moved = 0;
    unsigned removed = 0;
    std::vector<std::string> failed; // paths, with why
};

// Moves the selected loose files and removes the selected empty folders,
// writing each step to logPath (when given) for undo().
// Missing data is not fixed here; those findings are only reported.
Applied apply(const Report &report, const std::string &logPath = "");

struct Undone {
    unsigned files = 0;   // moved back
    unsigned folders = 0; // made again
    std::vector<std::string> failed;
};

// Puts back what the apply() that wrote logPath did, last step first, and
// renames the log to logPath + ".undone".
Undone undo(const std::string &logPath);

// The data folders ("ux0:data/gtasa" as "gtasa") the eboot.bin at this path
// names, unpacking its compressed segments 64 KB at a time, so a big port
// never has to fit in memory. Folder names only: a path with a format code
// ("ux0:data/%s") names none.
std::set<std::string> dataFoldersIn(const std::string &ebootPath,
                                    const std::atomic<bool> *cancel = nullptr);

// Whether a top-level folder of ux0: belongs to the system and is never
// touched ("app", "license", "tai", "sce_sys", ...).
bool systemFolder(const std::string &name);

} // namespace organize
