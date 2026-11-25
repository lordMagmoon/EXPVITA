#include "library.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"
#include "sfo.hpp"
#include "text.hpp"

#include <algorithm>
#include <cctype>

namespace library {

namespace {

// RetroFlow's folders and the cores it recommends (RetroFlow Launcher by
// jimbob4000, index.lua: romsMainDir and RecommendedCores).
struct Known {
    const char *id, *label, *folder, *core;
    const char *online; // RetroFlow's folder in hexflow-covers/Covers, "" for none
};

const Known Systems[] = {
    {"PS1", "PlayStation", "Sony - PlayStation - RetroArch", "pcsx_rearmed_libretro", ""},
    {"SNES", "Super Nintendo", "Nintendo - Super Nintendo Entertainment System", "snes9x2005_libretro", "Retro/SNES/Covers"},
    {"NES", "NES", "Nintendo - Nintendo Entertainment System", "quicknes_libretro", "Retro/NES/Covers"},
    {"GBA", "Game Boy Advance", "Nintendo - Game Boy Advance", "gpsp_libretro", "Retro/GBA/Covers"},
    {"GBC", "Game Boy Color", "Nintendo - Game Boy Color", "gambatte_libretro", "Retro/GBC/Covers"},
    {"GB", "Game Boy", "Nintendo - Game Boy", "gambatte_libretro", "Retro/GB/Covers"},
    {"MD", "Mega Drive / Genesis", "Sega - Mega Drive - Genesis", "genesis_plus_gx_libretro", "Retro/MD/Covers"},
    {"SMS", "Master System", "Sega - Master System - Mark III", "smsplus_libretro", "Retro/SMS/Covers"},
    {"GG", "Game Gear", "Sega - Game Gear", "smsplus_libretro", "Retro/GG/Covers"},
    {"SEGA_CD", "Sega CD", "Sega - Mega-CD - Sega CD", "genesis_plus_gx_libretro", "Retro/SEGA_CD/Covers"},
    {"s32X", "Sega 32X", "Sega - 32X", "picodrive_libretro", "Retro/32X/Covers"},
    {"PCE", "PC Engine", "NEC - PC Engine", "mednafen_pce_fast_libretro", "Retro/PCE/Covers"},
    {"PCECD", "PC Engine CD", "NEC - PC Engine CD", "mednafen_pce_fast_libretro", "Retro/PCE_CD/Covers"},
    {"TG16", "TurboGrafx-16", "NEC - TurboGrafx 16", "mednafen_pce_fast_libretro", "Retro/TG16/Covers"},
    {"TGCD", "TurboGrafx-CD", "NEC - TurboGrafx CD", "mednafen_pce_fast_libretro", "Retro/TG_CD/Covers"},
    {"NEOGEO", "Neo Geo", "SNK - Neo Geo - FBA 2012", "fbalpha2012_neogeo_libretro", "Retro/NEOGEO/Covers"},
    {"NGPC", "Neo Geo Pocket Color", "SNK - Neo Geo Pocket Color", "mednafen_ngp_libretro", "Retro/NEOGEO_PC/Covers"},
    {"FBA", "FBA 2012", "FBA 2012", "fbalpha2012_libretro", "Retro/MAME/Covers"},
    {"MAME_2003_PLUS", "MAME 2003 Plus", "MAME 2003 Plus", "mame2003_plus_libretro", "Retro/MAME/Covers"},
    {"MAME_2000", "MAME 2000", "MAME 2000", "mame2000_libretro", "Retro/MAME/Covers"},
    {"WSWAN", "WonderSwan", "Bandai - WonderSwan", "mednafen_wswan_libretro", "Retro/WSWAN/Covers"},
    {"WSWAN_COL", "WonderSwan Color", "Bandai - WonderSwan Color", "mednafen_wswan_libretro", "Retro/WSWAN_COL/Covers"},
    {"ATARI_2600", "Atari 2600", "Atari - 2600", "stella2014_libretro", "Retro/ATARI_2600/Covers"},
    {"ATARI_5200", "Atari 5200", "Atari - 5200", "atari800_libretro", "Retro/ATARI_5200/Covers"},
    {"ATARI_7800", "Atari 7800", "Atari - 7800", "prosystem_libretro", "Retro/ATARI_7800/Covers"},
    {"ATARI_LYNX", "Atari Lynx", "Atari - Lynx", "handy_libretro", "Retro/ATARI_LYNX/Covers"},
    {"ATARI_ST", "Atari ST", "Atari - ST", "hatari_libretro", "Retro/ATARI_ST/Covers"},
    {"COLECOVISION", "ColecoVision", "Coleco - ColecoVision", "bluemsx_libretro", "Retro/COLECOVISION/Covers"},
    {"VECTREX", "Vectrex", "GCE - Vectrex", "vecx_libretro", "Retro/VECTREX/Covers"},
    {"C64", "Commodore 64", "Commodore - 64", "vice_x64_libretro", "Retro/C64/Covers"},
    {"AMIGA", "Amiga", "Commodore - Amiga", "puae_libretro", "Retro/AMIGA/Covers"},
    {"MSX1", "MSX", "Microsoft - MSX", "fmsx_libretro", "Retro/MSX/Covers"},
    {"MSX2", "MSX2", "Microsoft - MSX2", "fmsx_libretro", "Retro/MSX2/Covers"},
    {"ZXS", "ZX Spectrum", "Sinclair - ZX Spectrum", "fuse_libretro", "Retro/ZXS/Covers"},
    {"DOS", "DOS", "DOS", "dosbox_pure_libretro", "Retro/DOS/Covers"},
};

std::string stem(const std::string &name)
{
    const size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

std::string extension(const std::string &name)
{
    const size_t dot = name.rfind('.');
    return dot == std::string::npos ? "" : text::lower(name.substr(dot + 1));
}

// Files that sit beside games and are not games themselves.
bool companionFile(const std::string &name)
{
    static const char *const skip[] = {"txt", "nfo", "png", "jpg", "jpeg", "srm", "sav",
                                       "state", "cfg", "ini", "xml", "dat", "bin.ecm.txt"};
    const std::string ext = extension(name);
    for (const char *s : skip) {
        if (ext == s) {
            return true;
        }
    }
    return name.empty() || name[0] == '.';
}

std::string firstExisting(const std::vector<std::string> &paths)
{
    for (const std::string &path : paths) {
        if (fileops::exists(path)) {
            return path;
        }
    }
    return "";
}

bool byTitle(const Game &a, const Game &b)
{
    return text::lower(a.title) < text::lower(b.title);
}

} // namespace

std::vector<System> scan(const Places &places, const std::atomic<bool> *cancel)
{
    const auto stopped = [cancel] { return cancel != nullptr && cancel->load(); };
    std::vector<System> systems;

    // Installed Vita titles. A retail game's own files are encrypted for
    // other apps, so its name and icon come from LiveArea's copies in
    // ur0:appmeta, the way VitaShell finds them.
    System vita{"PSVITA", "PS Vita", "Sony - PlayStation Vita", "", Kind::Vita, {}};
    System homebrew{"HOMEBREW", "Homebrew", "Homebrew", "", Kind::Homebrew, {}};
    bool ok = false;
    for (const fs::Entry &app : fs::listEntries(places.ux0 + "/app", &ok, false, false)) {
        if (stopped()) {
            return systems;
        }
        if (!app.folder || app.name == places.ownTitleId || app.name.size() != 9) {
            continue;
        }
        const std::string meta = places.ur0 + "/appmeta/" + app.name;
        const std::string own = places.ux0 + "/app/" + app.name + "/sce_sys";
        sfo::Values values;
        std::string error;
        if (!sfo::read(meta + "/param.sfo", values, error)) {
            sfo::read(own + "/param.sfo", values, error);
        }
        Game game;
        game.titleId = app.name;
        game.title = values.get("TITLE");
        if (game.title.empty()) {
            game.title = app.name;
        }
        const bool retail = app.name.rfind("PCS", 0) == 0;
        // RetroFlow names these covers by title ID.
        const std::string folder = places.ux0 + "/data/RetroFlow/COVERS/" +
                                   (retail ? "Sony - PlayStation Vita/" : "Homebrew/");
        game.coverFile = folder + app.name + ".png";
        game.coverUrl = std::string(CoversBase) + (retail ? "PSVita/" : "HOMEBREW/") +
                        app.name + ".png";
        game.cover = firstExisting({game.coverFile, folder + game.title + ".png",
                                    meta + "/icon0.png", own + "/icon0.png"});
        (retail ? vita : homebrew).games.push_back(game);
    }
    for (System *s : {&vita, &homebrew}) {
        if (!s->games.empty()) {
            std::sort(s->games.begin(), s->games.end(), byTitle);
            systems.push_back(*s);
        }
    }

    // RetroArch systems, from RetroFlow's folders.
    const std::string roms = places.ux0 + "/data/RetroFlow/ROMS/";
    const std::string covers = places.ux0 + "/data/RetroFlow/COVERS/";
    for (const Known &known : Systems) {
        if (stopped()) {
            return systems;
        }
        System system{known.id, known.label, known.folder, known.core, Kind::RetroArch, {}};
        bool found = false;
        for (const fs::Entry &e : fs::listEntries(roms + known.folder, &found, false, false)) {
            if (companionFile(e.name)) {
                continue;
            }
            Game game;
            game.path = roms + known.folder + "/" + e.name;
            game.title = e.folder ? e.name : stem(e.name);
            game.coverFile = covers + known.folder + "/" + game.title + ".png";
            if (known.online[0] != '\0') {
                game.coverUrl = std::string(CoversBase) + known.online + "/" +
                                urlName(game.title) + ".png";
            }
            game.cover = firstExisting({game.coverFile,
                                        covers + known.folder + "/" + game.title + ".jpg"});
            system.games.push_back(game);
        }
        if (!system.games.empty()) {
            std::sort(system.games.begin(), system.games.end(), byTitle);
            systems.push_back(system);
        }
    }
    return systems;
}

std::string urlName(const std::string &name)
{
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : name) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string launchUri(const System &system, const Game &game)
{
    if (system.kind != Kind::RetroArch) {
        return "psgm:play?titleid=" + game.titleId;
    }
    // RetroArch reads the core from param and the game from param2, the
    // way RetroFlow sends them. On the console the ROM path is "ux0:/...".
    return std::string("psgm:play?titleid=") + RetroArchTitleId + "&param=app0:/" +
           system.core + ".self&param2=" + game.path;
}

} // namespace library
