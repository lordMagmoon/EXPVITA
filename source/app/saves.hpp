#pragma once

// Copies of a game's saves, kept in ux0:data/EXPVITA/saves/<game>/<when>.
//  - PS Vita games: ux0:user/00/savedata/<title ID>
//  - PSP games (Adrenaline): ux0:pspemu/PSP/SAVEDATA/<disc ID>* (one or more)
// A Vita save only works on the console and account it was made on, so a
// copy is for going back in time here, not for moving saves elsewhere (that
// is what Apollo Save Tool does).

#include "file_ops.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace saves {

// The folders holding a game's saves now (those that exist).
//  vita: savedataRoot is "ux0:user/00/savedata"; the folder is the title ID.
//  psp:  savedataRoot is "<pspemu>/PSP/SAVEDATA"; every folder starting with the disc ID.
std::vector<std::string> folders(const std::string &savedataRoot, const std::string &id, bool psp);

struct Copy {
    std::string name; // "2026-12-14 16.30.05"
    std::string path; // the copy's folder
    uint64_t bytes = 0;
};

// The copies kept for a game, newest first.
std::vector<Copy> copies(const std::string &backupRoot, const std::string &id);

// Copies the save folders into backupRoot/<id>/<stamp>/.
fileops::Result backup(const std::vector<std::string> &saveFolders, const std::string &backupRoot,
                       const std::string &id, const std::string &stamp,
                       fileops::Observer &observer);

// Puts a copy back into savedataRoot: each folder in the copy replaces the
// one with its name. The old folder is set aside until the new one is in
// place, then deleted.
fileops::Result restore(const Copy &copy, const std::string &savedataRoot,
                        fileops::Observer &observer);

// "2026-12-14 16.30.05" for seconds since 1970 (local time offset added).
std::string stamp(int64_t seconds);

} // namespace saves
