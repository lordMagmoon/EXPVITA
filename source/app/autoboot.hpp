#pragma once

// "Open when the Vita starts", through Rinnegatamante's AutoBoot plugin: the
// plugin is set up once (it goes under *main in taiHEN's config.txt, which
// AutoPlugin 2 does), and it opens the title ID written in
// ux0:data/AutoBoot/boot.cfg. EXP VITA only reads config.txt, to tell
// whether the plugin is there, and writes boot.cfg: a mistake in config.txt
// can keep the Vita from starting, so it is never touched.

#include <string>

namespace autoboot {

struct Status {
    bool pluginInstalled = false; // AutoBoot.suprx is in a taiHEN config.txt
    std::string bootsTitleId;     // what boot.cfg names, "" when none
};

// ux0 and ur0 are "ux0:" and "ur0:" on the Vita, folders on a PC.
Status status(const std::string &ux0, const std::string &ur0);

// Makes titleId the app AutoBoot opens. The title ID that was there is kept
// in previousFile, so disable() can put it back.
bool enable(const std::string &ux0, const std::string &titleId,
            const std::string &previousFile, std::string &error);
// Puts back what boot.cfg named before enable(), or removes it.
bool disable(const std::string &ux0, const std::string &previousFile, std::string &error);

} // namespace autoboot
