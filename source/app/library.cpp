#include "library.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"
#include "psp.hpp"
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

namespace {

std::string fileName(const std::string &path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

struct PspMeta {
    std::string title, id, category, icon; // icon: a saved PNG's path
};

// What is inside a PSP/PS1 game file, read once and kept in cache (a few
// lines of text and the icon), keyed by its path and size: reading a disc
// image on the memory card on every scan would be slow.
PspMeta pspMeta(const std::string &path, const std::string &cache)
{
    PspMeta meta;
    std::string key;
    for (char c : path) key += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    bool ok = false;
    int64_t size = 0;
    const std::string parent = path.substr(0, path.find_last_of('/'));
    for (const fs::Entry &e : fs::listEntries(parent, &ok, true, false)) {
        if (e.name == fileName(path)) size = e.size;
    }
    key += "_" + std::to_string(size);
    const std::string text = cache + "/" + key + ".txt", icon = cache + "/" + key + "-icon0.png";
    std::string saved;
    if (fs::readFile(text, saved)) {
        std::vector<std::string> lines;
        size_t start = 0;
        while (start <= saved.size()) {
            const size_t end = saved.find('\n', start);
            lines.push_back(saved.substr(start, end == std::string::npos ? std::string::npos : end - start));
            if (end == std::string::npos) break;
            start = end + 1;
        }
        lines.resize(3);
        meta.title = lines[0];
        meta.id = lines[1];
        meta.category = lines[2];
        if (fs::fileExists(icon)) meta.icon = icon;
        return meta;
    }
    psp::Info info;
    psp::read(path, info); // when it cannot be read, the file name is the title
    fs::makeDirectories(cache);
    fs::writeFile(text, info.title + "\n" + info.id + "\n" + info.category);
    if (!info.icon.empty() && fs::writeFile(icon, info.icon)) meta.icon = icon;
    meta.title = info.title;
    meta.id = info.id;
    meta.category = info.category;
    return meta;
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

    const std::string covers = places.ux0 + "/data/RetroFlow/COVERS/";

    // PSP and PS1 games for Adrenaline: ISO/CSO images in pspemu/ISO (and
    // one folder down), EBOOT.PBP folders in pspemu/PSP/GAME. Their name,
    // ID and icon come from inside the file, read once and kept.
    if (fs::fileExists(places.ux0 + "/app/" + AdrenalineTitleId + "/eboot.bin")) {
        System pspSystem{"PSP", "PSP", "Sony - PlayStation Portable", "", Kind::Psp, {}};
        System ps1System{"PS1_ADRENALINE", "PS1 (Adrenaline)", "Sony - PlayStation", "", Kind::Psp, {}};
        const std::string cache = places.ux0 + "/data/EXPVITA/psp";
        std::vector<std::string> files;
        const std::vector<std::string> roots =
            places.pspemu.empty() ? std::vector<std::string>{places.ux0 + "/pspemu"} : places.pspemu;
        for (const std::string &root : roots) {
            bool listed = false;
            for (const fs::Entry &e : fs::listEntries(root + "/ISO", &listed, false, false)) {
                const std::string path = root + "/ISO/" + e.name;
                if (!e.folder) {
                    if (psp::isGameFile(e.name)) files.push_back(path);
                    continue;
                }
                bool inner = false;
                for (const fs::Entry &f : fs::listEntries(path, &inner, false, false)) {
                    if (!f.folder && psp::isGameFile(f.name)) files.push_back(path + "/" + f.name);
                }
            }
            for (const fs::Entry &e : fs::listEntries(root + "/PSP/GAME", &listed, false, false)) {
                const std::string eboot = root + "/PSP/GAME/" + e.name + "/EBOOT.PBP";
                if (e.folder && fs::fileExists(eboot)) files.push_back(eboot);
            }
        }
        for (const std::string &path : files) {
            if (stopped()) {
                return systems;
            }
            const PspMeta meta = pspMeta(path, cache);
            Game game;
            game.path = path;
            game.titleId = meta.id;
            game.title = !meta.title.empty() ? meta.title : stem(fileName(path));
            const bool ps1 = meta.category == "ME";
            System &target = ps1 ? ps1System : pspSystem;
            const std::string folder = covers + target.folder + "/";
            game.coverFile = folder + (meta.id.empty() ? game.title : meta.id) + ".png";
            if (!meta.id.empty()) {
                game.coverUrl = std::string(CoversBase) + (ps1 ? "PS1/" : "PSP/") + meta.id + ".png";
            }
            game.cover = firstExisting({game.coverFile, folder + game.title + ".png", meta.icon});
            target.games.push_back(game);
        }
        for (System *s : {&pspSystem, &ps1System}) {
            if (!s->games.empty()) {
                std::sort(s->games.begin(), s->games.end(), byTitle);
                systems.push_back(*s);
            }
        }
    }

    // RetroArch systems, from RetroFlow's folders.
    const std::string roms = places.ux0 + "/data/RetroFlow/ROMS/";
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

std::string keyOf(const System &system, const Game &game)
{
    if (system.kind == Kind::Vita || system.kind == Kind::Homebrew) return "id:" + game.titleId;
    return "path:" + game.path;
}

std::string launchUri(const System &system, const Game &game)
{
    if (system.kind == Kind::Psp) {
        return std::string("psgm:play?titleid=") + PspLauncherTitleId;
    }
    if (system.kind != Kind::RetroArch) {
        return "psgm:play?titleid=" + game.titleId;
    }
    // RetroArch reads the core from param and the game from param2, the
    // way RetroFlow sends them. On the console the ROM path is "ux0:/...".
    return std::string("psgm:play?titleid=") + RetroArchTitleId + "&param=app0:/" +
           system.core + ".self&param2=" + game.path;
}

} // namespace library
