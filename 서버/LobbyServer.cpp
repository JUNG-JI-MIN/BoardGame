#include "LobbyServer.h"
#include "Lobby.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <format>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
enum class EventType { Connected, Message, Disconnected };

struct ClientEvent {
    EventType type;
    lobby::PlayerId clientId;
    std::string text;
    std::weak_ptr<TcpConnection> connection;
    bool local = false;
};

class ServerWorker final {
public:
    explicit ServerWorker(ServerLog& log)
        : log_(log), lobby_(log, [this](lobby::PlayerId id, const lobby::Reply& reply) {
            SendReply(id, reply);
        }),
        thread_([this](std::stop_token stop) { Run(stop); }) {}

    bool Post(ClientEvent event)
    {
        {
            std::lock_guard lock(mutex_);
            if (event.type == EventType::Message && events_.size() >= 512) {
                return false;
            }
            events_.push_back(std::move(event));
        }
        ready_.notify_one();
        return true;
    }

private:
    void Run(std::stop_token stop)
    {
        for (;;) {
            std::unique_lock lock(mutex_);
            if (!ready_.wait(lock, stop, [this] { return !events_.empty(); })) {
                return;
            }
            auto event = std::move(events_.front());
            events_.pop_front();
            lock.unlock();

            switch (event.type) {
            case EventType::Connected:
                clients_.emplace(event.clientId, Client{std::move(event.connection), event.local});
                log_.Write(std::format("Client #{} connected from {}", event.clientId, event.text));
                break;
            case EventType::Message:
                lobby_.Handle(event.clientId, event.text, clients_.at(event.clientId).local);
                break;
            case EventType::Disconnected:
                clients_.erase(event.clientId);
                lobby_.Disconnect(event.clientId);
                log_.Write(std::format("Client #{} disconnected: {}", event.clientId, event.text));
                break;
            }
        }
    }

    void SendReply(lobby::PlayerId id, const lobby::Reply& reply)
    {
        if (const auto* error = std::get_if<lobby::S2C_Error>(&reply)) {
            log_.Write(std::format("Client #{} lobby request rejected (code {})",
                                   id, static_cast<unsigned>(error->code)));
        }
        const auto client = clients_.find(id);
        if (client != clients_.end()) {
            if (auto connection = client->second.connection.lock();
                connection && !connection->Send(lobby::Encode(reply))) {
                connection->DisconnectForSendQueueOverflow();
            }
        }
    }

    struct Client {
        std::weak_ptr<TcpConnection> connection;
        bool local;
    };

    ServerLog& log_;
    std::unordered_map<lobby::PlayerId, Client> clients_;
    Lobby lobby_;
    std::mutex mutex_;
    std::condition_variable_any ready_;
    std::deque<ClientEvent> events_;
    std::jthread thread_;
};

struct ClientThread {
    std::shared_ptr<std::atomic_bool> finished;
    std::jthread thread;
};

Socket CreateListener()
{
    Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(ServerPort);
    address.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(listener.Get(), reinterpret_cast<const sockaddr*>(&address),
             static_cast<int>(sizeof(address))) == SOCKET_ERROR) {
        throw std::runtime_error(WinsockError("bind", WSAGetLastError()));
    }
    if (listen(listener.Get(), SOMAXCONN) == SOCKET_ERROR) {
        throw std::runtime_error(WinsockError("listen", WSAGetLastError()));
    }
    listener.SetNonblocking();
    return listener;
}

void RunServer(Socket listener, ServerLog& log, std::stop_token stop)
{
    log.Write(std::format("Listening on 0.0.0.0:{} (max {} clients)", ServerPort, MaxClients));
    {
        ServerWorker worker(log);
        std::vector<ClientThread> sessions;
        lobby::PlayerId nextId = 1;

        while (!stop.stop_requested()) {
            std::erase_if(sessions, [](const ClientThread& session) { return session.finished->load(); });

            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(listener.Get(), &readable);
            timeval timeout{0, 100000};
            const int ready = select(0, &readable, nullptr, nullptr, &timeout);
            if (ready == SOCKET_ERROR) {
                throw std::runtime_error(WinsockError("select(listener)", WSAGetLastError()));
            }
            if (ready == 0 || stop.stop_requested()) {
                continue;
            }

            sockaddr_in peer{};
            int peerSize = static_cast<int>(sizeof(peer));
            const SOCKET accepted = accept(listener.Get(), reinterpret_cast<sockaddr*>(&peer), &peerSize);
            if (accepted == INVALID_SOCKET) {
                const int code = WSAGetLastError();
                if (code != WSAEWOULDBLOCK) {
                    log.Write(WinsockError("accept", code));
                }
                continue;
            }

            Socket socket(accepted);
            char ip[INET_ADDRSTRLEN]{};
            const char* peerIp = InetNtopA(AF_INET, &peer.sin_addr, ip, sizeof(ip));
            const auto endpoint = std::format("{}:{}", peerIp ? peerIp : "unknown", ntohs(peer.sin_port));
            const bool local = peer.sin_addr.s_addr == htonl(INADDR_LOOPBACK);
            if (sessions.size() >= MaxClients) {
                log.Write(std::format("Rejected {}: server is full", endpoint));
                continue;
            }

            try {
                auto connection = std::make_shared<TcpConnection>(std::move(socket));
                auto finished = std::make_shared<std::atomic_bool>(false);
                const auto id = nextId++;
                sessions.push_back({finished, std::jthread(
                    [&, id, endpoint, local, connection, finished](std::stop_token sessionStop) {
                        worker.Post({EventType::Connected, id, endpoint, connection, local});
                        auto reason = connection->Run(sessionStop, [&](std::string message) {
                            return worker.Post({EventType::Message, id, std::move(message), {}});
                        }, TcpConnection::StopMode::FlushQueuedMessages);
                        worker.Post({EventType::Disconnected, id, std::move(reason), {}});
                        finished->store(true);
                    })});
            } catch (const std::exception& error) {
                log.Write(std::format("Failed to open client session for {}: {}", endpoint, error.what()));
            }
        }
        for (auto& session : sessions) {
            session.thread.request_stop();
        }
    }
    log.Write("Server stopped");
}
}

LobbyServer::LobbyServer()
{
    log_.Write("Server starting");
    try {
        auto listener = CreateListener();
        thread_ = std::jthread([this, listener = std::move(listener)](std::stop_token stop) mutable {
            try {
                RunServer(std::move(listener), log_, stop);
            } catch (const std::exception& error) {
                log_.Write(std::format("Server error: {}", error.what()));
            }
        });
    } catch (const std::exception& error) {
        log_.Write(std::format("Server startup error: {}", error.what()));
        throw;
    }
}
