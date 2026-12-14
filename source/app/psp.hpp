#pragma once

// PSP and PS1 games for Adrenaline: what is inside an ISO, CSO or
// EBOOT.PBP (title, disc ID, category, icon), and RetroFlow's Adrenaline
// launcher (the RETROLNCR bubble), which boots one game directly.
// Adapted from VitaOS's library.c and play.c (Mitchell Vizensky, GPLv3).

#include <string>

namespace psp {

struct Info {
    std::string title;
    std::string id;       // "ULUS10041", without the dash
    std::string category; // "ME" is a PS1 classic; "UG"/"EG"/"MG" are PSP
    std::string icon;     // ICON0.PNG's bytes, "" when there is none
};

// From an .iso, .cso (CISO v1) or EBOOT.PBP. False when it cannot be read;
// .zso and .dax are not read (their file name is the title).
bool read(const std::string &path, Info &info);

// "ULUS-10041" -> "ULUS10041".
std::string normalizeId(const std::string &id);

bool isGameFile(const std::string &name); // .iso .cso .zso .dax .pbp

// Writes ux0:app/RETROLNCR/data/boot.bin from RetroFlow's template so the
// launcher boots this game. False (with error) when RetroFlow or its
// launcher is missing.
bool writeLauncherBoot(const std::string &ux0, const std::string &gamePath, std::string &error);

} // namespace psp
