#pragma once

// Is there a newer EXP VITA? GitHub's latest release of lordMagmoon/EXPVITA
// (the repository is public, so no sign-in is needed) is compared with this
// build. An app cannot install over itself while it runs, so the update is
// downloaded and unpacked here (ux0:data/EXPVITA/update/pkg) and the EXP
// VITA Updater app (EXPV00002, updater/) installs it while EXP VITA is
// closed, then opens it again. The way VitaOS does it, with thanks.

#include <string>

namespace update {

constexpr const char *LatestApi = "https://api.github.com/repos/lordMagmoon/EXPVITA/releases/latest";
constexpr const char *ReleasesPage = "https://github.com/lordMagmoon/EXPVITA/releases";
constexpr const char *UpdaterTitleId = "EXPV00002";

struct Release {
    std::string version; // "0.5.0", from the tag "v0.5.0"
    std::string vpkUrl;  // the EXPVITA.vpk attached to it
};

// From the JSON GitHub answers. False when it has no tag or no VPK.
bool parse(const std::string &json, Release &release);

// a newer than b? Versions like "0.4.1"; a leading "v" is ignored.
bool newer(const std::string &a, const std::string &b);

// The APP_VER the system wants for a version: "0.4.1" -> "00.41".
std::string appVer(const std::string &version);

} // namespace update
