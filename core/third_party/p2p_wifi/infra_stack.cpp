#include "infra_stack.h"
#include "tls_probe.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <algorithm>
#include <unistd.h>

#ifdef SEEDLESS_INFRA_USE_PLATFORM_LOG
#include "Platform.h"
#define INFRA_LOG(...) melonDS::Platform::Log(melonDS::Platform::LogLevel::Info, __VA_ARGS__)
#else
#define INFRA_LOG(...) std::fprintf(stderr, __VA_ARGS__)
#endif
#include <string>

/* 1 desde que el juego consulta un dominio de Nintendo WFC (Wiimmfi, AltWFC, Kaeru...) hasta cerrar el juego.
   Mientras vale 1 se bloquean los trucos y el avance rapido para evitar trampas online. */
extern "C" {
int seedless_wfc_online = 0;
int seedless_cheats_running = 0; /* lo mantiene el motor de trucos: 1 si hay algun truco activo */
int seedless_wfc_refused = 0;    /* 1 si se nego la conexion porque habia trucos activos */
}

/* Con trucos activos el juego no puede salir a internet: hay que desactivarlos primero. */
static bool WfcRefused()
{
    if (seedless_wfc_online) return false;
    if (!seedless_cheats_running) { seedless_wfc_refused = 0; return false; }
    if (!seedless_wfc_refused)
    {
        seedless_wfc_refused = 1;
        INFRA_LOG("InfraStack WFC rechazado: hay trucos activos, desactivalos para conectarte\n");
    }
    return true;
}

/* Cualquier salida del juego a internet (DNS, TCP o UDP publico) cuenta como conexion online,
   sin depender del nombre del servidor (Wiimmfi, AltWFC, Kaeru, Nintendo...). */
static void MarkWfcOnline(const char* why)
{
    if (seedless_wfc_online) return;
    seedless_wfc_online = 1;
    seedless_wfc_refused = 0;
    INFRA_LOG("InfraStack WFC en linea (%s): trucos y avance rapido bloqueados\n", why);
}

// ---- v17: volcado de cargas utiles para diagnostico ----
namespace {
unsigned g_udpDetail = 0, g_tcpDetail = 0;
unsigned g_udpOut = 0, g_udpIn = 0;
uint64_t g_lastSummary = 0;
char g_lastRemote[40] = "-";

void HexLine(char* dst, size_t cap, const uint8_t* d, size_t n)
{
    const size_t m = std::min<size_t>(n, 48);
    size_t k = 0;
    for (size_t i = 0; i < m && k + 3 < cap; i++) k += std::snprintf(dst + k, cap - k, "%02X ", d[i]);
    if (n > m && k + 4 < cap) k += std::snprintf(dst + k, cap - k, "...");
    dst[std::min(k, cap - 1)] = 0;
}

// Texto GameSpy (\clave\valor\...) con los valores sensibles tapados.
void DumpTcpText(unsigned port, bool fromHost, const uint8_t* d, size_t n)
{
    if (g_tcpDetail >= 400) return;
    ++g_tcpDetail;
    std::string t;
    const size_t m = std::min<size_t>(n, 600);
    for (size_t i = 0; i < m; i++) t += (d[i] >= 32 && d[i] < 127) ? char(d[i]) : '.';
    static const char* keys[] = {"authtoken", "response", "proof", "passwordenc", "password", "challenge", "uniquenick"};
    for (const char* k : keys)
    {
        const std::string pat = std::string("\\") + k + "\\";
        size_t pos = 0;
        while ((pos = t.find(pat, pos)) != std::string::npos)
        {
            const size_t a = pos + pat.size();
            size_t b = t.find('\\', a);
            if (b == std::string::npos) b = t.size();
            t.replace(a, b - a, "***");
            pos = a + 3;
        }
    }
    INFRA_LOG("InfraStack TXT %u %s bytes=%zu: %s%s\n", port, fromHost ? "<-" : "->", n, t.c_str(), n > m ? " ..." : "");
}

unsigned g_dropLogged = 0;
void DropLog(const char* fmt, ...)
{
    if (g_dropLogged >= 80) return;
    ++g_dropLogged;
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    INFRA_LOG("InfraStack DESCARTADO %s\n", buf);
}

// Plaza Wi-Fi: el servidor contesta HTTP 500 a getVIP.asp y el juego da el error 10625.
// Solo en ese caso se entrega una lista VIP vacia: estado 0 (4 bytes) + firma SHA-1 de Gamestats.
bool IsVipRequest(const uint8_t* d, size_t n)
{
    static const char path[] = "GET /pokemondpds/web/enc/lobby/getVIP.asp?";
    return n >= sizeof(path) - 1 && std::memcmp(d, path, sizeof(path) - 1) == 0;
}

std::string VipFallback(const uint8_t* d, size_t n)
{
    if (n < 12 || std::memcmp(d, "HTTP/1.", 7) != 0 || std::memcmp(d + 8, " 500", 4) != 0) return {};
    std::string r = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: 44\r\nConnection: close\r\n\r\n";
    r.append(4, '\0');
    r += "178617f038d7fd0cf5fcf2fee332b53bca7c5e7b";
    return r;
}

bool IsTextPort(unsigned p) { return p == 29900 || p == 29901 || p == 28910; }


void UdpSummary(uint64_t now)
{
    if (now - g_lastSummary < 5000) return;
    g_lastSummary = now;
    INFRA_LOG("InfraStack UDP resumen: salida=%u entrada=%u (acumulado) ultimo_remoto=%s t=%llums\n", g_udpOut, g_udpIn,
              g_lastRemote, (unsigned long long)now);
}
}  // namespace

namespace melonDS {
namespace {

constexpr uint16_t EtherARP = 0x0806, EtherIPv4 = 0x0800;
constexpr uint64_t DnsTimeoutMS = 4000;

inline uint16_t R16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
inline uint32_t R32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline void W16(uint8_t* p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
inline void W32(uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

uint16_t Checksum(const uint8_t* data, size_t length)
{
    uint32_t sum = 0;
    for (size_t i = 0; i + 1 < length; i += 2) sum += R16(data + i);
    if (length & 1) sum += uint32_t(data[length - 1]) << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return uint16_t(~sum);
}

InfraStack::Frame BuildIPv4(const std::array<uint8_t, 6>& dstMac, const std::array<uint8_t, 6>& srcMac,
                            uint32_t srcIP, uint32_t dstIP, uint8_t protocol, const uint8_t* payload, size_t length)
{
    InfraStack::Frame f(14 + 20 + length);
    std::copy(dstMac.begin(), dstMac.end(), f.begin());
    std::copy(srcMac.begin(), srcMac.end(), f.begin() + 6);
    W16(&f[12], EtherIPv4);
    uint8_t* ip = &f[14];
    ip[0] = 0x45; ip[1] = 0;
    W16(ip + 2, uint16_t(20 + length));
    W16(ip + 4, 0); W16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = protocol;
    W32(ip + 12, srcIP); W32(ip + 16, dstIP);
    W16(ip + 10, Checksum(ip, 20));
    if (length) std::memcpy(ip + 20, payload, length);
    return f;
}

bool EndsWith(const std::string& s, const char* suffix)
{
    const size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

std::string ParseName(const uint8_t* dns, size_t len)
{
    std::string name;
    size_t i = 12;
    while (i < len && dns[i])
    {
        const size_t label = dns[i++];
        if (label > 63 || i + label > len) return {};
        if (!name.empty()) name += '.';
        for (size_t k = 0; k < label; k++) name += char(std::tolower(dns[i + k]));
        i += label;
    }
    return name;
}

// Resumen de una respuesta DNS para el registro: codigo de error y direcciones A / CNAME.
std::string DescribeDnsAnswer(const uint8_t* d, size_t n)
{
    if (n < 12) return "corta";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "rcode=%u respuestas=%u", d[3] & 15, (d[6] << 8) | d[7]);
    std::string s = buf;
    size_t o = 12;
    for (unsigned q = (d[4] << 8) | d[5]; q && o < n; q--)
    {
        while (o < n && d[o] && !(d[o] & 0xC0)) o += d[o] + 1u;
        o += (o < n && (d[o] & 0xC0)) ? 2 : 1;
        o += 4;
    }
    for (unsigned a = (d[6] << 8) | d[7]; a && o + 12 <= n; a--)
    {
        while (o < n && d[o] && !(d[o] & 0xC0)) o += d[o] + 1u;
        o += (o < n && (d[o] & 0xC0)) ? 2 : 1;
        if (o + 10 > n) break;
        const unsigned type = (d[o] << 8) | d[o + 1], rl = (d[o + 8] << 8) | d[o + 9];
        o += 10;
        if (type == 1 && rl == 4 && o + 4 <= n) { std::snprintf(buf, sizeof(buf), " A=%u.%u.%u.%u", d[o], d[o + 1], d[o + 2], d[o + 3]); s += buf; }
        else { std::snprintf(buf, sizeof(buf), " tipo%u", type); s += buf; }
        o += rl;
    }
    return s;
}

uint32_t ParseIPv4(const std::string& text)
{
    unsigned a, b, c, d;
    if (std::sscanf(text.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return 0;
    return (a << 24) | (b << 16) | (c << 8) | d;
}

} // namespace

InfraStack::InfraStack() = default;

InfraStack::~InfraStack() { Reset(); seedless_wfc_online = 0; }

void InfraStack::Reset()
{
    for (auto& q : Pending) if (q.fd >= 0) ::close(q.fd);
    for (auto& c : Tcp) if (c.fd >= 0) ::close(c.fd);
    for (auto& u : Udp) if (u.fd >= 0) ::close(u.fd);
    Udp.clear();
    Pending.clear();
    Tcp.clear();
}

uint64_t InfraStack::NowMS()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void InfraStack::LoadConfig(const char* path)
{
    FILE* file = std::fopen(path, "r");
    if (!file) return;
    char line[160];
    while (std::fgets(line, sizeof(line), file))
    {
        std::string text(line);
        const auto eq = text.find('=');
        if (eq == std::string::npos || text[0] == '#') continue;
        std::string key = text.substr(0, eq), value = text.substr(eq + 1);
        while (!value.empty() && (value.back() == '\n' || value.back() == '\r' || value.back() == ' ')) value.pop_back();
        const uint32_t ip = ParseIPv4(value);
        if (!ip) continue;
        if (key == "wfc_dns") WfcDNS = ip;
        else if (key == "fallback_dns") FallbackDNS = ip;
    }
    std::fclose(file);
    INFRA_LOG("InfraStack config wfc_dns=%08X fallback_dns=%08X\n", WfcDNS, FallbackDNS);
}

InfraStack::Frame InfraStack::BuildUDP(const std::array<uint8_t, 6>& dstMac, const std::array<uint8_t, 6>& srcMac,
                                       uint32_t srcIP, uint32_t dstIP, uint16_t srcPort, uint16_t dstPort,
                                       const uint8_t* payload, size_t length)
{
    std::vector<uint8_t> udp(8 + length);
    W16(&udp[0], srcPort); W16(&udp[2], dstPort); W16(&udp[4], uint16_t(8 + length)); W16(&udp[6], 0);
    if (length) std::memcpy(&udp[8], payload, length);
    // Suma UDP con pseudocabecera (0 significa "sin suma", por eso se envia FFFF en su lugar).
    uint32_t sum = (srcIP >> 16) + (srcIP & 0xFFFF) + (dstIP >> 16) + (dstIP & 0xFFFF) + 17 + uint32_t(udp.size());
    for (size_t i = 0; i < udp.size(); i += 2)
        sum += (uint32_t(udp[i]) << 8) | (i + 1 < udp.size() ? udp[i + 1] : 0);
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    const uint16_t check = uint16_t(~sum);
    W16(&udp[6], check ? check : 0xFFFF);
    return BuildIPv4(dstMac, srcMac, srcIP, dstIP, 17, udp.data(), udp.size());
}

void InfraStack::HandleFrame(const uint8_t* frame, size_t length, std::vector<Frame>& out)
{
    if (length < 14) return;
    std::copy(frame + 6, frame + 12, GuestMac.begin());
    const uint16_t type = R16(frame + 12);
    if (type == EtherARP) HandleARP(frame + 14, length - 14, out);
    else if (type == EtherIPv4) HandleIPv4(frame, length, out);
    else { Counters.other++; DropLog("trama ethertype=%04X len=%zu", unsigned(type), length); }
}

void InfraStack::HandleARP(const uint8_t* p, size_t n, std::vector<Frame>& out)
{
    if (n < 28 || R16(p) != 1 || R16(p + 2) != EtherIPv4 || p[4] != 6 || p[5] != 4) return;
    if (R16(p + 6) != 1 || R32(p + 24) != GatewayIP) return;
    Counters.arp++;
    Frame f(14 + 28);
    std::copy(p + 8, p + 14, f.begin());
    std::copy(GwMac.begin(), GwMac.end(), f.begin() + 6);
    W16(&f[12], EtherARP);
    uint8_t* a = &f[14];
    W16(a, 1); W16(a + 2, EtherIPv4); a[4] = 6; a[5] = 4; W16(a + 6, 2);
    std::copy(GwMac.begin(), GwMac.end(), a + 8);
    W32(a + 14, GatewayIP);
    std::copy(p + 8, p + 14, a + 18);
    std::memcpy(a + 24, p + 14, 4);
    out.push_back(std::move(f));
}

void InfraStack::HandleIPv4(const uint8_t* eth, size_t length, std::vector<Frame>& out)
{
    const uint8_t* ip = eth + 14;
    const size_t n = length - 14;
    if (n < 20 || (ip[0] >> 4) != 4) return;
    const size_t ihl = (ip[0] & 15) * 4;
    const size_t total = std::min<size_t>(R16(ip + 2), n);
    if (ihl < 20 || total < ihl) return;
    if (R16(ip + 6) & 0x3FFF) { DropLog("IP fragmentado proto=%u len=%zu flags/offset=%04X", unsigned(ip[9]), total, unsigned(R16(ip + 6))); return; } // fragmentos: no soportados
    const uint8_t protocol = ip[9];
    if (protocol == 17 && total >= ihl + 8)
    {
        const uint8_t* udp = ip + ihl;
        const size_t udpLen = std::min<size_t>(R16(udp + 4), total - ihl);
        const uint16_t dport = R16(udp + 2);
        if (udpLen < 8) return;
        if (dport == 67) HandleDHCP(ip, udp, udpLen, out);
        else if (dport == 53) HandleDNS(ip, udp, udpLen, out);
        else HandleUDP(ip, udp, udpLen, out);
    }
    else if (protocol == 6 && total >= ihl + 20) HandleTCP(ip, ip + ihl, total - ihl, out);
    else if (protocol == 1) HandleICMP(ip, total, eth, out);
    else { Counters.other++; DropLog("IP protocolo=%u len=%zu", unsigned(protocol), total); }
}

void InfraStack::HandleICMP(const uint8_t* ip, size_t ipLen, const uint8_t* eth, std::vector<Frame>& out)
{
    const size_t ihl = (ip[0] & 15) * 4;
    if (R32(ip + 16) != GatewayIP || ipLen < ihl + 8 || ip[ihl] != 8) return;
    std::vector<uint8_t> icmp(ip + ihl, ip + ipLen);
    icmp[0] = 0; W16(&icmp[2], 0);
    W16(&icmp[2], Checksum(icmp.data(), icmp.size()));
    std::array<uint8_t, 6> dst;
    std::copy(eth + 6, eth + 12, dst.begin());
    out.push_back(BuildIPv4(dst, GwMac, GatewayIP, R32(ip + 12), 1, icmp.data(), icmp.size()));
}

void InfraStack::HandleDHCP(const uint8_t*, const uint8_t* udp, size_t udpLen, std::vector<Frame>& out)
{
    const uint8_t* b = udp + 8;
    const size_t n = udpLen - 8;
    if (n < 240 || b[0] != 1 || R32(b + 236) != 0x63825363u) return;
    uint8_t type = 0;
    for (size_t i = 240; i < n;)
    {
        const uint8_t code = b[i];
        if (code == 255) break;
        if (code == 0) { i++; continue; }
        if (i + 1 >= n) break;
        const uint8_t len = b[i + 1];
        if (i + 2 + len > n) break;
        if (code == 53 && len == 1) type = b[i + 2];
        i += 2 + len;
    }
    uint8_t replyType = 0;
    if (type == 1) { Counters.dhcpDiscover++; replyType = 2; }
    else if (type == 3) { Counters.dhcpRequest++; replyType = 5; }
    else return;

    std::vector<uint8_t> r(300, 0);
    r[0] = 2; r[1] = b[1]; r[2] = b[2]; r[3] = 0;
    std::memcpy(&r[4], b + 4, 4);      // xid
    std::memcpy(&r[10], b + 10, 2);    // flags
    W32(&r[16], ClientIP);             // yiaddr
    W32(&r[20], GatewayIP);            // siaddr
    std::memcpy(&r[28], b + 28, 16);   // chaddr
    W32(&r[236], 0x63825363u);
    size_t o = 240;
    auto opt = [&](uint8_t code, uint8_t len, uint32_t value) {
        r[o++] = code; r[o++] = len;
        for (int i = len - 1; i >= 0; i--) r[o++] = uint8_t(value >> (8 * i));
    };
    opt(53, 1, replyType);
    opt(54, 4, GatewayIP);
    opt(51, 4, 86400);
    opt(58, 4, 43200);
    opt(59, 4, 75600);
    opt(1, 4, NetMask);
    opt(3, 4, GatewayIP);
    opt(6, 4, GatewayIP);
    opt(28, 4, (GatewayIP & NetMask) | 0xFF);
    r[o++] = 255;
    const std::array<uint8_t, 6> broadcast{{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}};
    out.push_back(BuildUDP(broadcast, GwMac, GatewayIP, 0xFFFFFFFFu, 67, 68, r.data(), r.size()));
    INFRA_LOG("InfraStack DHCP %s -> %u.%u.%u.%u\n", replyType == 2 ? "offer" : "ack",
              ClientIP >> 24, (ClientIP >> 16) & 255, (ClientIP >> 8) & 255, ClientIP & 255);
}

uint32_t InfraStack::ChooseUpstream(const uint8_t* dns, size_t len, uint32_t queriedServer)
{
    // Si el usuario puso un DNS manual en la conexion del juego, se respeta.
    LastQueryName = ParseName(dns, len);
    const std::string& n = LastQueryName;
    const bool nintendo = EndsWith(n, "nintendowifi.net") || EndsWith(n, "gamespy.com") || EndsWith(n, "nintendo.com")
                       || EndsWith(n, "wiimmfi.de") || EndsWith(n, "nintendo.net") || EndsWith(n, "nintendo.co.jp");
    if (queriedServer && queriedServer != GatewayIP) return queriedServer;
    return nintendo ? WfcDNS : FallbackDNS;
}

void InfraStack::HandleDNS(const uint8_t* ip, const uint8_t* udp, size_t udpLen, std::vector<Frame>&)
{
    const uint8_t* q = udp + 8;
    const size_t n = udpLen - 8;
    if (n < 12 || (q[2] & 0x80)) return; // no es consulta
    if (WfcRefused()) return; // sin respuesta: el juego mostrara su error de conexion
    Counters.dnsQuery++;
    MarkWfcOnline("DNS");
    const uint32_t queried = R32(ip + 16);
    const uint32_t upstream = ChooseUpstream(q, n, queried);
    if (Pending.size() >= 16) { ::close(Pending.front().fd); Pending.erase(Pending.begin()); }

    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { INFRA_LOG("InfraStack DNS socket error %d\n", errno); return; }
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(53);
    to.sin_addr.s_addr = htonl(upstream);
    if (::sendto(fd, q, n, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to)) < 0)
    {
        INFRA_LOG("InfraStack DNS sendto error %d\n", errno);
        ::close(fd);
        return;
    }
    PendingQuery pending;
    pending.fd = fd;
    pending.deadline = NowMS() + DnsTimeoutMS;
    pending.guestMac = GuestMac;
    pending.guestIP = R32(ip + 12);
    pending.guestPort = R16(udp);
    pending.shownServerIP = queried;
    Pending.push_back(pending);
    INFRA_LOG("InfraStack DNS query '%s' -> %u.%u.%u.%u\n", LastQueryName.c_str(),
              upstream >> 24, (upstream >> 16) & 255, (upstream >> 8) & 255, upstream & 255);
}

namespace {
constexpr uint8_t FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16;
constexpr size_t TcpMaxSegment = 1400, TcpBuffer = 32768;
constexpr uint64_t TcpResendMS = 1000, TcpConnectMS = 10000, UdpIdleMS = 180000;
}

void InfraStack::ProbeTls(TcpConn& c, bool fromHost, const uint8_t* data, size_t n)
{
    if (fromHost) c.bytesIn += n; else c.bytesOut += n;
    if (!c.probeOn) return;
    std::vector<uint8_t>& buf = fromHost ? c.probeIn : c.probeOut;
    bool& off = fromHost ? c.probeInOff : c.probeOutOff;
    if (off) return;
    if (buf.size() < 16384) buf.insert(buf.end(), data, data + std::min<size_t>(n, 16384 - buf.size()));
    const unsigned port = c.remotePort;
    (void)port;
    char dir[24];
    std::snprintf(dir, sizeof(dir), "%s %u", fromHost ? "<-" : "->", port);
    auto emit = [&](const char* fmt, ...) {
        char line[300];
        va_list ap; va_start(ap, fmt); std::vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
        INFRA_LOG("InfraStack TLS %s\n", line);
    };
    size_t& done = fromHost ? c.probeInDone : c.probeOutDone;
    unsigned& app = fromHost ? c.appIn : c.appOut;
    if (!tlsprobe::Parse(emit, dir, buf, done, app)) off = true;
}

void InfraStack::SendTCP(const TcpConn& c, uint8_t flags, uint32_t seq, const uint8_t* data, size_t length, std::vector<Frame>& out)
{
    const size_t header = (flags & SYN) ? 24 : 20;
    std::vector<uint8_t> t(header + length, 0);
    W16(&t[0], c.remotePort); W16(&t[2], c.guestPort);
    W32(&t[4], seq); W32(&t[8], c.rcvNxt);
    t[12] = uint8_t(header / 4 << 4); t[13] = flags;
    W16(&t[14], uint16_t(std::min<size_t>(8192, TcpBuffer - std::min(TcpBuffer, c.toHost.size()))));
    if (flags & SYN) { t[20] = 2; t[21] = 4; W16(&t[22], uint16_t(TcpMaxSegment)); }
    if (length) std::memcpy(&t[header], data, length);
    uint32_t sum = (c.remoteIP >> 16) + (c.remoteIP & 0xFFFF) + (c.guestIP >> 16) + (c.guestIP & 0xFFFF) + 6 + uint32_t(t.size());
    sum += uint16_t(~Checksum(t.data(), t.size()));
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    W16(&t[16], uint16_t(~sum));
    out.push_back(BuildIPv4(c.guestMac, GwMac, c.remoteIP, c.guestIP, 6, t.data(), t.size()));
}

void InfraStack::HandleTCP(const uint8_t* ip, const uint8_t* tcp, size_t length, std::vector<Frame>& out)
{
    const size_t header = (tcp[12] >> 4) * 4;
    if (header < 20 || header > length) return;
    const uint8_t flags = tcp[13];
    const uint32_t seq = R32(tcp + 4), ack = R32(tcp + 8);
    TcpConn key;
    key.guestMac = GuestMac;
    key.guestIP = R32(ip + 12); key.remoteIP = R32(ip + 16);
    key.guestPort = R16(tcp); key.remotePort = R16(tcp + 2);
    auto it = std::find_if(Tcp.begin(), Tcp.end(), [&](const TcpConn& c) {
        return c.guestPort == key.guestPort && c.remotePort == key.remotePort && c.remoteIP == key.remoteIP; });

    if ((flags & SYN) && !(flags & ACK))
    {
        if (it != Tcp.end())
        {
            if (it->guestISS == seq)
            {
                if (it->state == TcpConn::SynAckSent) SendTCP(*it, SYN | ACK, it->iss, nullptr, 0, out);
                return;
            }
            ::close(it->fd);
            Tcp.erase(it);
        }
        TcpConn c = key;
        c.guestISS = seq;
        c.rcvNxt = seq + 1;
        c.iss = NextISS; NextISS += 0x10000;
        c.window = R16(tcp + 14);
        for (size_t i = 20; i < header && tcp[i];)
        {
            if (tcp[i] == 1) { i++; continue; }
            if (i + 1 >= header || tcp[i + 1] < 2 || i + tcp[i + 1] > header) break;
            if (tcp[i] == 2 && tcp[i + 1] == 4) c.mss = R16(tcp + i + 2);
            i += tcp[i + 1];
        }
        c.mss = uint16_t(std::max<size_t>(64, std::min<size_t>(c.mss, TcpMaxSegment)));
        const bool allowed = !WfcRefused() && c.remoteIP != GatewayIP && (c.remoteIP >> 24) != 127 && (c.remoteIP >> 24) != 0 && Tcp.size() < 16;
        if (allowed) c.fd = ::socket(AF_INET, SOCK_STREAM, 0);
        bool ok = c.fd >= 0;
        if (ok)
        {
            ::fcntl(c.fd, F_SETFL, ::fcntl(c.fd, F_GETFL, 0) | O_NONBLOCK);
            int on = 1;
            ::setsockopt(c.fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
            sockaddr_in to{};
            to.sin_family = AF_INET;
            to.sin_port = htons(c.remotePort);
            to.sin_addr.s_addr = htonl(c.remoteIP);
            ok = ::connect(c.fd, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == 0 || errno == EINPROGRESS;
        }
        if (ok) MarkWfcOnline("TCP");
        INFRA_LOG("InfraStack TCP conectar %u.%u.%u.%u:%u %s\n", c.remoteIP >> 24, (c.remoteIP >> 16) & 255,
                  (c.remoteIP >> 8) & 255, c.remoteIP & 255, c.remotePort, ok ? "iniciado" : "rechazado");
        if (!ok)
        {
            if (c.fd >= 0) ::close(c.fd);
            SendTCP(c, RST | ACK, 0, nullptr, 0, out);
            return;
        }
        c.probeOn = (c.remotePort == 443);
        c.lastActivity = NowMS();
        Tcp.push_back(std::move(c));
        return;
    }

    if (it == Tcp.end())
    {
        if (!(flags & RST)) { key.rcvNxt = seq + uint32_t(length - header) + ((flags & FIN) ? 1 : 0); SendTCP(key, RST | ACK, (flags & ACK) ? ack : 0, nullptr, 0, out); }
        return;
    }
    TcpConn& c = *it;
    if (flags & RST) { INFRA_LOG("InfraStack TCP puerto %u: el juego manda RST enviado=%zu recibido=%zu\n", it->remotePort, it->bytesOut, it->bytesIn); ::close(c.fd); Tcp.erase(it); return; }
    if (!(flags & ACK) || c.state == TcpConn::Connecting) return;
    c.lastActivity = NowMS();
    c.window = R16(tcp + 14);
    if (c.state == TcpConn::SynAckSent)
    {
        if (ack != c.iss + 1) return;
        c.state = TcpConn::Established;
        c.sndUna = c.sndNxt = c.sndMax = ack;
        c.retries = 0;
    }
    else
    {
        const uint32_t acked = ack - c.sndUna;
        if (acked && acked <= c.sndMax - c.sndUna)
        {
            if (acked > c.sndNxt - c.sndUna) c.sndNxt = ack;
            const size_t bytes = std::min<size_t>(acked, c.toGuest.size());
            if (acked > bytes) c.finAcked = c.finSent = true;
            c.toGuest.erase(c.toGuest.begin(), c.toGuest.begin() + bytes);
            c.sndUna = ack;
            c.retries = 0;
        }
    }
    const size_t payload = length - header;
    const bool fin = flags & FIN;
    if (payload || fin)
    {
        const uint32_t skip = c.rcvNxt - seq;   // bytes repetidos al principio
        if (skip <= payload && !c.guestFin)
        {
            const size_t take = std::min(payload - skip, TcpBuffer - std::min(TcpBuffer, c.toHost.size()));
            c.toHost.insert(c.toHost.end(), tcp + header + skip, tcp + header + skip + take);
            if (take) { if (c.remotePort == 80 && IsVipRequest(tcp + header + skip, take)) c.plazaVip = true;  ProbeTls(c, false, tcp + header + skip, take); if (IsTextPort(c.remotePort)) DumpTcpText(c.remotePort, false, tcp + header + skip, take); }
            c.rcvNxt += uint32_t(take);
            if (fin && skip + take == payload)
            {
                c.guestFin = true; c.rcvNxt++;
                INFRA_LOG("InfraStack TCP puerto %u: el juego cierra (FIN) enviado=%zu recibido=%zu\n", c.remotePort, c.bytesOut, c.bytesIn);
            }
        }
        SendTCP(c, ACK, c.sndNxt, nullptr, 0, out);
    }
    PumpTCP(c, out);
    if (c.dead) { ::close(c.fd); Tcp.erase(it); }
}

void InfraStack::PumpTCP(TcpConn& c, std::vector<Frame>& out)
{
    const uint64_t now = NowMS();
    auto abort = [&](const char* why) {
        INFRA_LOG("InfraStack TCP puerto %u abortado: %s (%d)\n", c.remotePort, why, errno);
        SendTCP(c, RST | ACK, c.state == TcpConn::Established ? c.sndNxt : 0, nullptr, 0, out);
        c.dead = true;
    };
    if (c.state == TcpConn::Connecting)
    {
        pollfd p{c.fd, POLLOUT, 0};
        if (::poll(&p, 1, 0) > 0)
        {
            int error = 0;
            socklen_t size = sizeof(error);
            if (::getsockopt(c.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0 || error) { errno = error; return abort("conexion fallida"); }
            INFRA_LOG("InfraStack TCP puerto %u conectado\n", c.remotePort);
            c.state = TcpConn::SynAckSent;
            c.lastSend = c.lastActivity = now;
            SendTCP(c, SYN | ACK, c.iss, nullptr, 0, out);
        }
        else if (now - c.lastActivity > TcpConnectMS) abort("sin respuesta");
        return;
    }
    // Una conexion establecida puede estar callada horas (p. ej. la sesion de amigos de GameSpy): no se cierra por inactividad.
    // Si el servidor desaparece, el keepalive del socket lo detecta y se avisa con RST.
    if (c.state == TcpConn::SynAckSent)
    {
        if (now - c.lastSend > TcpResendMS)
        {
            if (++c.retries > 8) return abort("el juego no confirma");
            c.lastSend = now;
            SendTCP(c, SYN | ACK, c.iss, nullptr, 0, out);
        }
        return;
    }

    if (!c.toHost.empty())
    {
        const ssize_t sent = ::send(c.fd, c.toHost.data(), c.toHost.size(), MSG_NOSIGNAL);
        if (sent > 0) c.toHost.erase(c.toHost.begin(), c.toHost.begin() + sent);
        else if (errno != EAGAIN && errno != EWOULDBLOCK) return abort("error al enviar");
    }
    if (c.guestFin && c.toHost.empty() && !c.shutDone) { ::shutdown(c.fd, SHUT_WR); c.shutDone = true; }

    while (!c.hostEof && c.toGuest.size() < TcpBuffer)
    {
        uint8_t buffer[4096];
        const ssize_t got = ::recv(c.fd, buffer, std::min(sizeof(buffer), TcpBuffer - c.toGuest.size()), 0);
        if (got > 0)
        {
            const std::string vip = c.plazaVip ? VipFallback(buffer, size_t(got)) : std::string();
            c.plazaVip = false; // solo se revisa el principio de la respuesta
            if (!vip.empty())
            {
                c.toGuest.insert(c.toGuest.end(), vip.begin(), vip.end());
                c.hostEof = true;
                c.lastActivity = now;
                INFRA_LOG("InfraStack PARCHE getVIP: el servidor dio 500, se entrega lista VIP vacia\n");
                break;
            }
            c.toGuest.insert(c.toGuest.end(), buffer, buffer + got); c.lastActivity = now; ProbeTls(c, true, buffer, size_t(got)); if (IsTextPort(c.remotePort)) DumpTcpText(c.remotePort, true, buffer, size_t(got)); }
        else if (got == 0)
        {
            c.hostEof = true;
            INFRA_LOG("InfraStack TCP puerto %u: el servidor cierra (EOF) enviado=%zu recibido=%zu\n", c.remotePort, c.bytesOut, c.bytesIn);
        }
        else if (errno != EAGAIN && errno != EWOULDBLOCK) return abort("error al recibir");
        else break;
    }

    if (c.sndNxt != c.sndUna && now - c.lastSend > TcpResendMS)
    {
        if (++c.retries > 8) return abort("el juego no confirma");
        c.sndNxt = c.sndUna;
        c.finSent = false;
    }
    size_t window = std::min<size_t>(c.window, 4u * c.mss);
    if (!c.window && now - c.lastSend > TcpResendMS) window = 1;
    size_t inflight = c.sndNxt - c.sndUna;
    while (inflight < c.toGuest.size() && inflight < window)
    {
        const size_t n = std::min({size_t(c.mss), c.toGuest.size() - inflight, window - inflight});
        SendTCP(c, ACK | PSH, c.sndNxt, c.toGuest.data() + inflight, n, out);
        c.sndNxt += uint32_t(n);
        inflight += n;
        c.lastSend = now;
    }
    if (c.hostEof && !c.finSent && !c.finAcked && inflight == c.toGuest.size())
    {
        SendTCP(c, FIN | ACK, c.sndNxt, nullptr, 0, out);
        c.sndNxt++;
        c.finSent = true;
        c.lastSend = now;
    }
    if (c.sndNxt - c.sndUna > c.sndMax - c.sndUna) c.sndMax = c.sndNxt;
    if (c.guestFin && c.finAcked && c.toHost.empty()) c.dead = true;
}

void InfraStack::HandleUDP(const uint8_t* ip, const uint8_t* udp, size_t udpLen, std::vector<Frame>&)
{
    const uint32_t dst = R32(ip + 16);
    // Solo trafico unicast hacia internet: nada de difusion, multidifusion, el propio router ni loopback.
    if (dst == GatewayIP || dst == 0xFFFFFFFFu || (dst >> 28) == 14 || (dst >> 24) == 127 || (dst >> 24) == 0)
    {
        Counters.other++;
        char hex[200];
        HexLine(hex, sizeof(hex), udp + 8, udpLen - 8);
        DropLog("UDP %u -> %u.%u.%u.%u:%u bytes=%zu | %s", unsigned(R16(udp)), dst >> 24, (dst >> 16) & 255, (dst >> 8) & 255, dst & 255, unsigned(R16(udp + 2)), udpLen - 8, hex);
        return;
    }
    const uint16_t sport = R16(udp), dport = R16(udp + 2);
    const uint64_t now = NowMS();
    auto it = std::find_if(Udp.begin(), Udp.end(), [&](const UdpFlow& u) { return u.guestPort == sport; });
    if (it == Udp.end())
    {
        if (Udp.size() >= 16)
        {
            auto oldest = std::min_element(Udp.begin(), Udp.end(), [](const UdpFlow& a, const UdpFlow& b) { return a.lastActivity < b.lastActivity; });
            ::close(oldest->fd);
            Udp.erase(oldest);
        }
        if (WfcRefused()) return;
        MarkWfcOnline("UDP");
        UdpFlow flow;
        flow.fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (flow.fd < 0) { INFRA_LOG("InfraStack UDP socket error %d\n", errno); return; }
        ::fcntl(flow.fd, F_SETFL, ::fcntl(flow.fd, F_GETFL, 0) | O_NONBLOCK);
        flow.guestPort = sport;
        Udp.push_back(flow);
        it = Udp.end() - 1;
    }
    it->guestMac = GuestMac;
    it->guestIP = R32(ip + 12);
    it->lastActivity = now;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(dport);
    to.sin_addr.s_addr = htonl(dst);
    const ssize_t sent = ::sendto(it->fd, udp + 8, udpLen - 8, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    ++g_udpOut;
    std::snprintf(g_lastRemote, sizeof(g_lastRemote), "%u.%u.%u.%u:%u", dst >> 24, (dst >> 16) & 255, (dst >> 8) & 255, dst & 255, dport);
    if (g_udpDetail < 500)
    {
        ++g_udpDetail;
        char hex[200];
        HexLine(hex, sizeof(hex), udp + 8, udpLen - 8);
        INFRA_LOG("InfraStack UDP %u -> %u.%u.%u.%u:%u bytes=%zu %s | %s\n", sport, dst >> 24, (dst >> 16) & 255, (dst >> 8) & 255, dst & 255,
                  dport, udpLen - 8, sent < 0 ? "ERROR" : "enviado", hex);
    }
    UdpSummary(now);
}

void InfraStack::Poll(std::vector<Frame>& out)
{
    if (g_udpOut || g_udpIn) UdpSummary(NowMS());
    for (size_t i = 0; i < Udp.size();)
    {
        auto& u = Udp[i];
        const uint64_t now = NowMS();
        for (int n = 0; n < 8; n++)
        {
            uint8_t buffer[1600];
            sockaddr_in from{};
            socklen_t size = sizeof(from);
            const ssize_t got = ::recvfrom(u.fd, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &size);
            if (got < 0) break;
            u.lastActivity = now;
            if (got > 1472) { DropLog("UDP entrante demasiado grande bytes=%zd", got); continue; }
            const uint32_t src = ntohl(from.sin_addr.s_addr);
            out.push_back(BuildUDP(u.guestMac, GwMac, src, u.guestIP, ntohs(from.sin_port), u.guestPort, buffer, size_t(got)));
            ++g_udpIn;
            std::snprintf(g_lastRemote, sizeof(g_lastRemote), "%u.%u.%u.%u:%u", src >> 24, (src >> 16) & 255, (src >> 8) & 255, src & 255, unsigned(ntohs(from.sin_port)));
            if (g_udpDetail < 500)
            {
                ++g_udpDetail;
                char hex[200];
                HexLine(hex, sizeof(hex), buffer, size_t(got));
                INFRA_LOG("InfraStack UDP %u <- %u.%u.%u.%u:%u bytes=%zd | %s\n", u.guestPort, src >> 24, (src >> 16) & 255, (src >> 8) & 255,
                          src & 255, ntohs(from.sin_port), got, hex);
            }
            UdpSummary(now);
        }
        if (now - u.lastActivity > UdpIdleMS) { ::close(u.fd); Udp.erase(Udp.begin() + i); }
        else i++;
    }
    for (size_t i = 0; i < Tcp.size();)
    {
        PumpTCP(Tcp[i], out);
        if (Tcp[i].dead) { ::close(Tcp[i].fd); Tcp.erase(Tcp.begin() + i); }
        else i++;
    }
    if (Pending.empty()) return;
    const uint64_t now = NowMS();
    for (size_t i = 0; i < Pending.size();)
    {
        auto& p = Pending[i];
        uint8_t buffer[1500];
        const ssize_t got = ::recv(p.fd, buffer, sizeof(buffer), 0);
        if (got > 0)
        {
            out.push_back(BuildUDP(p.guestMac, GwMac, p.shownServerIP, p.guestIP, 53, p.guestPort, buffer, size_t(got)));
            Counters.dnsAnswer++;
            INFRA_LOG("InfraStack DNS respuesta %s\n", DescribeDnsAnswer(buffer, size_t(got)).c_str());
            ::close(p.fd);
            Pending.erase(Pending.begin() + i);
        }
        else if (now >= p.deadline)
        {
            Counters.dnsTimeout++;
            INFRA_LOG("InfraStack DNS timeout\n");
            ::close(p.fd);
            Pending.erase(Pending.begin() + i);
        }
        else i++;
    }
}

} // namespace melonDS
