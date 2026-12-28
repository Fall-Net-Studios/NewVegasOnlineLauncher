#pragma once

#include <functional>
#include <memory>
#include <string>

using P2PLog = std::function<void(const std::string&)>;

struct P2PHostConfig {
    std::string meetHost;
    int meetPort = 0;
    std::string serverId, secret;
    int localPort = 0;
};

class P2PHost {
public:
    P2PHost(const P2PHostConfig& config, P2PLog log);
    ~P2PHost();
    bool Start(std::string& why);
    void Stop();
    bool Ready() const;
    int Players() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

struct P2PJoinConfig {
    std::string meetHost;
    int meetPort = 0;
};

class P2PJoin {
public:
    P2PJoin(const P2PJoinConfig& config, P2PLog log);
    ~P2PJoin();
    bool Connect(const std::string& token, std::string& why);
    int LocalPort() const;
    bool Alive() const;
    void Stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
