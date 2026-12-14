#pragma once

// Sets up EXP VITA's shell plugin (plugin/expvita_ps.c) from Settings: it
// opens EXP VITA at power-on and brings it back when a game it started ends.
// Adapted from VitaOS's sysint.c (Mitchell Vizensky, GPLv3).
//
// The rules, because editing taiHEN's config is how a Vita stops starting:
//  - the config taiHEN actually reads: ux0:tai/config.txt when it exists,
//    otherwise ur0:tai/config.txt;
//  - a config that is not plain 8-bit text (UTF-16, zero bytes) is never
//    edited;
//  - the first original is kept as config.txt.before-expvita;
//  - only one line is added, under *main (a user plugin in the shell);
//    nothing ever goes under *KERNEL;
//  - at no moment is there no config: the new one is written and read back
//    beside it, the old one is renamed aside, then the new one takes the
//    name. recover() finishes or undoes a swap a power cut interrupted.
// Holding L while the Vita starts skips every plugin.

#include <string>

namespace shellplugin {

struct Places {
    std::string ux0, ur0; // "ux0:" and "ur0:" on the Vita
    std::string bundled;  // the plugin inside EXP VITA's package
};

constexpr const char *FileName = "expvita_ps.suprx";

struct State {
    std::string config;   // the config taiHEN reads, "" when there is none
    bool odd = false;     // that config cannot be edited safely
    bool listed = false;  // our line is under *main
    bool file = false;    // the plugin file is in ur0:tai
    bool current = false; // and it is the one this EXP VITA carries
    bool bundled = false; // this package has the plugin
};

State state(const Places &places);
bool install(const Places &places, std::string &error);
bool remove(const Places &places, std::string &error);
void recover(const Places &places);

// For tests: the config with our line added (add) or taken out.
std::string edited(const std::string &config, bool add, const std::string &line);
bool listedIn(const std::string &config);

} // namespace shellplugin
