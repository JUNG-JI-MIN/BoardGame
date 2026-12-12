#pragma once

#include "TcpConnection.h"
#include "LobbyPackets.h"

#include <Windows.h>
#include <memory>
#include <thread>

class ClientNetwork final {
public:
    static constexpr UINT MessageReady = WM_APP + 1;
    using Event = std::variant<lobby::Reply, std::string>;

    ~ClientNetwork();
    void Open(HWND window, std::string host, lobby::Request firstRequest);
    void Close();
    bool Send(const lobby::Request& request);
    std::deque<Event> TakeEvents();

private:
    bool Publish(HWND window, Event event);

    std::mutex mutex_;
    std::shared_ptr<TcpConnection> connection_;
    std::deque<Event> events_;
    std::jthread thread_;
};
