#pragma once

// The games the launcher shows, by system: PS Vita games and homebrew
// installed on the console, and the RetroArch systems with ROMs in
// RetroFlow's folders (ux0:data/RetroFlow/ROMS/<system>), with the covers
// RetroFlow keeps (ux0:data/RetroFlow/COVERS/<system>). How each opens is
// RetroFlow's: "psgm:play?titleid=RETROVITA&param=<core>&param2=<rom>" for
// RetroArch, the game's own title ID for Vita titles.

#include <atomic>
#include <string>
#include <vector>

namespace library {

enum class Kind { Vita, Homebrew, RetroArch };

struct Game {
    std::string title;
    std::string titleId; // Vita and homebrew
    std::string path;    // the ROM, for RetroArch
    std::string cover;   // a picture to show, "" when there is none
};

struct System {
    std::string id;     // "SNES"
    std::string label;  // "Super Nintendo"
    std::string folder; // RetroFlow's folder name, "Nintendo - Super Nintendo..."
    std::string core;   // RetroArch core file, "snes9x2005_libretro"
    Kind kind = Kind::RetroArch;
    std::vector<Game> games;
};

struct Places {
    std::string ux0;     // "ux0:" on the Vita, a folder on a PC
    std::string ur0;     // where LiveArea keeps app icons (ur0:appmeta)
    std::string ownTitleId = "EXPV00001";
};

// Every system with at least one game, Vita and homebrew first.
std::vector<System> scan(const Places &places, const std::atomic<bool> *cancel = nullptr);

// The URI that opens a game ("psgm:play?titleid=...").
std::string launchUri(const System &system, const Game &game);

// The title ID of RetroArch on the Vita, which RetroArch games need.
constexpr const char *RetroArchTitleId = "RETROVITA";

} // namespace library
