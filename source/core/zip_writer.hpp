#pragma once

// Makes a ZIP from files and folders (Files → Compress to ZIP), with
// libarchive. Each source goes in under its own name; folders with
// everything in them. Large files go through in pieces; ZIP64 past 4 GB.

#include "file_ops.hpp"

#include <string>
#include <vector>

namespace archives {

// Writes zipPath (first as zipPath + ".part", renamed when complete).
// fast picks the quickest compression (the Vita's CPU is slow); otherwise
// the usual level.
fileops::Result compress(const std::vector<std::string> &sources, const std::string &zipPath,
                         fileops::Observer &observer, bool fast = true);

} // namespace archives
