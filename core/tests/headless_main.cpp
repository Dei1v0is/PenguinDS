// Runner de prueba sin pantalla (Linux/WSL):
//   ./penguinds_headless                -> consola sin cartucho, 120 frames (humo)
//   ./penguinds_headless juego.nds 600  -> carga la ROM y corre 600 frames
//   ./penguinds_headless juego.nds --state antes.state --replay entrada.csv
#include <chrono>
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <limits>
#include <memory>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>

#include "penguinds/Emulator.h"

static uint64_t HashPixels(const uint32_t* pixels) {
    uint64_t hash = 14695981039346656037ULL;
    const auto* bytes = reinterpret_cast<const uint8_t*>(pixels);
    constexpr size_t byteCount = penguinds::kScreenW * penguinds::kScreenH * sizeof(uint32_t);
    for (size_t i = 0; i < byteCount; i++) {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

static double Percentile(std::vector<double>& sortedValues, double percentile) {
    if (sortedValues.empty()) return 0.0;
    const double position = (sortedValues.size() - 1) * percentile;
    const size_t lower = static_cast<size_t>(position);
    const size_t upper = std::min(lower + 1, sortedValues.size() - 1);
    const double fraction = position - lower;
    return sortedValues[lower] + (sortedValues[upper] - sortedValues[lower]) * fraction;
}

static void DumpPPM(const char* path, const uint32_t* top, const uint32_t* bottom) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    std::fprintf(f, "P6\n%d %d\n255\n", penguinds::kScreenW, penguinds::kScreenH * 2);
    for (int s = 0; s < 2; s++) {
        const uint32_t* p = s == 0 ? top : bottom;
        for (int i = 0; i < penguinds::kScreenW * penguinds::kScreenH; i++) {
            unsigned char rgb[3] = {(unsigned char)(p[i] >> 16), (unsigned char)(p[i] >> 8), (unsigned char)p[i]};
            std::fwrite(rgb, 1, 3, f);
        }
    }
    std::fclose(f);
}

struct FrameInput {
    uint32_t buttons;
    int touchX;
    int touchY;
    bool touching;
};

static std::string_view Trim(std::string_view value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) {
        value.remove_prefix(1);
    }
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) {
        value.remove_suffix(1);
    }
    return value;
}

template <typename T>
static bool ParseDecimal(std::string_view text, T& result) {
    text = Trim(text);
    if (text.empty()) return false;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}

static bool LoadReplay(const std::string& path, std::vector<FrameInput>& inputs,
                       std::string& error) {
    std::ifstream file(path);
    if (!file) {
        error = "No puedo abrir el replay " + path;
        return false;
    }

    std::string line;
    size_t lineNumber = 0;
    while (std::getline(file, line)) {
        ++lineNumber;
        std::string_view row = Trim(line);
        if (row.empty() || row.front() == '#') continue;
        if (row == "frame,buttons,touch_x,touch_y,touch_down") continue;

        std::array<std::string_view, 5> fields;
        size_t start = 0;
        bool validColumns = true;
        for (size_t i = 0; i < fields.size(); ++i) {
            const size_t comma = row.find(',', start);
            if ((i + 1 < fields.size() && comma == std::string_view::npos) ||
                (i + 1 == fields.size() && comma != std::string_view::npos)) {
                validColumns = false;
                break;
            }
            fields[i] = Trim(row.substr(
                start,
                comma == std::string_view::npos ? row.size() - start : comma - start));
            start = comma == std::string_view::npos ? row.size() : comma + 1;
        }
        if (!validColumns) {
            error = "Columnas invalidas en replay, linea " + std::to_string(lineNumber);
            return false;
        }

        uint64_t frame = 0;
        uint32_t buttons = 0;
        int touchX = 0;
        int touchY = 0;
        int touching = 0;
        if (!ParseDecimal(fields[0], frame) ||
            !ParseDecimal(fields[1], buttons) ||
            !ParseDecimal(fields[2], touchX) ||
            !ParseDecimal(fields[3], touchY) ||
            !ParseDecimal(fields[4], touching)) {
            error = "Valor no numerico en replay, linea " + std::to_string(lineNumber);
            return false;
        }
        if (frame != inputs.size() || (buttons & ~0xFFFu) != 0 ||
            touchX < 0 || touchX >= penguinds::kScreenW ||
            touchY < 0 || touchY >= penguinds::kScreenH ||
            (touching != 0 && touching != 1)) {
            error = "Valor fuera de rango o frame no consecutivo en replay, linea " +
                    std::to_string(lineNumber);
            return false;
        }
        inputs.push_back({buttons, touchX, touchY, touching != 0});
    }
    if (file.bad()) {
        error = "Error al leer el replay " + path;
        return false;
    }
    if (inputs.empty()) {
        error = "El replay no contiene frames";
        return false;
    }
    return true;
}

static void PrintUsage(const char* executable) {
    std::printf(
        "Uso: %s [ROM.nds] [frames] [--state ARCHIVO] [--replay CSV] "
        "[--jit 0|1] [--threaded-render 0|1] [--edge-marking 0|1]\n"
        "El runner no lee ni modifica archivos .sav.\n"
        "Replay CSV: frame,buttons,touch_x,touch_y,touch_down; "
        "frames consecutivos desde 0 y valores decimales.\n",
        executable);
}

int main(int argc, char** argv) {
    std::string romPath;
    std::string statePath;
    std::string replayPath;
    int frames = 120;
    bool framesSpecified = false;

    penguinds::Config cfg;
    cfg.dataDir = ".";
    cfg.syncRtc = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        auto optionValue = [&](const char* option, std::string& value) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Falta valor para %s\n", option);
                return false;
            }
            value = argv[++i];
            return true;
        };
        if (argument == "--help" || argument == "-h") {
            PrintUsage(argv[0]);
            return 0;
        } else if (argument == "--state") {
            if (!optionValue("--state", statePath)) return 1;
        } else if (argument == "--replay") {
            if (!optionValue("--replay", replayPath)) return 1;
        } else if (argument == "--jit" || argument == "--threaded-render" ||
                   argument == "--edge-marking") {
            std::string value;
            if (!optionValue(argument.c_str(), value)) return 1;
            int enabled = -1;
            if (!ParseDecimal(value, enabled) || (enabled != 0 && enabled != 1)) {
                std::fprintf(stderr, "%s acepta solo 0 o 1\n", argument.c_str());
                return 1;
            }
            if (argument == "--jit") cfg.useJit = enabled != 0;
            else if (argument == "--threaded-render") cfg.threadedRender = enabled != 0;
            else cfg.disableEdgeMarking = enabled == 0;
        } else if (argument == "--frames") {
            std::string value;
            if (!optionValue("--frames", value) ||
                !ParseDecimal(value, frames) || frames <= 0) {
                std::fprintf(stderr, "--frames requiere un entero positivo\n");
                return 1;
            }
            framesSpecified = true;
        } else if (argument.rfind("--", 0) == 0) {
            std::fprintf(stderr, "Opcion desconocida: %s\n", argument.c_str());
            PrintUsage(argv[0]);
            return 1;
        } else if (romPath.empty()) {
            romPath = argument;
        } else if (!framesSpecified && ParseDecimal(argument, frames) && frames > 0) {
            framesSpecified = true;
        } else {
            std::fprintf(stderr, "Argumento inesperado: %s\n", argument.c_str());
            PrintUsage(argv[0]);
            return 1;
        }
    }

    if ((!statePath.empty() || !replayPath.empty()) && romPath.empty()) {
        std::fprintf(stderr, "--state y --replay requieren una ROM.\n");
        return 1;
    }
    std::vector<FrameInput> inputs;
    if (!replayPath.empty()) {
        std::string error;
        if (!LoadReplay(replayPath, inputs, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        if (inputs.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
            std::fprintf(stderr, "El replay supera el maximo de frames admitido.\n");
            return 1;
        }
        if (!framesSpecified) frames = static_cast<int>(inputs.size());
        if (inputs.size() != static_cast<size_t>(frames)) {
            std::fprintf(stderr, "El replay tiene %zu frames; se solicitaron %d.\n",
                         inputs.size(), frames);
            return 1;
        }
    }

    penguinds::Emulator emu(cfg);
    std::string err;

    if (!romPath.empty()) {
        FILE* f = std::fopen(romPath.c_str(), "rb");
        if (!f) { std::fprintf(stderr, "No puedo abrir %s\n", romPath.c_str()); return 1; }
        std::fseek(f, 0, SEEK_END); long len = std::ftell(f); std::fseek(f, 0, SEEK_SET);
        if (len <= 0) { std::fclose(f); std::fprintf(stderr, "ROM vacia o invalida\n"); return 1; }
        auto data = std::make_unique<uint8_t[]>(len);
        if (std::fread(data.get(), 1, len, f) != (size_t)len) { std::fclose(f); return 1; }
        std::fclose(f);
        if (!emu.LoadRom(std::move(data), (uint32_t)len, romPath, "", err)) {
            std::fprintf(stderr, "Error: %s\n", err.c_str());
            return 1;
        }
        if (!statePath.empty() && !emu.LoadStateFromFile(statePath)) {
            std::fprintf(stderr, "No se pudo cargar el savestate %s\n", statePath.c_str());
            return 1;
        }
    } else {
        if (!emu.InitConsole(err)) { std::fprintf(stderr, "Error: %s\n", err.c_str()); return 1; }
        emu.Reset();
    }
    if (!emu.Begin()) { std::fprintf(stderr, "No se pudo iniciar la consola\n"); return 1; }

    std::printf(
        "Config: jit=%d threadedRender=%d edgeMarking=%d syncRtc=0 replayFrames=%zu\n",
        cfg.useJit ? 1 : 0,
        cfg.threadedRender ? 1 : 0,
        cfg.disableEdgeMarking ? 0 : 1,
        inputs.size());

    int count = 0;
    bool dumped = false;
    std::vector<double> frameMs;
    frameMs.reserve(frames);
    uint64_t topHash = 0;
    uint64_t bottomHash = 0;
    FILE* csv = std::fopen("benchmark_frames.csv", "w");
    if (csv) std::fprintf(csv, "frame_index,frame_ms,top_hash,bottom_hash\n");

    auto frameStart = std::chrono::steady_clock::now();
    emu.SetFrameCallback([&](const uint32_t* top, const uint32_t* bottom) {
        const auto frameEnd = std::chrono::steady_clock::now();
        const double elapsedMs = std::chrono::duration<double, std::milli>(frameEnd - frameStart).count();
        frameMs.push_back(elapsedMs);
        frameStart = frameEnd;
        topHash = HashPixels(top);
        bottomHash = HashPixels(bottom);
        if (csv) {
            std::fprintf(csv, "%d,%.6f,%llu,%llu\n",
                         count + 1, elapsedMs,
                         static_cast<unsigned long long>(topHash),
                         static_cast<unsigned long long>(bottomHash));
        }
        count++;
        if (!dumped && count == frames) { DumpPPM("frame_last.ppm", top, bottom); dumped = true; }
    });

    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; i++) {
        if (!inputs.empty()) {
            const FrameInput& input = inputs[static_cast<size_t>(i)];
            emu.SetButtons(input.buttons);
            if (input.touching) emu.TouchDown(input.touchX, input.touchY);
            else emu.TouchUp();
        }
        frameStart = std::chrono::steady_clock::now();
        emu.RunOneFrame();
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    std::sort(frameMs.begin(), frameMs.end());
    const double p95 = Percentile(frameMs, 0.95);
    const double p99 = Percentile(frameMs, 0.99);
    double avgMs = frameMs.empty() ? 0.0
        : std::accumulate(frameMs.begin(), frameMs.end(), 0.0) / frameMs.size();
    int over167 = 0;
    for (double ms : frameMs) if (ms > 16.715) ++over167;
    const double over167Percent = frameMs.empty() ? 0.0 : 100.0 * over167 / frameMs.size();
    if (csv) {
        std::fprintf(csv, "SUMMARY,avg_ms=%.6f,p95_ms=%.6f,p99_ms=%.6f,over167_percent=%.6f\n",
                     avgMs, p95, p99, over167Percent);
        std::fclose(csv);
    }

    std::printf("OK: %d frames de video en %.2fs (%.1f fps, objetivo DS 59.8)\n",
                count, secs, count / secs);
    std::printf("Frame ms: avg=%.3f p95=%.3f p99=%.3f; >16.715ms=%.2f%%\n",
                avgMs, p95, p99, over167Percent);
    std::printf("Framebuffer hash: top=%016llx bottom=%016llx\n",
                static_cast<unsigned long long>(topHash),
                static_cast<unsigned long long>(bottomHash));
    // Prueba del camino de audio (lo mismo que hara el callback de Oboe)
    int16_t pcm[512 * 2];
    emu.ReadAudio(pcm, 512);

    std::printf("CSV: benchmark_frames.csv\n");
    return count > 0 ? 0 : 2;
}
