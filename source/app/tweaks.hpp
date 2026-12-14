#pragma once

// Per-game performance settings of two plugins, when they are installed.
// EXP VITA only edits their settings files; the plugins themselves
// (VitaGrafix: user plugin, PSVshell: kernel plugin) are set up by the person.
//
// VitaGrafix (Electry, GPLv3): ux0:data/VitaGrafix/config.txt, one section
// per game ("[PCSE00120]" then "IB=960x544", "FPS=60", "MSAA=4x"...).
// patchlist.txt says which games can change what (@IB @FB @FPS @MSAA).
//
// PSVshell (Electry): ur0:data/PSVshell/profiles/<title ID>, 40 bytes:
// "PSVS0100", then for CPU, GPU, BUS, XBAR a mode (0 default, 1 manual)
// and then the four clocks in MHz, as 32-bit little-endian numbers.

#include <array>
#include <map>
#include <string>
#include <vector>

namespace vitagrafix {

struct Support {
    bool fb = false, ib = false, fps = false, msaa = false;
    bool any() const { return fb || ib || fps || msaa; }
};

// patchlist.txt: title ID -> what can be changed for it.
std::map<std::string, Support> parsePatchlist(const std::string &text);

struct Settings {
    std::string resolution; // "960x544"; "" leaves the game's own
    std::string fps;        // "30", "60"; "" leaves the game's own
    std::string msaa;       // "OFF", "2x", "4x"; "" leaves the game's own
};

// The settings of the game's own section ("[TITLEID]") in config.txt.
Settings read(const std::string &config, const std::string &titleId);

// config.txt with the game's section set to settings: resolution goes to
// IB and/or FB (whichever the game supports), other lines of the section
// stay, a section left empty goes. Everything else stays as it was.
std::string write(const std::string &config, const std::string &titleId, const Settings &settings,
                  const Support &support);

// The choices offered.
const std::vector<std::string> &resolutions(); // "", "720x408", "840x476", "960x544"
const std::vector<std::string> &framerates();  // "", "30", "60"
const std::vector<std::string> &msaaModes();   // "", "OFF", "2x", "4x"

} // namespace vitagrafix

namespace psvshell {

enum Device { Cpu, Gpu, Bus, Xbar, DeviceCount };

constexpr const char *Version = "PSVS0100";

struct Profile {
    std::array<int, DeviceCount> mhz{}; // 0 = the default clock
};

// The clocks PSVshell offers for a device.
const std::vector<int> &steps(Device device);
int defaultMhz(Device device);

// The 40 bytes of a profile, and back. read is false for a profile of
// another PSVshell version (which EXP VITA then leaves alone).
std::string encode(const Profile &profile);
bool decode(const std::string &bytes, Profile &profile);

} // namespace psvshell
