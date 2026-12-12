#pragma once

#include "LobbyPackets.h"

#include <Windows.h>

class RoomSetupScene final {
public:
    static std::optional<lobby::RoomSettings> Show(HWND owner, lobby::RoomSettings current,
                                                 std::size_t occupants, bool editing);
};
