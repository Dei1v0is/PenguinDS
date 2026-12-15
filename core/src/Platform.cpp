// Implementacion de melonDS::Platform para Android/Linux.
// melonDS declara estas funciones en src/Platform.h y cada "frontend" debe implementarlas.
// Modificado por PenguinDS (2026-12-12): prioridad y nombre de hilo en Android.
// Aqui usamos solo C++ estandar + POSIX, asi el mismo archivo compila en PC y en Android.

#include "Platform.h"
#include "penguinds/Emulator.h"

#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#ifdef __ANDROID__
#include <android/log.h>
#include <cerrno>
#include <pthread.h>
#include <sys/resource.h>
#endif

namespace penguinds {
static std::string g_dataDir = ".";
void SetLocalDataDir(const std::string& dir) { g_dataDir = dir.empty() ? "." : dir; }
}

namespace melonDS::Platform {

using namespace std::chrono;

// ---------------------------------------------------------------- Parada ---
void SignalStop(StopReason reason, void* /*userdata*/) {
    Log(LogLevel::Info, "SignalStop: %d\n", (int)reason);
}

// -------------------------------------------------------------- Archivos ---
std::string GetLocalFilePath(const std::string& filename) {
    if (!filename.empty() && filename[0] == '/') return filename;
    return penguinds::g_dataDir + "/" + filename;
}

static std::string ModeString(FileMode mode, bool exists) {
    char access;
    if (mode & FileMode::Append)                            access = 'a';
    else if (!(mode & FileMode::Write))                     access = 'r';
    else if (mode & FileMode::NoCreate)                     access = 'r';
    else if ((mode & FileMode::Preserve) && exists)         access = 'r';
    else                                                    access = 'w';

    std::string s(1, access);
    if ((mode & FileMode::ReadWrite) == FileMode::ReadWrite) s += '+';
    if (!(mode & FileMode::Text)) s += 'b';
    return s;
}

bool FileExists(const std::string& name) {
    struct stat st;
    return ::stat(name.c_str(), &st) == 0;
}

bool LocalFileExists(const std::string& name) { return FileExists(GetLocalFilePath(name)); }

FileHandle* OpenFile(const std::string& path, FileMode mode) {
    if ((mode & (FileMode::ReadWrite | FileMode::Append)) == FileMode::None) return nullptr;
    std::string m = ModeString(mode, FileExists(path));
    FILE* f = std::fopen(path.c_str(), m.c_str());
    return reinterpret_cast<FileHandle*>(f);
}

FileHandle* OpenLocalFile(const std::string& path, FileMode mode) {
    return OpenFile(GetLocalFilePath(path), mode);
}

bool CheckFileWritable(const std::string& filepath) {
    if (FileExists(filepath)) return ::access(filepath.c_str(), W_OK) == 0;
    // No existe: probamos a crearlo y lo borramos para no dejar archivos vacios
    FILE* f = std::fopen(filepath.c_str(), "wb");
    if (!f) return false;
    std::fclose(f);
    std::remove(filepath.c_str());
    return true;
}

bool CheckLocalFileWritable(const std::string& filepath) {
    return CheckFileWritable(GetLocalFilePath(filepath));
}

bool CloseFile(FileHandle* file) { return std::fclose(reinterpret_cast<FILE*>(file)) == 0; }
bool IsEndOfFile(FileHandle* file) { return std::feof(reinterpret_cast<FILE*>(file)) != 0; }
bool FileReadLine(char* str, int count, FileHandle* file) {
    return std::fgets(str, count, reinterpret_cast<FILE*>(file)) != nullptr;
}
u64 FilePosition(FileHandle* file) { return (u64)std::ftell(reinterpret_cast<FILE*>(file)); }

bool FileSeek(FileHandle* file, s64 offset, FileSeekOrigin origin) {
    int w = SEEK_SET;
    switch (origin) {
        case FileSeekOrigin::Start:   w = SEEK_SET; break;
        case FileSeekOrigin::Current: w = SEEK_CUR; break;
        case FileSeekOrigin::End:     w = SEEK_END; break;
    }
    return std::fseek(reinterpret_cast<FILE*>(file), (long)offset, w) == 0;
}

void FileRewind(FileHandle* file) { std::rewind(reinterpret_cast<FILE*>(file)); }
u64 FileRead(void* data, u64 size, u64 count, FileHandle* file) {
    return std::fread(data, (size_t)size, (size_t)count, reinterpret_cast<FILE*>(file));
}
bool FileFlush(FileHandle* file) { return std::fflush(reinterpret_cast<FILE*>(file)) == 0; }
u64 FileWrite(const void* data, u64 size, u64 count, FileHandle* file) {
    return std::fwrite(data, (size_t)size, (size_t)count, reinterpret_cast<FILE*>(file));
}
u64 FileWriteFormatted(FileHandle* file, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int r = std::vfprintf(reinterpret_cast<FILE*>(file), fmt, args);
    va_end(args);
    return r < 0 ? 0 : (u64)r;
}
u64 FileLength(FileHandle* file) {
    FILE* f = reinterpret_cast<FILE*>(file);
    long pos = std::ftell(f);
    if (pos < 0) return 0;
    if (std::fseek(f, 0, SEEK_END) != 0) return 0;
    long len = std::ftell(f);
    std::fseek(f, pos, SEEK_SET);
    return len < 0 ? 0 : (u64)len;
}

// ------------------------------------------------------------------- Log ---
void Log(LogLevel level, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
#ifdef __ANDROID__
    int prio = ANDROID_LOG_INFO;
    switch (level) {
        case LogLevel::Debug: prio = ANDROID_LOG_DEBUG; break;
        case LogLevel::Info:  prio = ANDROID_LOG_INFO;  break;
        case LogLevel::Warn:  prio = ANDROID_LOG_WARN;  break;
        case LogLevel::Error: prio = ANDROID_LOG_ERROR; break;
    }
    __android_log_vprint(prio, "PenguinDS", fmt, args);
#else
    if (level != LogLevel::Debug) std::vfprintf(stderr, fmt, args);
#endif
    va_end(args);
}

// ----------------------------------------------------------------- Hilos ---
struct Thread { std::thread t; };

Thread* Thread_Create(std::function<void()> func) {
    auto* th = new Thread();
    th->t = std::thread([fn = std::move(func)]() mutable {
#ifdef __ANDROID__
        ::pthread_setname_np(::pthread_self(), "penguinds-3d");
        if (::setpriority(PRIO_PROCESS, 0, -8) != 0) {
            __android_log_print(ANDROID_LOG_WARN, "PenguinDS",
                "3D render thread priority request (-8) failed: errno=%d", errno);
        }
#endif
        fn();
    });
    return th;
}
void Thread_Free(Thread* thread) {
    if (thread->t.joinable()) thread->t.join();
    delete thread;
}
void Thread_Wait(Thread* thread) {
    if (thread->t.joinable()) thread->t.join();
}

struct Semaphore {
    std::mutex m;
    std::condition_variable cv;
    int count = 0;
};

Semaphore* Semaphore_Create() { return new Semaphore(); }
void Semaphore_Free(Semaphore* s) { delete s; }
void Semaphore_Reset(Semaphore* s) {
    std::lock_guard<std::mutex> lk(s->m);
    s->count = 0;
}
void Semaphore_Wait(Semaphore* s) {
    std::unique_lock<std::mutex> lk(s->m);
    s->cv.wait(lk, [s] { return s->count > 0; });
    s->count--;
}
bool Semaphore_TryWait(Semaphore* s, int timeout_ms) {
    std::unique_lock<std::mutex> lk(s->m);
    if (timeout_ms <= 0) {
        if (s->count > 0) { s->count--; return true; }
        return false;
    }
    if (!s->cv.wait_for(lk, milliseconds(timeout_ms), [s] { return s->count > 0; })) return false;
    s->count--;
    return true;
}
void Semaphore_Post(Semaphore* s, int count) {
    {
        std::lock_guard<std::mutex> lk(s->m);
        s->count += count;
    }
    if (count > 1) s->cv.notify_all(); else s->cv.notify_one();
}

struct Mutex { std::mutex m; };
Mutex* Mutex_Create() { return new Mutex(); }
void Mutex_Free(Mutex* m) { delete m; }
void Mutex_Lock(Mutex* m) { m->m.lock(); }
void Mutex_Unlock(Mutex* m) { m->m.unlock(); }
bool Mutex_TryLock(Mutex* m) { return m->m.try_lock(); }

// ---------------------------------------------------------------- Tiempo ---
void Sleep(u64 usecs) { std::this_thread::sleep_for(microseconds(usecs)); }

static const steady_clock::time_point g_start = steady_clock::now();
u64 GetMSCount() { return (u64)duration_cast<milliseconds>(steady_clock::now() - g_start).count(); }
u64 GetUSCount() { return (u64)duration_cast<microseconds>(steady_clock::now() - g_start).count(); }

// --------------------------------------------------------------- Guardado ---
void WriteNDSSave(const u8* savedata, u32 savelen, u32 writeoffset, u32 writelen, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata))
        emu->OnNdsSaveWrite(savedata, savelen, writeoffset, writelen);
}
void WriteGBASave(const u8*, u32, u32, u32, void*) {}                    // TODO: slot GBA
void WriteFirmware(const Firmware&, u32, u32, void*) {}                  // firmware generado: no se persiste
void WriteDateTime(int, int, int, int, int, int, void*) {}

// ---------------------------------------------------- Multijugador local ---
// FASE 2 (Wi-Fi local / online): aqui se conectara con la red. Por ahora "no hay nadie".
void MP_Begin(void*) {}
void MP_End(void*) {}
int MP_SendPacket(u8*, int, u64, void*) { return 0; }
int MP_RecvPacket(u8*, u64*, void*) { return 0; }
int MP_SendCmd(u8*, int, u64, void*) { return 0; }
int MP_SendReply(u8*, int, u64, u16, void*) { return 0; }
int MP_SendAck(u8*, int, u64, void*) { return 0; }
int MP_RecvHostPacket(u8*, u64*, void*) { return 0; }
u16 MP_RecvReplies(u8*, u64, u16, void*) { return 0; }

// -------------------------------------------------------- Red (Wi-Fi DS) ---
int Net_SendPacket(u8*, int, void*) { return 0; }
int Net_RecvPacket(u8*, void*) { return 0; }

// ------------------------------------------------------ Camara / Microfono ---
void Camera_Start(int, void*) {}
void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32*, int, int, bool, void*) {}

void Mic_Start(void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        emu->OnMicStart();
    }
}
void Mic_Stop(void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        emu->OnMicStop();
    }
}
int Mic_ReadInput(s16* data, int maxlength, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        return emu->ReadMicInput(data, maxlength);
    }
    return 0;
}

// ------------------------------------------------------------- AAC (DSi) ---
AACDecoder* AAC_Init() { return nullptr; }
void AAC_DeInit(AACDecoder*) {}
bool AAC_Configure(AACDecoder*, int, int) { return false; }
bool AAC_DecodeFrame(AACDecoder*, const void*, int, void*, int) { return false; }

// ---------------------------------------------------------------- Addons ---
bool Addon_KeyDown(KeyType, void*) { return false; }
void Addon_RumbleStart(u32, void*) {}
void Addon_RumbleStop(void*) {}
float Addon_MotionQuery(MotionQueryType, void*) { return 0.0f; }

// -------------------------------------------------- Librerias dinamicas ---
// El JIT en Android usa libandroid.so (ASharedMemory_create) via estas funciones.
struct DynamicLibrary { void* handle; };

DynamicLibrary* DynamicLibrary_Load(const char* lib) {
    void* h = ::dlopen(lib, RTLD_NOW);
    if (!h) return nullptr;
    return new DynamicLibrary{h};
}
void DynamicLibrary_Unload(DynamicLibrary* lib) {
    if (!lib) return;
    ::dlclose(lib->handle);
    delete lib;
}
void* DynamicLibrary_LoadFunction(DynamicLibrary* lib, const char* name) {
    return lib ? ::dlsym(lib->handle, name) : nullptr;
}

} // namespace melonDS::Platform
