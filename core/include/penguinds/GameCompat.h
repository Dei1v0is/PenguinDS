// PenguinDS - Perfiles de compatibilidad por codigo de juego DS (prefijo de 3 caracteres para cubrir todas las regiones).
// Solo protege contra degradaciones automaticas (p. ej. gobernador adaptativo o saltos agresivos);
// nunca anula ajustes explicitos elegidos por el usuario en Video Settings.
#pragma once

#include <cstring>

namespace penguinds {

struct GameCompatHints {
    const char* title = nullptr;
    bool preserveEdgeMarking = false; // el juego depende de contornos cel-shading/tinta
    bool preserveDepth24Bit = false;  // z-fighting visible si se fuerza buffer de profundidad de 16 bits
    bool enforceSafeFrameSkip = true; // protege capturas VRAM/efectos 2D-3D entre frames
    bool tightWifiTiming = false;     // sensible a latencia Ni-Fi/CMD-REPLY
};

inline GameCompatHints LookupGameCompat(const char gameCode[4]) noexcept {
    if (!gameCode || gameCode[0] == '\0') return {};
    const auto match3 = [&](const char* prefix) noexcept -> bool {
        return std::memcmp(gameCode, prefix, 3) == 0;
    };

    // Carreras y shooters 3D sensibles a profundidad Z y sincronia Ni-Fi
    if (match3("AMC")) return {"Mario Kart DS", false, true, true, true};
    if (match3("AMH")) return {"Metroid Prime Hunters", false, true, true, true};
    if (match3("ASM")) return {"Super Mario 64 DS", false, true, true, true};
    if (match3("ADK")) return {"Diddy Kong Racing DS", false, true, true, true};
    if (match3("A2D")) return {"New Super Mario Bros.", false, false, true, true};

    // Zelda y titulos cel-shading dependientes de edge marking y microfono
    if (match3("AZE")) return {"Zelda: Phantom Hourglass", true, true, true, false};
    if (match3("BKI")) return {"Zelda: Spirit Tracks", true, true, true, false};
    if (match3("BOO")) return {"Okamiden", true, true, true, false};

    // Capturas 2D/3D y efectos de pantalla
    if (match3("ACV")) return {"Castlevania: Dawn of Sorrow", false, false, true, false};
    if (match3("ACB")) return {"Castlevania: Portrait of Ruin", false, false, true, false};
    if (match3("YR9")) return {"Castlevania: Order of Ecclesia", false, false, true, false};
    if (match3("YDQ")) return {"Dragon Quest IX", true, true, true, true};
    if (match3("YIV")) return {"Dragon Quest IV", false, true, true, false};
    if (match3("YV5")) return {"Dragon Quest V", false, true, true, false};
    if (match3("YVI")) return {"Dragon Quest VI", false, true, true, false};
    if (match3("AFF")) return {"Final Fantasy III", false, true, true, false};
    if (match3("YF4")) return {"Final Fantasy IV", false, true, true, false};
    if (match3("YQU")) return {"Chrono Trigger", false, false, true, false};
    if (match3("BO5")) return {"Golden Sun: Dark Dawn", false, true, true, false};
    if (match3("BSQ")) return {"Solatorobo: Red the Hunter", true, true, true, false};

    // Titulos dependientes de microfono, lapiz tactil o capturas sensibles
    if (match3("CLJ")) return {"Mario & Luigi: Bowser's Inside Story", false, false, true, false};
    if (match3("ATK")) return {"Kirby: Canvas Curse", false, false, true, false};
    if (match3("AZW")) return {"WarioWare: Touched!", false, false, true, false};
    if (match3("ACC")) return {"Cooking Mama", false, false, true, false};
    if (match3("YCQ")) return {"Cooking Mama 2", false, false, true, false};
    if (match3("ADG") || match3("AD2") || match3("AD3") || match3("AD5") || match3("AD7")) {
        return {"Nintendogs", false, false, true, false};
    }
    if (match3("ABH")) return {"Resident Evil: Deadly Silence", false, true, true, false};
    if (match3("YGX")) return {"GTA: Chinatown Wars", true, true, true, true};
    if (match3("BGY")) return {"Electroplankton", false, false, true, false};
    if (match3("AND") || match3("ADN")) return {"Brain Age", false, false, true, false};
    if (match3("AGY")) return {"Phoenix Wright: Ace Attorney", true, false, true, false};
    if (match3("A2G")) return {"Phoenix Wright: Justice for All", true, false, true, false};

    // Pokemon DS (capturas VRAM en transiciones, batallas y sincronizacion wireless)
    if (match3("ADA") || match3("APA") || match3("CPU") ||
        match3("IPK") || match3("IPG") ||
        match3("IRB") || match3("IRA") || match3("IRE") || match3("IRD")) {
        return {"Pokemon DS", false, false, true, true};
    }

    // Otros multijugador DS populares sensibles a timing Ni-Fi
    if (match3("A8T")) return {"Mario Party DS", false, false, true, true};
    if (match3("ADM")) return {"Animal Crossing: Wild World", false, false, true, true};
    if (match3("AWR")) return {"Advance Wars: Dual Strike", false, false, true, true};
    if (match3("COL")) return {"Mario & Sonic at the Olympic Winter Games", false, true, true, true};
    if (match3("AY9")) return {"Mario & Sonic at the Olympic Games", false, true, true, true};
    if (match3("BXS")) return {"Sonic Colors", false, false, true, true};
    if (match3("CS3")) return {"Sonic & Sega All-Stars Racing", false, true, true, true};
    if (match3("ASC") || match3("A3Y")) return {"Sonic Rush", false, false, true, true};
    if (match3("YKW")) return {"Kirby Super Star Ultra", false, false, true, true};
    if (match3("YKG")) return {"Kingdom Hearts 358/2 Days", false, true, true, true};
    if (match3("AWL")) return {"The World Ends with You", true, false, true, true};
    if (match3("ARF")) return {"Rune Factory", false, false, true, true};
    if (match3("AJU")) return {"Jump Ultimate Stars", false, false, true, true};
    if (match3("ASF")) return {"Star Fox Command", false, true, true, true};
    if (match3("ATR")) return {"Tetris DS", false, false, true, true};
    if (match3("ATD")) return {"Clubhouse Games", false, false, true, true};
    if (match3("ABM")) return {"Bomberman", false, false, true, true};
    if (match3("ACL")) return {"Custom Robo Arena", false, true, true, true};
    if (match3("C24")) return {"Phantasy Star 0", false, true, true, true};
    if (match3("A6A") || match3("A6B") || match3("A6C")) {
        return {"Mega Man Star Force", false, false, true, true};
    }
    if (match3("BDY") || match3("BMO")) return {"Call of Duty DS", false, true, true, true};
    if (match3("ABL")) return {"Bleach: The Blade of Fate", false, false, true, true};
    if (match3("UOR")) return {"WarioWare: D.I.Y.", false, false, true, true};
    if (match3("B3R") || match3("C32")) return {"Pokemon Ranger / Mystery Dungeon", false, false, true, true};

    return {};
}

} // namespace penguinds
