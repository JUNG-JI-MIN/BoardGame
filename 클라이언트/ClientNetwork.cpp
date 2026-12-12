#include "ClientNetwork.h"

#include <chrono>
#include <stdexcept>
#include <utility>

namespace {
Socket ConnectSocket(const std::string& host, std::stop_token stop)
{
    using namespace std::chrono_literals;
    Socket socket(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(ServerPort);
    if (InetPtonA(AF_INET, host.c_str(), &address.sin_addr) != 1) {
        throw std::runtime_error("Invalid IPv4 address");
    }

    socket.SetNonblocking();
    if (connect(socket.Get(), reinterpret_cast<const sockaddr*>(&address),
                static_cast<int>(sizeof(address))) == 0) {
        return socket;
    }
    const int connectError = WSAGetLastError();
    if (connectError != WSAEWOULDBLOCK) {
        throw std::runtime_error(WinsockError("connect", connectError));
    }

    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!stop.stop_requested()) {
        fd_set writable;
        fd_set exceptions;
        FD_ZERO(&writable);
        FD_ZERO(&exceptions);
        FD_SET(socket.Get(), &writable);
        FD_SET(socket.Get(), &exceptions);
        timeval timeout{0, 100000};
        const int ready = select(0, nullptr, &writable, &exceptions, &timeout);
        if (ready == SOCKET_ERROR) {
            throw std::runtime_error(WinsockError("select(connect)", WSAGetLastError()));
        }
        if (ready > 0) {
            int result = 0;
            int size = static_cast<int>(sizeof(result));
            if (getsockopt(socket.Get(), SOL_SOCKET, SO_ERROR,
                           reinterpret_cast<char*>(&result), &size) == SOCKET_ERROR) {
                throw std::runtime_error(WinsockError("getsockopt(SO_ERROR)", WSAGetLastError()));
            }
            if (result != 0 || FD_ISSET(socket.Get(), &exceptions)) {
                throw std::runtime_error(WinsockError("connect", result != 0 ? result : WSAECONNABORTED));
            }
            return socket;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            throw std::runtime_error(WinsockError("connect", WSAETIMEDOUT));
        }
    }
    throw std::runtime_error("Connection cancelled");
}
}

ClientNetwork::~ClientNetwork()
{
    Close();
}

void ClientNetwork::Open(HWND window, std::string host, lobby::Request firstRequest)
{
    Close();
    thread_ = std::jthread(
        [this, window, host = std::move(host), request = std::move(firstRequest)](std::stop_token stop) {
            try {
                auto connection = std::make_shared<TcpConnection>(ConnectSocket(host, stop));
                if (!connection->Send(lobby::Encode(request))) {
                    throw std::runtime_error("Could not queue the first lobby request");
                }
                {
                    std::lock_guard lock(mutex_);
                    connection_ = connection;
                }
                bool invalidPacket = false;
                const auto reason = connection->Run(stop, [&](std::string payload) {
                    if (auto reply = lobby::DecodeReply(payload)) {
                        return Publish(window, std::move(*reply));
                    }
                    invalidPacket = true;
                    return false;
                });
                {
                    std::lock_guard lock(mutex_);
                    connection_.reset();
                }
                if (!stop.stop_requested()) {
                    Publish(window, invalidPacket ? std::string("Invalid lobby packet") : reason);
                }
            } catch (const std::exception& error) {
                if (!stop.stop_requested()) {
                    Publish(window, std::string(error.what()));
                }
            }
        });
}

void ClientNetwork::Close()
{
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
    std::lock_guard lock(mutex_);
    connection_.reset();
    events_.clear();
}

bool ClientNetwork::Send(const lobby::Request& request)
{
    std::lock_guard lock(mutex_);
    return connection_ && connection_->Send(lobby::Encode(request));
}

bool ClientNetwork::Publish(HWND window, Event event)
{
    std::lock_guard lock(mutex_);
    if (events_.size() >= 256 && std::holds_alternative<lobby::Reply>(event)) {
        return false;
    }
    const bool notify = events_.empty();
    events_.push_back(std::move(event));
    return !notify || PostMessageW(window, MessageReady, 0, 0) != 0;
}

std::deque<ClientNetwork::Event> ClientNetwork::TakeEvents()
{
    std::deque<Event> events;
    std::lock_guard lock(mutex_);
    events.swap(events_);
    return events;
}
