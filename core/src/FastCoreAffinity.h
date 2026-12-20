// PenguinDS - deteccion del cluster rapido de CPU para hilos criticos (GPLv3).
// Modificado por PenguinDS (2026-12-17): afinidad compartida entre emulacion y render 3D.
//
// This program is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version.

#pragma once

#include <string>

namespace penguinds {

struct FastCoreAffinityResult {
    bool detected = false;
    bool applied = false;
    bool useCapacity = false;
    int selectedCount = 0;
    int schedResult = -1;
    int schedErrno = 0;
    std::string cpuSummary;
    std::string selectedSummary;
};

#ifdef __ANDROID__
// Detecta el cluster rapido y aplica la afinidad al hilo que llama.
FastCoreAffinityResult ApplyFastCoreAffinityToCurrentThread();
#endif

// Devuelve el numero de nucleos en el cluster rapido (0 si es homogeneo,
// no legible o no Android). Resultado cacheado tras la primera lectura.
int GetFastCoreCount();

} // namespace penguinds
