#define FD_SETSIZE 1024
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <iphlpapi.h>
#include <windows.h>
#include <bcrypt.h>

#include "P2PLink.h"
#include "kcp/ikcp.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "bcrypt.lib")

using json = nlohmann::json;

namespace {

const char kMeetMagic[4] = { 'N', 'V', 'O', 'M' };
const char kLinkMagic[4] = { 'N', 'V', 'O', 'P' };
enum : unsigned char { kPunch = 1, kPunchAck = 2, kData = 3, kPing = 4, kClose = 5 };
enum : unsigned char { kFrameData = 0, kFrameFin = 1, kFrameRst = 2 };
const int kHeader = 13;
const int kMaxDatagram = 1200;
const int kFrameHeader = 3;
const int kFrameMax = 16 * 1024;

const uint32_t kPunchEvery = 100, kPunchFor = 10000;
const uint32_t kPingEvery = 5000, kSilenceEnds = 30000;
const uint32_t kCheckInEvery = 15000, kCheckInWait = 3000, kHelloEvery = 2000, kAfterRefusal = 30000, kReadyFor = 45000;
const uint32_t kSilentMeet = 10000;
const uint32_t kJoinEvery = 1000;
const int kJoinTries = 6;
const uint32_t kClosedRemembered = 60000, kClosingGrace = 3000;
const int kKcpWindow = 256;
const size_t kToTcpMax = 512 * 1024;
const size_t kMaxSessions = 64, kMaxStreamsPerSession = 64, kMaxStreams = 900;

uint32_t NowMs()
{
    static const long long freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (uint32_t)(c.QuadPart * 1000 / freq);
}

bool Passed(uint32_t now, uint32_t then, uint32_t wait)
{
    return (int32_t)(now - then) >= (int32_t)wait;
}

std::string Hex(const unsigned char* data, size_t len)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < len; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

std::string RandomHex(size_t bytes)
{
    std::vector<unsigned char> buf(bytes);
    BCryptGenRandom(nullptr, buf.data(), (ULONG)bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return Hex(buf.data(), bytes);
}

std::string HmacHex(const std::string& key, const std::string& text)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char mac[32] = {};
    const bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG))
        && BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, (PUCHAR)key.data(), (ULONG)key.size(), 0))
        && BCRYPT_SUCCESS(BCryptHashData(hash, (PUCHAR)text.data(), (ULONG)text.size(), 0))
        && BCRYPT_SUCCESS(BCryptFinishHash(hash, mac, sizeof(mac), 0));
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok ? Hex(mac, sizeof(mac)) : std::string();
}

bool SameText(const std::string& a, const std::string& b)
{
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

bool SessionBytes(const std::string& text, unsigned char out[8])
{
    if (text.size() != 16) return false;
    for (int i = 0; i < 16; ++i) {
        const char c = text[i];
        const int v = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
        if (v < 0) return false;
        if (i % 2 == 0) out[i / 2] = (unsigned char)(v << 4);
        else out[i / 2] |= (unsigned char)v;
    }
    return true;
}

std::string Str(const json& j, const char* key)
{
    auto it = j.find(key);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

bool MakeAddr(const std::string& ip, int port, sockaddr_in& out)
{
    out = {};
    out.sin_family = AF_INET;
    out.sin_port = htons((u_short)port);
    return port > 0 && port < 65536 && inet_pton(AF_INET, ip.c_str(), &out.sin_addr) == 1;
}

bool Resolve(const std::string& host, int port, sockaddr_in& out)
{
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    if (port <= 0 || getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return false;
    out = *reinterpret_cast<sockaddr_in*>(res->ai_addr);
    freeaddrinfo(res);
    return true;
}

std::string AddrText(const sockaddr_in& a)
{
    char text[INET_ADDRSTRLEN] = "";
    inet_ntop(AF_INET, &a.sin_addr, text, sizeof(text));
    return std::string(text) + ":" + std::to_string(ntohs(a.sin_port));
}

bool SameAddr(const sockaddr_in& a, const sockaddr_in& b)
{
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

bool IsPrivate(uint32_t ip)
{
    return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8;
}

std::vector<std::string> PrivateAddresses()
{
    std::vector<std::string> out;
    DWORD best = 0;
    const bool haveBest = GetBestInterface(0x08080808, &best) == NO_ERROR;
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG size = 16 * 1024;
    std::vector<unsigned char> buf(size);
    ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    }
    if (rc != NO_ERROR) return out;
    size_t front = 0;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const in_addr addr = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr;
            if (!IsPrivate(ntohl(addr.s_addr))) continue;
            char text[INET_ADDRSTRLEN] = "";
            inet_ntop(AF_INET, &addr, text, sizeof(text));
            if (std::find(out.begin(), out.end(), std::string(text)) != out.end()) continue;
            if (haveBest && a->IfIndex == best) out.insert(out.begin() + (front++), text);
            else out.push_back(text);
        }
    }
    if (out.size() > 4) out.resize(4);
    return out;
}

void NonBlocking(SOCKET s)
{
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}

void Abort(SOCKET s)
{
    LINGER now{ 1, 0 };
    setsockopt(s, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&now), sizeof(now));
    closesocket(s);
}

SOCKET OpenUdp(int& port, std::string& why)
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) { why = "no UDP socket could be opened"; return s; }
    sockaddr_in any{};
    any.sin_family = AF_INET;
    if (bind(s, reinterpret_cast<sockaddr*>(&any), sizeof(any)) != 0) {
        closesocket(s);
        why = "the UDP socket could not be bound";
        return INVALID_SOCKET;
    }
    BOOL off = FALSE;
    DWORD got = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof(off), nullptr, 0, &got, nullptr, nullptr);
    WSAIoctl(s, SIO_UDP_NETRESET, &off, sizeof(off), nullptr, 0, &got, nullptr, nullptr);
    const int big = 1 << 20;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&big), sizeof(big));
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&big), sizeof(big));
    NonBlocking(s);
    sockaddr_in me{};
    int len = sizeof(me);
    getsockname(s, reinterpret_cast<sockaddr*>(&me), &len);
    port = ntohs(me.sin_port);
    return s;
}

class Engine;
struct Session;

struct Stream {
    uint32_t id = 0;
    Engine* engine = nullptr;
    Session* session = nullptr;
    ikcpcb* kcp = nullptr;
    SOCKET tcp = INVALID_SOCKET;
    bool connecting = false;
    bool sentFin = false;
    bool gotFin = false;
    bool shut = false;
    bool broken = false;
    bool dirty = false;
    uint32_t endedAt = 0;
    std::string toTcp, fromKcp;
};

struct Session {
    std::string name;
    unsigned char id[8] = {};
    std::vector<sockaddr_in> cands;
    sockaddr_in peer{};
    bool established = false;
    bool ending = false;
    uint32_t startedAt = 0, heardAt = 0, sentAt = 0, punchedAt = 0;
    std::map<uint32_t, std::unique_ptr<Stream>> streams;
    std::map<uint32_t, uint32_t> closed;
    uint32_t nextStream = 1;
    std::string who;
};

int KcpOutput(const char* buf, int len, ikcpcb* kcp, void* user);

enum class JoinState { Idle, Asking, Punching, Done, Failed };

class Engine {
public:
    Engine(bool host, P2PLog log) : host_(host), log_(std::move(log)) {}
    ~Engine() { Stop(); }

    void SetHost(const std::string& serverId, const std::string& secret, int localPort)
    {
        serverId_ = serverId;
        secret_ = secret;
        localPort_ = localPort;
    }

    bool Open(const std::string& meetHost, int meetPort, std::string& why)
    {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { why = "Winsock would not start"; return false; }
        wsaUp_ = true;
        if (!Resolve(meetHost, meetPort, meet_)) { why = "NV:O's meeting point (" + meetHost + ") could not be found"; return false; }
        udp_ = OpenUdp(udpPort_, why);
        return udp_ != INVALID_SOCKET;
    }

    bool OpenListener(std::string& why)
    {
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in local{};
        MakeAddr("127.0.0.1", 1, local);
        local.sin_port = 0;
        if (listener_ == INVALID_SOCKET || bind(listener_, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0
            || listen(listener_, SOMAXCONN) != 0) {
            why = "no local port could be opened for the game";
            return false;
        }
        NonBlocking(listener_);
        int len = sizeof(local);
        getsockname(listener_, reinterpret_cast<sockaddr*>(&local), &len);
        listenPort_ = ntohs(local.sin_port);
        return true;
    }

    void Start()
    {
        stop_ = false;
        thread_ = std::thread([this] { Loop(); });
    }

    void Stop()
    {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
        for (auto& [name, s] : sessions_) {
            if (s->established) Send(s->peer, kClose, *s);
            EndSession(*s, false);
        }
        sessions_.clear();
        if (listener_ != INVALID_SOCKET) closesocket(listener_);
        if (udp_ != INVALID_SOCKET) closesocket(udp_);
        listener_ = udp_ = INVALID_SOCKET;
        if (wsaUp_) WSACleanup();
        wsaUp_ = false;
        ready_ = false;
        alive_ = false;
        players_ = 0;
        std::lock_guard<std::mutex> lock(joinMutex_);
        if (joinState_ == JoinState::Asking || joinState_ == JoinState::Punching) FinishJoin(false, "it was stopped");
    }

    bool Ready() const { return ready_; }
    int Players() const { return players_; }
    bool Alive() const { return alive_; }
    int ListenPort() const { return listenPort_; }

    bool Join(const std::string& token, std::string& why)
    {
        std::unique_lock<std::mutex> lock(joinMutex_);
        joinToken_ = token;
        joinNonce_ = RandomHex(8);
        joinTries_ = 0;
        joinWhy_.clear();
        joinState_ = JoinState::Asking;
        joinCv_.wait_for(lock, std::chrono::seconds(25), [&] { return joinState_ == JoinState::Done || joinState_ == JoinState::Failed; });
        const bool ok = joinState_ == JoinState::Done;
        if (!ok) why = joinWhy_.empty() ? "it took too long" : joinWhy_;
        joinState_ = JoinState::Idle;
        return ok;
    }

    void SendKcp(Session& s, const char* data, int len)
    {
        if (s.established && len <= kMaxDatagram - kHeader) Send(s.peer, kData, s, data, len);
    }

private:
    void Loop()
    {
        while (!stop_) {
            Wait();
            const uint32_t now = NowMs();
            ReadUdp(now);
            if (!host_) Accept(now);
            for (auto& [name, s] : sessions_)
                for (auto& [id, st] : s->streams) StreamIo(*st, now);
            Tick(now);
        }
    }

    void Wait()
    {
        FD_ZERO(&rd_);
        FD_ZERO(&wr_);
        FD_ZERO(&ex_);
        FD_SET(udp_, &rd_);
        if (listener_ != INVALID_SOCKET) FD_SET(listener_, &rd_);
        for (auto& [name, s] : sessions_) {
            for (auto& [id, st] : s->streams) {
                if (st->tcp == INVALID_SOCKET || st->broken) continue;
                if (st->connecting) {
                    FD_SET(st->tcp, &wr_);
                    FD_SET(st->tcp, &ex_);
                    continue;
                }
                if (!st->sentFin && ikcp_waitsnd(st->kcp) < 2 * kKcpWindow) FD_SET(st->tcp, &rd_);
                if (!st->toTcp.empty()) FD_SET(st->tcp, &wr_);
            }
        }
        timeval tv{ 0, 10000 };
        const int n = select(0, &rd_, wr_.fd_count ? &wr_ : nullptr, ex_.fd_count ? &ex_ : nullptr, &tv);
        readable_.clear();
        writable_.clear();
        failed_.clear();
        if (n <= 0) return;
        readable_.insert(rd_.fd_array, rd_.fd_array + rd_.fd_count);
        writable_.insert(wr_.fd_array, wr_.fd_array + wr_.fd_count);
        failed_.insert(ex_.fd_array, ex_.fd_array + ex_.fd_count);
    }

    void ReadUdp(uint32_t now)
    {
        if (!readable_.count(udp_)) return;
        char buf[2048];
        for (int i = 0; i < 1024; ++i) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            const int got = recvfrom(udp_, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (got < 0) {
                if (WSAGetLastError() == WSAEWOULDBLOCK) return;
                continue;
            }
            if (got >= 4 && memcmp(buf, kMeetMagic, 4) == 0) {
                if (SameAddr(from, meet_)) OnMeet(std::string(buf + 4, got - 4), now);
            }
            else if (got >= kHeader && memcmp(buf, kLinkMagic, 4) == 0) OnLink(buf, got, from, now);
        }
    }

    void Tick(uint32_t now)
    {
        if (host_) CheckIn(now);
        else JoinTick(now);
        int connected = 0;
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            Session& s = *it->second;
            TickStreams(s, now);
            if (!s.ending) {
                if (!s.established) {
                    if (Passed(now, s.startedAt, kPunchFor)) {
                        s.ending = true;
                        if (host_) log_("A player could not get through to this PC: their network or this one would not let a direct connection through.");
                        else {
                            std::lock_guard<std::mutex> lock(joinMutex_);
                            if (joinState_ == JoinState::Punching && s.name == joinSession_)
                                FinishJoin(false, "your network or the host's would not let a direct connection through");
                        }
                    }
                    else if (Passed(now, s.punchedAt, kPunchEvery)) {
                        for (const sockaddr_in& c : s.cands) Send(c, kPunch, s);
                        s.punchedAt = now;
                    }
                }
                else if (Passed(now, s.heardAt, kSilenceEnds)) {
                    s.ending = true;
                    log_(host_ ? "A player's direct connection went quiet and was closed." : "The direct connection to the host's PC went quiet.");
                }
                else if (Passed(now, s.sentAt, kPingEvery)) Send(s.peer, kPing, s);
            }
            if (s.ending) {
                EndSession(s, true);
                it = sessions_.erase(it);
                continue;
            }
            if (s.established) ++connected;
            ++it;
        }
        if (host_) players_ = connected;
        else alive_ = connected > 0;
    }

    void Send(const sockaddr_in& to, unsigned char type, Session& s, const char* payload = nullptr, int len = 0)
    {
        char pkt[kMaxDatagram];
        memcpy(pkt, kLinkMagic, 4);
        pkt[4] = (char)type;
        memcpy(pkt + 5, s.id, 8);
        if (len > 0) memcpy(pkt + kHeader, payload, len);
        sendto(udp_, pkt, kHeader + len, 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
        if (s.established && SameAddr(to, s.peer)) s.sentAt = NowMs();
    }

    Session* FindSession(const char* id)
    {
        auto it = sessions_.find(Hex(reinterpret_cast<const unsigned char*>(id), 8));
        return it == sessions_.end() ? nullptr : it->second.get();
    }

    Session* LiveSession()
    {
        for (auto& [name, s] : sessions_)
            if (s->established && !s->ending) return s.get();
        return nullptr;
    }

    Session& AddSession(const std::string& name, const unsigned char id[8], std::vector<sockaddr_in> cands, uint32_t now)
    {
        auto old = sessions_.find(name);
        if (old != sessions_.end()) {
            EndSession(*old->second, false);
            sessions_.erase(old);
        }
        auto s = std::make_unique<Session>();
        s->name = name;
        memcpy(s->id, id, 8);
        s->cands = std::move(cands);
        s->startedAt = s->heardAt = s->sentAt = now;
        s->punchedAt = now - kPunchEvery;
        Session& out = *s;
        sessions_[name] = std::move(s);
        return out;
    }

    void OnLink(const char* buf, int len, const sockaddr_in& from, uint32_t now)
    {
        Session* s = FindSession(buf + 5);
        if (!s || s->ending) return;
        if (s->established && !SameAddr(from, s->peer)) return;
        switch ((unsigned char)buf[4]) {
        case kPunch:
            Send(from, kPunchAck, *s);
            if (!s->established) Establish(*s, from, now);
            break;
        case kPunchAck:
            if (!s->established) Establish(*s, from, now);
            break;
        case kData:
            if (!s->established) Establish(*s, from, now);
            OnData(*s, buf + kHeader, len - kHeader, now);
            break;
        case kPing:
            break;
        case kClose:
            s->ending = true;
            log_(host_ ? "A player's game closed its direct connection." : "The host's PC closed the direct connection.");
            return;
        default:
            return;
        }
        s->heardAt = now;
    }

    void Establish(Session& s, const sockaddr_in& from, uint32_t now)
    {
        s.established = true;
        s.peer = from;
        s.heardAt = s.sentAt = now;
        if (host_) {
            log_("A player connected straight to this PC (from " + AddrText(from) + ").");
            return;
        }
        log_("Connected straight to the host's PC (" + AddrText(from) + ").");
        std::lock_guard<std::mutex> lock(joinMutex_);
        if (joinState_ == JoinState::Punching && s.name == joinSession_) FinishJoin(true, "");
    }

    void EndSession(Session& s, bool forJoin)
    {
        for (auto& [id, st] : s.streams) ReleaseStream(*st);
        totalStreams_ -= s.streams.size();
        s.streams.clear();
        if (forJoin && !host_) {
            std::lock_guard<std::mutex> lock(joinMutex_);
            if (joinState_ == JoinState::Punching && !s.established && s.name == joinSession_)
                FinishJoin(false, "your network or the host's would not let a direct connection through");
        }
    }

    Stream* NewStream(Session& s, uint32_t id, SOCKET tcp, uint32_t now)
    {
        auto st = std::make_unique<Stream>();
        st->id = id;
        st->engine = this;
        st->session = &s;
        st->tcp = tcp;
        st->kcp = ikcp_create(id, st.get());
        ikcp_setoutput(st->kcp, KcpOutput);
        ikcp_setmtu(st->kcp, kMaxDatagram - kHeader);
        ikcp_wndsize(st->kcp, kKcpWindow, kKcpWindow);
        ikcp_nodelay(st->kcp, 1, 10, 2, 1);
        st->kcp->stream = 1;
        ikcp_update(st->kcp, now);
        Stream* raw = st.get();
        s.streams[id] = std::move(st);
        ++totalStreams_;
        return raw;
    }

    void ReleaseStream(Stream& st)
    {
        if (st.tcp != INVALID_SOCKET) {
            if (st.broken) Abort(st.tcp);
            else closesocket(st.tcp);
            st.tcp = INVALID_SOCKET;
        }
        if (st.kcp) ikcp_release(st.kcp);
        st.kcp = nullptr;
    }

    void SendFrame(Stream& st, unsigned char type, const char* data = nullptr, int len = 0)
    {
        const char head[kFrameHeader] = { (char)type, (char)((len >> 8) & 0xFF), (char)(len & 0xFF) };
        ikcp_send(st.kcp, head, kFrameHeader);
        if (len > 0) ikcp_send(st.kcp, data, len);
        st.dirty = true;
    }

    void Break(Stream& st, uint32_t now, bool tellOther)
    {
        if (st.broken) return;
        if (tellOther) SendFrame(st, kFrameRst);
        st.broken = true;
        st.endedAt = now;
        if (st.tcp != INVALID_SOCKET) {
            Abort(st.tcp);
            st.tcp = INVALID_SOCKET;
        }
    }

    Stream* OpenLocal(Session& s, uint32_t id, uint32_t now)
    {
        SOCKET t = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in from{}, to{};
        MakeAddr("127.0.0.2", 1, from);
        from.sin_port = 0;
        MakeAddr("127.0.0.1", localPort_, to);
        bool ok = t != INVALID_SOCKET;
        if (ok) {
            NonBlocking(t);
            ok = bind(t, reinterpret_cast<sockaddr*>(&from), sizeof(from)) == 0
                && (connect(t, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == 0 || WSAGetLastError() == WSAEWOULDBLOCK);
        }
        if (!ok && t != INVALID_SOCKET) {
            closesocket(t);
            t = INVALID_SOCKET;
        }
        Stream* st = NewStream(s, id, t, now);
        if (t == INVALID_SOCKET) Break(*st, now, true);
        else {
            BOOL on = TRUE;
            setsockopt(t, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
            st->connecting = true;
        }
        return st;
    }

    void OnData(Session& s, const char* data, int len, uint32_t now)
    {
        if (len < 24) return;
        const uint32_t conv = ikcp_getconv(data);
        auto it = s.streams.find(conv);
        Stream* st = it != s.streams.end() ? it->second.get() : nullptr;
        if (!st) {
            if (!host_ || conv == 0 || s.closed.count(conv) || s.streams.size() >= kMaxStreamsPerSession || totalStreams_ >= kMaxStreams) return;
            st = OpenLocal(s, conv, now);
        }
        if (ikcp_input(st->kcp, data, len) >= 0) st->dirty = true;
    }

    void StreamIo(Stream& st, uint32_t now)
    {
        if (st.tcp == INVALID_SOCKET || st.broken) return;
        if (st.connecting) {
            if (failed_.count(st.tcp)) { Break(st, now, true); return; }
            if (!writable_.count(st.tcp)) return;
            st.connecting = false;
        }
        if (readable_.count(st.tcp)) ReadTcp(st, now);
        FlushTcp(st, now);
    }

    void ReadTcp(Stream& st, uint32_t now)
    {
        static thread_local char buf[kFrameMax];
        for (int i = 0; i < 64 && !st.sentFin && !st.broken; ++i) {
            if (ikcp_waitsnd(st.kcp) >= 2 * kKcpWindow) return;
            const int got = recv(st.tcp, buf, kFrameMax, 0);
            if (got > 0) {
                SendFrame(st, kFrameData, buf, got);
                continue;
            }
            if (got == 0) {
                SendFrame(st, kFrameFin);
                st.sentFin = true;
            }
            else if (WSAGetLastError() != WSAEWOULDBLOCK) Break(st, now, true);
            return;
        }
    }

    void FlushTcp(Stream& st, uint32_t now)
    {
        if (st.tcp == INVALID_SOCKET || st.connecting || st.broken) return;
        while (!st.toTcp.empty()) {
            const int sent = send(st.tcp, st.toTcp.data(), (int)std::min<size_t>(st.toTcp.size(), 256 * 1024), 0);
            if (sent > 0) {
                st.toTcp.erase(0, sent);
                continue;
            }
            if (WSAGetLastError() != WSAEWOULDBLOCK) Break(st, now, true);
            return;
        }
        if (st.gotFin && !st.shut) {
            shutdown(st.tcp, SD_SEND);
            st.shut = true;
        }
    }

    void DrainKcp(Stream& st, uint32_t now)
    {
        static thread_local char buf[4096];
        while (!st.broken && st.toTcp.size() < kToTcpMax) {
            const int got = ikcp_recv(st.kcp, buf, sizeof(buf));
            if (got <= 0) break;
            st.fromKcp.append(buf, got);
            size_t at = 0;
            while (st.fromKcp.size() - at >= (size_t)kFrameHeader) {
                const unsigned char type = (unsigned char)st.fromKcp[at];
                const size_t len = ((size_t)(unsigned char)st.fromKcp[at + 1] << 8) | (unsigned char)st.fromKcp[at + 2];
                if (type > kFrameRst || len > (size_t)kFrameMax) { Break(st, now, true); return; }
                if (st.fromKcp.size() - at - kFrameHeader < len) break;
                if (type == kFrameData) st.toTcp.append(st.fromKcp, at + kFrameHeader, len);
                else if (type == kFrameFin) st.gotFin = true;
                else { Break(st, now, false); return; }
                at += kFrameHeader + len;
            }
            st.fromKcp.erase(0, at);
        }
    }

    void TickStreams(Session& s, uint32_t now)
    {
        for (auto it = s.streams.begin(); it != s.streams.end();) {
            Stream& st = *it->second;
            ikcp_update(st.kcp, now);
            if (st.kcp->state == (IUINT32)-1 && !st.broken) Break(st, now, false);
            DrainKcp(st, now);
            FlushTcp(st, now);
            if (st.dirty) {
                ikcp_flush(st.kcp);
                st.dirty = false;
            }
            const bool finished = st.sentFin && st.gotFin && st.toTcp.empty() && st.shut;
            if (finished && st.endedAt == 0) st.endedAt = now;
            if ((finished || st.broken) && (ikcp_waitsnd(st.kcp) == 0 || Passed(now, st.endedAt, kClosingGrace))) {
                ReleaseStream(st);
                if (host_) s.closed[st.id] = now;
                it = s.streams.erase(it);
                --totalStreams_;
                continue;
            }
            ++it;
        }
        for (auto it = s.closed.begin(); it != s.closed.end();)
            it = Passed(now, it->second, kClosedRemembered) ? s.closed.erase(it) : std::next(it);
    }

    void SendMeet(const json& message)
    {
        const std::string body = std::string(kMeetMagic, 4) + message.dump();
        sendto(udp_, body.data(), (int)body.size(), 0, reinterpret_cast<const sockaddr*>(&meet_), sizeof(meet_));
    }

    void OnMeet(const std::string& text, uint32_t now)
    {
        const json m = json::parse(text, nullptr, false);
        if (!m.is_object()) return;
        const std::string kind = Str(m, "t");
        if (host_) {
            heardMeet_ = true;
            if (kind == "challenge") {
                challenge_ = Str(m, "c");
                if (!challenge_.empty()) SendCheckIn(now);
            }
            else if (kind == "host_ok") OnCheckedIn(m, now);
            else if (kind == "error") OnRefused(Str(m, "why"), now);
            else if (kind == "intro") OnIntroduced(m, now);
            return;
        }
        std::lock_guard<std::mutex> lock(joinMutex_);
        if (joinState_ != JoinState::Asking || Str(m, "n") != joinNonce_) return;
        if (kind == "error") {
            const std::string why = Str(m, "why");
            FinishJoin(false, why == "token" ? "NV:O did not know the ticket (it may have run out)"
                : why == "host" ? "the host's co-op app is not connected to NV:O right now"
                : "NV:O's meeting point said no (" + why + ")");
        }
        else if (kind == "intro") {
            unsigned char id[8];
            std::vector<sockaddr_in> cands;
            if (!ReadCands(m, cands, nullptr) || !SessionBytes(Str(m, "session"), id)) {
                FinishJoin(false, "NV:O's meeting point sent an introduction this launcher cannot read");
                return;
            }
            for (auto& [name, s] : sessions_) s->ending = true;
            joinSession_ = Str(m, "session");
            AddSession(joinSession_, id, std::move(cands), now);
            joinState_ = JoinState::Punching;
        }
    }

    static bool ReadCands(const json& m, std::vector<sockaddr_in>& out, std::string* text)
    {
        auto it = m.find("cands");
        if (it == m.end() || !it->is_array() || it->empty() || it->size() > 5) return false;
        for (const auto& c : *it) {
            if (!c.is_array() || c.size() != 2 || !c[0].is_string() || !c[1].is_number_integer()) return false;
            sockaddr_in a;
            const std::string ip = c[0].get<std::string>();
            const int port = c[1].get<int>();
            if (!MakeAddr(ip, port, a)) return false;
            out.push_back(a);
            if (text) *text += (text->empty() ? "" : ",") + ip + ":" + std::to_string(port);
        }
        return true;
    }

    void CheckIn(uint32_t now)
    {
        if (awaitingOk_ && Passed(now, askedAt_, kCheckInWait)) {
            awaitingOk_ = false;
            challenge_.clear();
        }
        const bool ready = everOk_ && !Passed(now, okAt_, kReadyFor);
        if (ready_ && !ready) log_("Lost touch with NV:O's meeting point: new players cannot be introduced until it answers again.");
        ready_ = ready;
        if (!heardMeet_ && everAsked_ && !toldSilent_ && Passed(now, firstAskedAt_, kSilentMeet)) {
            toldSilent_ = true;
            log_("NV:O's meeting point at " + AddrText(meet_) + " has not answered (UDP). If this lasts, a firewall at NV:O's end "
                 "or on this network is blocking it, and players cannot be introduced to this PC.");
        }
        if (quiet_ && !Passed(now, quietSince_, kAfterRefusal)) return;
        quiet_ = false;
        if (challenge_.empty()) {
            if (!saidHello_ || Passed(now, helloAt_, kHelloEvery)) {
                SendMeet(json{ {"t", "hello"}, {"sid", serverId_} });
                helloAt_ = now;
                saidHello_ = true;
                if (!everAsked_) {
                    everAsked_ = true;
                    firstAskedAt_ = now;
                }
            }
            return;
        }
        if (!awaitingOk_ && (!everOk_ || Passed(now, okAt_, kCheckInEvery))) SendCheckIn(now);
    }

    void SendCheckIn(uint32_t now)
    {
        const std::vector<std::string> lan = PrivateAddresses();
        std::string lanText;
        for (const std::string& ip : lan) lanText += (lanText.empty() ? "" : ",") + ip;
        const std::string sig = HmacHex(secret_, "meet-host|" + serverId_ + "|" + challenge_ + "|" + lanText + "|" + std::to_string(udpPort_));
        SendMeet(json{ {"t", "host"}, {"sid", serverId_}, {"c", challenge_}, {"lan", lan}, {"port", udpPort_}, {"sig", sig} });
        awaitingOk_ = true;
        askedAt_ = now;
    }

    void OnCheckedIn(const json& m, uint32_t now)
    {
        challenge_ = Str(m, "c");
        awaitingOk_ = false;
        const bool was = ready_;
        everOk_ = true;
        okAt_ = now;
        ready_ = true;
        if (!was) log_(toldReady_ ? "Back in touch with NV:O's meeting point."
                                  : "Players can connect straight to this PC: NV:O's meeting point knows where it is (" + Str(m, "you") + ").");
        toldReady_ = true;
    }

    void OnRefused(const std::string& why, uint32_t now)
    {
        challenge_.clear();
        awaitingOk_ = false;
        if (why == "challenge") {
            saidHello_ = false;
            return;
        }
        if (told_.insert(why).second)
            log_(why == "unknown_server" ? "NV:O's meeting point does not know this server. Stop it and start it again."
                : "NV:O's meeting point refused this PC's check-in (" + why + "). Stop the server and start it again.");
        quiet_ = true;
        quietSince_ = now;
    }

    void OnIntroduced(const json& m, uint32_t now)
    {
        const std::string name = Str(m, "session");
        unsigned char id[8];
        std::vector<sockaddr_in> cands;
        std::string text;
        if (!SessionBytes(name, id) || !ReadCands(m, cands, &text)) return;
        if (!SameText(Str(m, "sig"), HmacHex(secret_, "meet-intro|" + name + "|" + text))) return;
        if (sessions_.count(name)) return;
        if (sessions_.size() >= kMaxSessions) {
            for (auto it = sessions_.begin(); it != sessions_.end(); ++it)
                if (!it->second->established) { EndSession(*it->second, false); sessions_.erase(it); break; }
            if (sessions_.size() >= kMaxSessions) return;
        }
        AddSession(name, id, std::move(cands), now).who = Str(m, "player");
    }

    void JoinTick(uint32_t now)
    {
        std::lock_guard<std::mutex> lock(joinMutex_);
        if (joinState_ != JoinState::Asking) return;
        if (joinTries_ >= kJoinTries) {
            if (Passed(now, joinAt_, kJoinEvery + 500)) FinishJoin(false, "NV:O's meeting point did not answer");
            return;
        }
        if (joinTries_ > 0 && !Passed(now, joinAt_, kJoinEvery)) return;
        SendMeet(json{ {"t", "join"}, {"token", joinToken_}, {"n", joinNonce_}, {"lan", PrivateAddresses()}, {"port", udpPort_} });
        joinTries_++;
        joinAt_ = now;
    }

    void Accept(uint32_t now)
    {
        if (listener_ == INVALID_SOCKET || !readable_.count(listener_)) return;
        for (int i = 0; i < 16; ++i) {
            SOCKET t = accept(listener_, nullptr, nullptr);
            if (t == INVALID_SOCKET) return;
            Session* s = LiveSession();
            if (!s || s->streams.size() >= kMaxStreamsPerSession || totalStreams_ >= kMaxStreams) {
                Abort(t);
                continue;
            }
            NonBlocking(t);
            BOOL on = TRUE;
            setsockopt(t, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
            NewStream(*s, s->nextStream++, t, now);
        }
    }

    void FinishJoin(bool ok, const std::string& why)
    {
        joinState_ = ok ? JoinState::Done : JoinState::Failed;
        joinWhy_ = why;
        joinCv_.notify_all();
    }

    const bool host_;
    P2PLog log_;
    std::thread thread_;
    std::atomic<bool> stop_{ false };
    bool wsaUp_ = false;
    SOCKET udp_ = INVALID_SOCKET, listener_ = INVALID_SOCKET;
    int udpPort_ = 0, listenPort_ = 0;
    sockaddr_in meet_{};
    fd_set rd_{}, wr_{}, ex_{};
    std::unordered_set<SOCKET> readable_, writable_, failed_;
    std::map<std::string, std::unique_ptr<Session>> sessions_;
    size_t totalStreams_ = 0;

    std::string serverId_, secret_, challenge_;
    int localPort_ = 0;
    bool awaitingOk_ = false, everOk_ = false, saidHello_ = false, toldReady_ = false, quiet_ = false;
    bool heardMeet_ = false, everAsked_ = false, toldSilent_ = false;
    uint32_t askedAt_ = 0, okAt_ = 0, helloAt_ = 0, quietSince_ = 0, firstAskedAt_ = 0;
    std::unordered_set<std::string> told_;
    std::atomic<bool> ready_{ false };
    std::atomic<int> players_{ 0 };

    std::mutex joinMutex_;
    std::condition_variable joinCv_;
    JoinState joinState_ = JoinState::Idle;
    std::string joinToken_, joinNonce_, joinWhy_, joinSession_;
    int joinTries_ = 0;
    uint32_t joinAt_ = 0;
    std::atomic<bool> alive_{ false };
};

int KcpOutput(const char* buf, int len, ikcpcb*, void* user)
{
    Stream* st = static_cast<Stream*>(user);
    st->engine->SendKcp(*st->session, buf, len);
    return 0;
}
}

struct P2PHost::Impl {
    P2PHostConfig config;
    P2PLog log;
    std::unique_ptr<Engine> engine;
};

P2PHost::P2PHost(const P2PHostConfig& config, P2PLog log) : impl(std::make_unique<Impl>())
{
    impl->config = config;
    impl->log = log ? std::move(log) : [](const std::string&) {};
}

P2PHost::~P2PHost() { Stop(); }

bool P2PHost::Start(std::string& why)
{
    Stop();
    auto engine = std::make_unique<Engine>(true, impl->log);
    engine->SetHost(impl->config.serverId, impl->config.secret, impl->config.localPort);
    if (!engine->Open(impl->config.meetHost, impl->config.meetPort, why)) return false;
    engine->Start();
    impl->engine = std::move(engine);
    return true;
}

void P2PHost::Stop()
{
    if (impl->engine) impl->engine->Stop();
    impl->engine.reset();
}

bool P2PHost::Ready() const { return impl->engine && impl->engine->Ready(); }
int P2PHost::Players() const { return impl->engine ? impl->engine->Players() : 0; }

struct P2PJoin::Impl {
    P2PJoinConfig config;
    P2PLog log;
    std::unique_ptr<Engine> engine;
};

P2PJoin::P2PJoin(const P2PJoinConfig& config, P2PLog log) : impl(std::make_unique<Impl>())
{
    impl->config = config;
    impl->log = log ? std::move(log) : [](const std::string&) {};
}

P2PJoin::~P2PJoin() { Stop(); }

bool P2PJoin::Connect(const std::string& token, std::string& why)
{
    if (!impl->engine) {
        auto engine = std::make_unique<Engine>(false, impl->log);
        if (!engine->Open(impl->config.meetHost, impl->config.meetPort, why) || !engine->OpenListener(why)) return false;
        engine->Start();
        impl->engine = std::move(engine);
    }
    return impl->engine->Join(token, why);
}

int P2PJoin::LocalPort() const { return impl->engine ? impl->engine->ListenPort() : 0; }
bool P2PJoin::Alive() const { return impl->engine && impl->engine->Alive(); }

void P2PJoin::Stop()
{
    if (impl->engine) impl->engine->Stop();
    impl->engine.reset();
}
