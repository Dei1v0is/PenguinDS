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

// En SoCs big.LITTLE con exactamente 2 nucleos rapidos (p. ej. MT6769 2xA75+6xA55) y 1 invitado,
// fija Host en el nucleo rapido 0 y Guest 1 en el nucleo rapido 1 (coreSlot 0 o 1).
// Pasar enabled=false restaura la afinidad del cluster rapido completo.
void SetHostDualBigCorePinning(bool enabled) noexcept;
bool IsHostDualBigCorePinningActive() noexcept;
bool ApplyDedicatedFastCoreAffinity(int coreSlot) noexcept;
void ApplyLittleCoreAffinityIfAvailable() noexcept;

// Intenta aplicar prioridad POSIX con fallback seguro ante restricciones OEM/CAP_SYS_NICE.
int SetCurrentThreadPrioritySafe(int primaryNice, int fallbackNice1 = -8, int fallbackNice2 = -4) noexcept;

// Revisa si el cluster rapido sufre thermal throttling (scaling_max_freq <= 75% de cpuinfo_max_freq)
// y amplia temporalmente la afinidad del Host (emu + 3D) a todos los nucleos en linea con histeresis.
void UpdateHostThermalAffinity() noexcept;

// Indica temporalmente que los hilos auxiliares creados en este hilo (p. ej. render 3D)
// pertenecen a un invitado headless y deben compartir todos los nucleos via EAS.
class ScopedGuestThreadHint {
public:
    explicit ScopedGuestThreadHint(bool isGuest) noexcept;
    ~ScopedGuestThreadHint() noexcept;
    ScopedGuestThreadHint(const ScopedGuestThreadHint&) = delete;
    ScopedGuestThreadHint& operator=(const ScopedGuestThreadHint&) = delete;
private:
    bool prev_ = false;
};
#else
inline void UpdateHostThermalAffinity() noexcept {}
inline void SetHostDualBigCorePinning(bool) noexcept {}
inline bool IsHostDualBigCorePinningActive() noexcept { return false; }
inline bool ApplyDedicatedFastCoreAffinity(int) noexcept { return false; }
inline void ApplyLittleCoreAffinityIfAvailable() noexcept {}
class ScopedGuestThreadHint {
public:
    explicit ScopedGuestThreadHint(bool) noexcept {}
};
#endif

// Devuelve el numero de nucleos en el cluster rapido (0 si es homogeneo,
// no legible o no Android). Resultado cacheado tras la primera lectura.
int GetFastCoreCount();

} // namespace penguinds
