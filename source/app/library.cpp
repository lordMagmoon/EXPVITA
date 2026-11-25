#include "library.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"
#include "sfo.hpp"
#include "text.hpp"

#include <algorithm>

namespace library {

namespace {

// RetroFlow's folders and the cores it recommends (RetroFlow Launcher by
// jimbob4000, index.lua: romsMainDir and RecommendedCores).
struct Known {
    const char *id, *label, *folder, *core;
};

const Known Systems[] = {
    {"PS1", "PlayStation", "Sony - PlayStation - RetroArch", "pcsx_rearmed_libretro"},
    {"SNES", "Super Nintendo", "Nintendo - Super Nintendo Entertainment System", "snes9x2005_libretro"},
    {"NES", "NES", "Nintendo - Nintendo Entertainment System", "quicknes_libretro"},
    {"GBA", "Game Boy Advance", "Nintendo - Game Boy Advance", "gpsp_libretro"},
    {"GBC", "Game Boy Color", "Nintendo - Game Boy Color", "gambatte_libretro"},
    {"GB", "Game Boy", "Nintendo - Game Boy", "gambatte_libretro"},
    {"MD", "Mega Drive / Genesis", "Sega - Mega Drive - Genesis", "genesis_plus_gx_libretro"},
    {"SMS", "Master System", "Sega - Master System - Mark III", "smsplus_libretro"},
    {"GG", "Game Gear", "Sega - Game Gear", "smsplus_libretro"},
    {"SEGA_CD", "Sega CD", "Sega - Mega-CD - Sega CD", "genesis_plus_gx_libretro"},
    {"s32X", "Sega 32X", "Sega - 32X", "picodrive_libretro"},
    {"PCE", "PC Engine", "NEC - PC Engine", "mednafen_pce_fast_libretro"},
    {"PCECD", "PC Engine CD", "NEC - PC Engine CD", "mednafen_pce_fast_libretro"},
    {"TG16", "TurboGrafx-16", "NEC - TurboGrafx 16", "mednafen_pce_fast_libretro"},
    {"TGCD", "TurboGrafx-CD", "NEC - TurboGrafx CD", "mednafen_pce_fast_libretro"},
    {"NEOGEO", "Neo Geo", "SNK - Neo Geo - FBA 2012", "fbalpha2012_neogeo_libretro"},
    {"NGPC", "Neo Geo Pocket Color", "SNK - Neo Geo Pocket Color", "mednafen_ngp_libretro"},
    {"FBA", "FBA 2012", "FBA 2012", "fbalpha2012_libretro"},
    {"MAME_2003_PLUS", "MAME 2003 Plus", "MAME 2003 Plus", "mame2003_plus_libretro"},
    {"MAME_2000", "MAME 2000", "MAME 2000", "mame2000_libretro"},
    {"WSWAN", "WonderSwan", "Bandai - WonderSwan", "mednafen_wswan_libretro"},
    {"WSWAN_COL", "WonderSwan Color", "Bandai - WonderSwan Color", "mednafen_wswan_libretro"},
    {"ATARI_2600", "Atari 2600", "Atari - 2600", "stella2014_libretro"},
    {"ATARI_5200", "Atari 5200", "Atari - 5200", "atari800_libretro"},
    {"ATARI_7800", "Atari 7800", "Atari - 7800", "prosystem_libretro"},
    {"ATARI_LYNX", "Atari Lynx", "Atari - Lynx", "handy_libretro"},
    {"ATARI_ST", "Atari ST", "Atari - ST", "hatari_libretro"},
    {"COLECOVISION", "ColecoVision", "Coleco - ColecoVision", "bluemsx_libretro"},
    {"VECTREX", "Vectrex", "GCE - Vectrex", "vecx_libretro"},
    {"C64", "Commodore 64", "Commodore - 64", "vice_x64_libretro"},
    {"AMIGA", "Amiga", "Commodore - Amiga", "puae_libretro"},
    {"MSX1", "MSX", "Microsoft - MSX", "fmsx_libretro"},
    {"MSX2", "MSX2", "Microsoft - MSX2", "fmsx_libretro"},
    {"ZXS", "ZX Spectrum", "Sinclair - ZX Spectrum", "fuse_libretro"},
    {"DOS", "DOS", "DOS", "dosbox_pure_libretro"},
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
        game.cover = firstExisting({
            places.ux0 + "/data/RetroFlow/COVERS/Sony - PlayStation Vita/" + game.title + ".png",
            places.ux0 + "/data/RetroFlow/COVERS/Sony - PlayStation Vita/" + app.name + ".png",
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
            game.cover = firstExisting({covers + known.folder + "/" + game.title + ".png",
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
