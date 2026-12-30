// Diagnostico (solo registro) del TLS que el juego hace con el servidor NAS (puerto 443).
// No modifica ni retiene el trafico: analiza una copia de los primeros bytes de cada sentido.
#ifndef SEEDLESS_TLS_PROBE_H
#define SEEDLESS_TLS_PROBE_H
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

namespace tlsprobe {

inline bool DerNext(const uint8_t*& p, const uint8_t* end, uint8_t& tag, const uint8_t*& body, size_t& len)
{
    if (end - p < 2) return false;
    tag = p[0];
    size_t l = p[1], h = 2;
    if (l & 0x80)
    {
        const size_t n = l & 0x7F;
        if (n == 0 || n > 3 || size_t(end - p) < 2 + n) return false;
        l = 0;
        for (size_t i = 0; i < n; i++) l = (l << 8) | p[2 + i];
        h = 2 + n;
    }
    if (size_t(end - p) < h + l) return false;
    body = p + h; len = l; p = body + l;
    return true;
}

inline std::string TimeText(uint8_t tag, const uint8_t* b, size_t l)
{
    std::string s(reinterpret_cast<const char*>(b), l);
    if (tag == 0x17 && s.size() >= 12) return (s[0] < '5' ? "20" : "19") + s.substr(0, 2) + "-" + s.substr(2, 2) + "-" + s.substr(4, 2) + " " + s.substr(6, 2) + ":" + s.substr(8, 2) + ":" + s.substr(10, 2) + "Z";
    if (tag == 0x18 && s.size() >= 14) return s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " + s.substr(8, 2) + ":" + s.substr(10, 2) + ":" + s.substr(12, 2) + "Z";
    return "?";
}

// Devuelve "notBefore=... notAfter=..." de un certificado X.509 en DER.
inline std::string CertValidity(const uint8_t* der, size_t n)
{
    const uint8_t* p = der; uint8_t tag; const uint8_t* b; size_t l;
    if (!DerNext(p, der + n, tag, b, l) || tag != 0x30) return "ilegible";
    const uint8_t* q = b; const uint8_t* qe = b + l;
    if (!DerNext(q, qe, tag, b, l) || tag != 0x30) return "ilegible";
    const uint8_t* t = b; const uint8_t* te = b + l;
    if (!DerNext(t, te, tag, b, l)) return "ilegible";
    if (tag == 0xA0 && !DerNext(t, te, tag, b, l)) return "ilegible";   // version -> serie
    for (int i = 0; i < 2; i++) if (!DerNext(t, te, tag, b, l)) return "ilegible";  // algoritmo, emisor
    if (!DerNext(t, te, tag, b, l) || tag != 0x30) return "ilegible";   // validez
    const uint8_t* v = b; const uint8_t* ve = b + l;
    uint8_t t1, t2; const uint8_t *b1, *b2; size_t l1, l2;
    if (!DerNext(v, ve, t1, b1, l1) || !DerNext(v, ve, t2, b2, l2)) return "ilegible";
    return "notBefore=" + TimeText(t1, b1, l1) + " notAfter=" + TimeText(t2, b2, l2);
}

inline uint32_t Fnv(const uint8_t* d, size_t n) { uint32_t h = 2166136261u; while (n--) h = (h ^ *d++) * 16777619u; return h; }

template <class Log>
void Handshake(Log&& log, const char* dir, uint8_t type, const uint8_t* b, size_t n)
{
    char hex[200]; hex[0] = 0;
    switch (type)
    {
    case 1: case 2:
    {
        if (n < 35) { log("%s handshake %u incompleto (%zu bytes)", dir, type, n); return; }
        const size_t sid = b[34];
        size_t o = 35 + sid;
        const uint32_t gmt = (uint32_t(b[2]) << 24) | (uint32_t(b[3]) << 16) | (uint32_t(b[4]) << 8) | b[5];
        if (type == 2 && n >= o + 3)
            log("%s ServerHello ver=%02X%02X sid=%zu suite=%02X%02X comp=%u gmt=%u", dir, b[0], b[1], sid, b[o], b[o + 1], b[o + 2], gmt);
        else if (type == 1 && n >= o + 2)
        {
            const size_t cs = (size_t(b[o]) << 8) | b[o + 1];
            size_t k = 0;
            for (size_t i = 0; i + 1 < cs && i < 24 && o + 3 + i < n; i += 2) k += std::snprintf(hex + k, sizeof(hex) - k, "%02X%02X ", b[o + 2 + i], b[o + 3 + i]);
            log("%s ClientHello ver=%02X%02X sid=%zu suites=%zu [%s] gmt=%u", dir, b[0], b[1], sid, cs / 2, hex, gmt);
        }
        return;
    }
    case 11:
    {
        if (n < 3) return;
        size_t total = (size_t(b[0]) << 16) | (size_t(b[1]) << 8) | b[2];
        size_t o = 3; int idx = 0;
        log("%s Certificate cadena=%zu bytes", dir, total);
        while (o + 3 <= n && idx < 6)
        {
            const size_t cl = (size_t(b[o]) << 16) | (size_t(b[o + 1]) << 8) | b[o + 2];
            o += 3;
            if (o + cl > n) { log("  cert %d truncado (%zu de %zu)", idx, n - o, cl); break; }
            log("  cert %d: %zu bytes hash=%08X %s", idx, cl, Fnv(b + o, cl), CertValidity(b + o, cl).c_str());
            o += cl; idx++;
        }
        const time_t now = std::time(nullptr);
        tm g{};
#if defined(_WIN32)
        gmtime_s(&g, &now);
#else
        gmtime_r(&now, &g);
#endif
        log("  hora UTC del telefono: %04d-%02d-%02d %02d:%02d:%02d", g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
        return;
    }
    case 12: log("%s ServerKeyExchange %zu bytes", dir, n); return;
    case 14: log("%s ServerHelloDone", dir); return;
    case 16: log("%s ClientKeyExchange %zu bytes", dir, n); return;
    case 20: log("%s Finished %zu bytes", dir, n); return;
    default: log("%s handshake tipo=%u %zu bytes", dir, type, n); return;
    }
}

// Analiza los registros TLS completos de buf a partir de parsed. Devuelve false si no parece TLS.
template <class Log>
bool Parse(Log&& log, const char* dir, const std::vector<uint8_t>& buf, size_t& parsed, unsigned& appRecords)
{
    while (buf.size() - parsed >= 5)
    {
        const uint8_t* r = buf.data() + parsed;
        if (r[0] < 20 || r[0] > 23 || r[1] != 3) { log("%s no parece TLS (byte0=%02X)", dir, r[0]); parsed = buf.size(); return false; }
        const size_t len = (size_t(r[3]) << 8) | r[4];
        if (buf.size() - parsed < 5 + len) break;
        const uint8_t* body = r + 5;
        if (r[0] == 22)
        {
            size_t o = 0;
            while (o + 4 <= len)
            {
                const size_t ml = (size_t(body[o + 1]) << 16) | (size_t(body[o + 2]) << 8) | body[o + 3];
                const size_t have = std::min(ml, len - o - 4);
                Handshake(log, dir, body[o], body + o + 4, have);
                o += 4 + ml;
            }
            if (o < len) log("%s registro handshake cifrado/parcial (%zu bytes)", dir, len);
        }
        else if (r[0] == 21 && len >= 2) log("%s ALERTA nivel=%u descripcion=%u", dir, body[0], body[1]);
        else if (r[0] == 20) log("%s ChangeCipherSpec", dir);
        else if (++appRecords <= 3) log("%s datos de aplicacion %zu bytes", dir, len);
        parsed += 5 + len;
    }
    return true;
}

} // namespace tlsprobe
#endif
