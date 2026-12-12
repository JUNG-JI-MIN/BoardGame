#pragma once

#include "TcpConnection.h"
#include "ServerLog.h"

#include <thread>

class LobbyServer final {
public:
    LobbyServer();

private:
    ServerLog log_;
    std::jthread thread_;
};
