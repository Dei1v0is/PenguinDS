// Mini pila de red para el modo infraestructura (Nintendo WFC) de la DS emulada.
// Entrada: tramas Ethernet que el juego manda "al router". Salida: tramas Ethernet de respuesta.
// Implementa ARP, DHCP, ICMP al router, DNS (reenviado por UDP) y TCP (puente a sockets del telefono).
// UDP generico: un socket del telefono por puerto UDP del juego (sirve para GameSpy y NAT negotiation).
#ifndef SEEDLESS_INFRA_STACK_H
#define SEEDLESS_INFRA_STACK_H
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace melonDS {

class InfraStack {
public:
    using Frame = std::vector<uint8_t>;

    static constexpr uint32_t GatewayIP = (192u << 24) | (168u << 16) | (50u << 8) | 1u;
    static constexpr uint32_t ClientIP  = (192u << 24) | (168u << 16) | (50u << 8) | 20u;
    static constexpr uint32_t NetMask   = 0xFFFFFF00u;

    InfraStack();
    ~InfraStack();
    InfraStack(const InfraStack&) = delete;
    InfraStack& operator=(const InfraStack&) = delete;

    // Archivo de texto opcional, lineas "clave=valor":  wfc_dns=167.235.229.36   fallback_dns=1.1.1.1
    void LoadConfig(const char* path);
    void SetWfcDNS(uint32_t ip) { WfcDNS = ip; }
    void SetFallbackDNS(uint32_t ip) { FallbackDNS = ip; }

    const std::array<uint8_t, 6>& GatewayMAC() const { return GwMac; }

    // Procesa una trama Ethernet (14 bytes de cabecera + carga). Las respuestas inmediatas se agregan a out.
    void HandleFrame(const uint8_t* frame, size_t length, std::vector<Frame>& out);
    // Recoge respuestas DNS y datos TCP, retransmite y vence conexiones viejas.
    void Poll(std::vector<Frame>& out);
    bool HasPending() const { return !Pending.empty() || !Tcp.empty() || !Udp.empty(); }
    // Cierra todos los sockets (al empezar o terminar el modo DCF).
    void Reset();

    // Contadores para diagnostico.
    struct Stats { unsigned arp = 0, dhcpDiscover = 0, dhcpRequest = 0, dnsQuery = 0, dnsAnswer = 0, dnsTimeout = 0, other = 0; };
    const Stats& GetStats() const { return Counters; }
    std::string LastQueryName;

private:
    struct PendingQuery {
        int fd = -1;
        uint64_t deadline = 0;
        std::array<uint8_t, 6> guestMac{};
        uint32_t guestIP = 0, shownServerIP = 0;
        uint16_t guestPort = 0;
    };

    struct TcpConn {
        int fd = -1;
        enum State { Connecting, SynAckSent, Established } state = Connecting;
        std::array<uint8_t, 6> guestMac{};
        uint32_t guestIP = 0, remoteIP = 0;
        uint16_t guestPort = 0, remotePort = 0, window = 0, mss = 536;
        uint32_t guestISS = 0, rcvNxt = 0, iss = 0, sndUna = 0, sndNxt = 0, sndMax = 0;
        std::vector<uint8_t> toGuest, toHost;   // toGuest empieza en sndUna
        bool hostEof = false, guestFin = false, shutDone = false, finSent = false, finAcked = false, dead = false;
        unsigned retries = 0;
        uint64_t lastSend = 0, lastActivity = 0;
        // Solo diagnostico: copia de los primeros bytes de cada sentido (TLS) y contadores.
        std::vector<uint8_t> probeIn, probeOut;
        size_t probeInDone = 0, probeOutDone = 0, bytesIn = 0, bytesOut = 0;
        unsigned appIn = 0, appOut = 0;
        bool probeOn = false, probeInOff = false, probeOutOff = false;
        bool plazaVip = false;
    };

    struct UdpFlow {
        int fd = -1;
        std::array<uint8_t, 6> guestMac{};
        uint32_t guestIP = 0;
        uint16_t guestPort = 0;
        uint64_t lastActivity = 0;
    };
    void HandleUDP(const uint8_t* ip, const uint8_t* udp, size_t udpLen, std::vector<Frame>& out);

    void HandleTCP(const uint8_t* ip, const uint8_t* tcp, size_t length, std::vector<Frame>& out);
    void PumpTCP(TcpConn& c, std::vector<Frame>& out);
    static void ProbeTls(TcpConn& c, bool fromHost, const uint8_t* data, size_t n);
    void SendTCP(const TcpConn& c, uint8_t flags, uint32_t seq, const uint8_t* data, size_t length, std::vector<Frame>& out);

    void HandleARP(const uint8_t* p, size_t n, std::vector<Frame>& out);
    void HandleIPv4(const uint8_t* p, size_t n, std::vector<Frame>& out);
    void HandleDHCP(const uint8_t* ip, const uint8_t* udp, size_t udpLen, std::vector<Frame>& out);
    void HandleDNS(const uint8_t* ip, const uint8_t* udp, size_t udpLen, std::vector<Frame>& out);
    void HandleICMP(const uint8_t* ip, size_t ipLen, const uint8_t* eth, std::vector<Frame>& out);

    uint32_t ChooseUpstream(const uint8_t* dns, size_t len, uint32_t queriedServer);
    static Frame BuildUDP(const std::array<uint8_t, 6>& dstMac, const std::array<uint8_t, 6>& srcMac,
                          uint32_t srcIP, uint32_t dstIP, uint16_t srcPort, uint16_t dstPort,
                          const uint8_t* payload, size_t length);
    static uint64_t NowMS();

    std::array<uint8_t, 6> GwMac{{0x02, 0x50, 0x57, 0x49, 0x46, 0x49}};
    std::array<uint8_t, 6> GuestMac{};
    uint32_t WfcDNS = (167u << 24) | (235u << 16) | (229u << 8) | 36u;
    uint32_t FallbackDNS = (1u << 24) | (1u << 16) | (1u << 8) | 1u;
    std::vector<PendingQuery> Pending;
    std::vector<TcpConn> Tcp;
    std::vector<UdpFlow> Udp;
    unsigned UdpLogged = 0;
    uint32_t NextISS = 0x10000;
    Stats Counters;
};

} // namespace melonDS
#endif
