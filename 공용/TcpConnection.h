#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>

inline constexpr unsigned short ServerPort = 9000;
inline constexpr std::size_t MaxClients = 6;
inline constexpr std::size_t MaxMessageBytes = 1024;

std::string WinsockError(std::string_view function, int code);

class Winsock final {
public:
    Winsock();
    ~Winsock();
    Winsock(const Winsock&) = delete;
    Winsock& operator=(const Winsock&) = delete;
};

class Socket final {
public:
    explicit Socket(SOCKET socket);
    ~Socket();
    Socket(Socket&& other) noexcept;
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    SOCKET Get() const { return socket_; }
    void SetNonblocking() const;

private:
    SOCKET socket_;
};

class TcpConnection final {
public:
    enum class StopMode { Immediate, FlushQueuedMessages };

    explicit TcpConnection(Socket socket);

    bool Send(std::string_view message);
    void DisconnectForSendQueueOverflow() { sendQueueFull_ = true; }
    std::string Run(std::stop_token stop,
                    const std::function<bool(std::string)>& onMessage,
                    StopMode stopMode = StopMode::Immediate);

private:
    bool Receive(const std::function<bool(std::string)>& onMessage);
    void SendPending();

    Socket socket_;
    std::string incoming_;
    std::mutex outgoingMutex_;
    std::deque<std::string> outgoing_;
    std::size_t bytesSent_ = 0;
    std::atomic_bool sendQueueFull_ = false;
};
