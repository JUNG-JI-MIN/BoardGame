#include "TcpConnection.h"

#include <chrono>
#include <optional>
#include <stdexcept>
#include <utility>

namespace {
constexpr std::size_t HeaderBytes = 2;
constexpr std::size_t MaxQueuedMessages = 64;
}

std::string WinsockError(std::string_view function, int code)
{
    return std::string(function) + " failed (Winsock " + std::to_string(code) + ")";
}

Winsock::Winsock()
{
    WSADATA data{};
    const int result = WSAStartup(MAKEWORD(2, 2), &data);
    if (result != 0) {
        throw std::runtime_error(WinsockError("WSAStartup", result));
    }
}

Winsock::~Winsock()
{
    WSACleanup();
}

Socket::Socket(SOCKET socket) : socket_(socket)
{
    if (socket_ == INVALID_SOCKET) {
        throw std::runtime_error(WinsockError("socket", WSAGetLastError()));
    }
}

Socket::Socket(Socket&& other) noexcept
    : socket_(std::exchange(other.socket_, INVALID_SOCKET))
{
}

Socket::~Socket()
{
    if (socket_ != INVALID_SOCKET) {
        closesocket(socket_);
    }
}

void Socket::SetNonblocking() const
{
    u_long enabled = 1;
    if (ioctlsocket(socket_, FIONBIO, &enabled) == SOCKET_ERROR) {
        throw std::runtime_error(WinsockError("ioctlsocket(FIONBIO)", WSAGetLastError()));
    }
}

TcpConnection::TcpConnection(Socket socket) : socket_(std::move(socket))
{
    const BOOL enabled = TRUE;
    if (setsockopt(socket_.Get(), IPPROTO_TCP, TCP_NODELAY,
                   reinterpret_cast<const char*>(&enabled), static_cast<int>(sizeof(enabled))) == SOCKET_ERROR) {
        throw std::runtime_error(WinsockError("setsockopt(TCP_NODELAY)", WSAGetLastError()));
    }
    socket_.SetNonblocking();
}

bool TcpConnection::Send(std::string_view message)
{
    if (message.empty() || message.size() > MaxMessageBytes) {
        return false;
    }

    std::string frame(HeaderBytes, '\0');
    frame[0] = static_cast<char>(message.size() >> 8);
    frame[1] = static_cast<char>(message.size() & 0xff);
    frame.append(message);

    std::lock_guard lock(outgoingMutex_);
    if (outgoing_.size() == MaxQueuedMessages) {
        return false;
    }
    outgoing_.push_back(std::move(frame));
    return true;
}

std::string TcpConnection::Run(std::stop_token stop,
                               const std::function<bool(std::string)>& onMessage,
                               StopMode stopMode)
{
    try {
        using Clock = std::chrono::steady_clock;
        std::optional<Clock::time_point> flushDeadline;
        while (!sendQueueFull_) {
            const bool stopping = stop.stop_requested();
            if (stopping && stopMode == StopMode::Immediate) {
                break;
            }
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(socket_.Get(), &readable);

            fd_set writable;
            FD_ZERO(&writable);
            bool hasPending;
            {
                std::lock_guard lock(outgoingMutex_);
                hasPending = !outgoing_.empty();
                if (hasPending) {
                    FD_SET(socket_.Get(), &writable);
                }
            }
            if (stopping) {
                const auto now = Clock::now();
                if (!flushDeadline) {
                    flushDeadline = now + std::chrono::milliseconds(200);
                }
                if (!hasPending || now >= *flushDeadline) {
                    break;
                }
            }

            // Recheck the send queue and stop request even when no socket event arrives.
            timeval timeout{0, 20000};
            if (select(0, stopping ? nullptr : &readable, hasPending ? &writable : nullptr,
                       nullptr, &timeout) == SOCKET_ERROR) {
                return WinsockError("select", WSAGetLastError());
            }
            if (!stopping && FD_ISSET(socket_.Get(), &readable) && !Receive(onMessage)) {
                return incoming_.empty() ? "Peer closed the connection"
                                         : "Peer closed in the middle of a message";
            }
            if (FD_ISSET(socket_.Get(), &writable)) {
                SendPending();
            }
        }
        return sendQueueFull_ ? "Send queue is full" : "Connection stopped";
    } catch (const std::exception& error) {
        return error.what();
    }
}

bool TcpConnection::Receive(const std::function<bool(std::string)>& onMessage)
{
    char buffer[4096];
    const int received = recv(socket_.Get(), buffer, static_cast<int>(sizeof(buffer)), 0);
    if (received == 0) {
        return false;
    }
    if (received == SOCKET_ERROR) {
        const int code = WSAGetLastError();
        if (code == WSAEWOULDBLOCK) {
            return true;
        }
        throw std::runtime_error(WinsockError("recv", code));
    }

    incoming_.append(buffer, received);
    std::size_t offset = 0;
    while (incoming_.size() - offset >= HeaderBytes) {
        const auto high = static_cast<unsigned char>(incoming_[offset]);
        const auto low = static_cast<unsigned char>(incoming_[offset + 1]);
        const std::size_t length = (static_cast<std::size_t>(high) << 8) | low;
        if (length == 0 || length > MaxMessageBytes) {
            throw std::runtime_error("Invalid TCP message length: " + std::to_string(length));
        }
        if (incoming_.size() - offset - HeaderBytes < length) {
            break;
        }
        if (!onMessage(incoming_.substr(offset + HeaderBytes, length))) {
            throw std::runtime_error("Incoming message was rejected");
        }
        offset += HeaderBytes + length;
    }
    incoming_.erase(0, offset);
    return true;
}

void TcpConnection::SendPending()
{
    std::lock_guard lock(outgoingMutex_);
    const std::string& frame = outgoing_.front();
    const auto remaining = static_cast<int>(frame.size() - bytesSent_);
    const int sent = send(socket_.Get(), frame.data() + bytesSent_, remaining, 0);
    if (sent == SOCKET_ERROR) {
        const int code = WSAGetLastError();
        if (code == WSAEWOULDBLOCK) {
            return;
        }
        throw std::runtime_error(WinsockError("send", code));
    }
    if (sent == 0) {
        throw std::runtime_error("send returned zero bytes");
    }

    bytesSent_ += static_cast<std::size_t>(sent);
    if (bytesSent_ == frame.size()) {
        outgoing_.pop_front();
        bytesSent_ = 0;
    }
}
