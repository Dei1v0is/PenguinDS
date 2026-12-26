// PenguinDS - sistema opcional de diagnostico y captura de crashes nativos (GPLv3).
#pragma once

#include <atomic>
#include <cstdint>
#include <string>

namespace penguinds::diag {

// Rama atomica unica: cuando esta desactivado el sobrecoste es despreciable.
extern std::atomic<bool> g_enabled;

inline bool IsEnabled() noexcept {
    return g_enabled.load(std::memory_order_relaxed);
}

void SetEnabled(bool enabled) noexcept;

// Tipos de evento discretos (JSON Lines).
enum EventKind : int32_t {
    kEventLifecycle = 1,
    kEventMic = 2,
    kEventAudio = 3,
    kEventGl = 4,
    kEventRom = 5,
    kEventMultiplayer = 6,
    kEventSupport = 7,
    kEventError = 8,
};

// Sin locks ni asignaciones dinamicas; seguro desde hilos de emulacion, render, audio o red.
void RecordEvent(int32_t kind, int32_t code, const char* tag, const char* detail) noexcept;

uint64_t GetDroppedEventsCount() noexcept;

// Drena los eventos pendientes como lineas JSON separadas por '\n'. Solo desde hilo escritor Kotlin.
std::string DrainEventsJsonLines();

// Instala el manejador async-signal-safe con sigaltstack sobre un fd preabierto.
// Debe llamarse ANTES de ARMJIT_Memory::RegisterFaultHandler() para respetar FastMemory.
bool InstallNativeCrashHandler(const char* crashLogPath) noexcept;

// Lee y devuelve el estado de CPU/memoria del proceso (/proc/self/stat y /proc/self/status).
struct ProcMetrics {
    uint64_t rssKb = 0;
    uint64_t vmHwmKb = 0;
    uint64_t utimeTicks = 0;
    uint64_t stimeTicks = 0;
    int32_t threadCount = 0;
};
ProcMetrics ReadProcMetrics() noexcept;

// Devuelve un salt efimero por proceso para anonimizar IDs de sala/sesion en diagnostico.
uint64_t SessionAnonSalt() noexcept;

// Helper de escape JSON seguro.
std::string EscapeJson(const char* in);

} // namespace penguinds::diag
