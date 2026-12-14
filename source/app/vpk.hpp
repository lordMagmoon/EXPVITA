#pragma once

// Installing a .vpk (a ZIP of an app) the way VitaShell does: unpack it to
// ux0:data/pkg, write sce_sys/package/head.bin for the content ID in its
// param.sfo, and hand the folder to the system's package installer
// (platform::installApp). From VitaShell's package_installer.c, Copyright
// (C) 2015-2018 TheFloW, GPLv3.

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace vpk {

struct Info {
    std::string title;     // TITLE in param.sfo
    std::string titleId;   // "VITASHELL"
    std::string version;   // APP_VER
    std::string contentId; // CONTENT_ID, may be empty
    // Its eboot.bin asks for more than a homebrew needs: VitaShell warns
    // before installing these, and so does EXP VITA.
    bool extendedPermissions = false;
    uint64_t unpackedSize = 0;
};

// Reads what a .vpk holds without installing it: param.sfo and eboot.bin
// are unpacked into scratch, which is emptied afterwards.
bool inspect(const std::string &vpkPath, const std::string &scratch, Info &info,
             std::string &error);

struct Progress {
    std::function<void(const std::string &step, uint64_t done, uint64_t total)>
        report;
    const std::atomic<bool> *cancel = nullptr;
};

// Unpacks vpkPath into workFolder (emptied first) and writes head.bin: the
// folder is then ready for the system's installer (EXP VITA's updater
// installs it while EXP VITA is closed).
bool prepare(const std::string &vpkPath, const std::string &workFolder,
             Info &info, Progress &progress, std::string &error);

// Unpacks vpkPath into workFolder (emptied first), writes head.bin and asks
// the system to install it. The work folder is emptied again at the end,
// installed or not.
bool install(const std::string &vpkPath, const std::string &workFolder,
             Info &info, Progress &progress, std::string &error);

// Writes folder/sce_sys/package/head.bin for an app with this title and
// content ID, unless one is there. False with error set when it cannot.
bool makeHeadBin(const std::string &folder, const std::string &titleId,
                 const std::string &contentId, std::string &error);

// Whether a title ID looks like the system wants it: 9 capital letters and
// digits, "ABCD12345".
bool validTitleId(const std::string &titleId);

} // namespace vpk
