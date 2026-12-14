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

enum class Kind { Vita, Homebrew, RetroArch, Psp };

struct Game {
    std::string title;
    std::string titleId; // Vita and homebrew
    std::string path;    // the ROM (RetroArch) or the ISO/CSO/PBP (PSP, PS1)
    std::string cover;   // a picture to show, "" when there is none
    // Where RetroFlow keeps this game's cover, and where it downloads it
    // from (jimbob4000/hexflow-covers). coverUrl is "" when there is no
    // online cover for the system.
    std::string coverFile;
    std::string coverUrl;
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
    // Folders with Adrenaline's games (ISO/, PSP/GAME/): ux0:pspemu by
    // default, uma0:pspemu too when there is a second card.
    std::vector<std::string> pspemu;
};

// Every system with at least one game, Vita and homebrew first.
std::vector<System> scan(const Places &places, const std::atomic<bool> *cancel = nullptr);

// The name a game is remembered by (recent, collections): "id:PCSE00001" for
// apps installed on the Vita, "path:<file>" for the rest.
std::string keyOf(const System &system, const Game &game);

// The URI that opens a game ("psgm:play?titleid=...").
std::string launchUri(const System &system, const Game &game);

// RetroFlow's online covers: jimbob4000/hexflow-covers on GitHub.
constexpr const char *CoversBase =
    "https://raw.githubusercontent.com/jimbob4000/hexflow-covers/main/Covers/";

// Percent-encodes a file name for a URL path ("Chrono Trigger (USA)" ->
// "Chrono%20Trigger%20%28USA%29").
std::string urlName(const std::string &name);

// Adrenaline, and RetroFlow's launcher for it, which boots one PSP/PS1 game
// directly (EXP VITA writes its boot.bin first; see psp.hpp).
constexpr const char *AdrenalineTitleId = "PSPEMUCFW";
constexpr const char *PspLauncherTitleId = "RETROLNCR";

// The title ID of RetroArch on the Vita, which RetroArch games need.
constexpr const char *RetroArchTitleId = "RETROVITA";

} // namespace library
