// PenguinDS - deteccion del cluster rapido de CPU y afinidad segura de hilos (GPLv3).
// Modificado por PenguinDS (2026-12-17): afinidad compartida entre emulacion y render 3D.
// Modificado por PenguinDS (2026-12-22): afinidad con fallback seguro y prioridad para red/invitados.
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
// Detecta el cluster rapido y aplica la afinidad al hilo que llama (fallback seguro si el kernel la rechaza).
FastCoreAffinityResult ApplyFastCoreAffinityToCurrentThread();

// Afinidad opcional para hilos secundarios/invitados (evita competir por un unico core prime).
bool ApplyBalancedAffinityForGuest(int guestIndex) noexcept;

// Intenta aplicar prioridad POSIX con fallback seguro ante restricciones OEM/CAP_SYS_NICE.
int SetCurrentThreadPrioritySafe(int primaryNice, int fallbackNice1 = -8, int fallbackNice2 = -4) noexcept;
#endif

// Devuelve el numero de nucleos en el cluster rapido (0 si es homogeneo,
// no legible o no Android). Resultado cacheado tras la primera lectura.
int GetFastCoreCount();

} // namespace penguinds
