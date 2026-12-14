#pragma once

#include "LobbyPackets.h"
#include <Windows.h>
#include <array>
#include <chrono>
#include <vector>

using EmojiSlots = std::array<std::uint8_t, 9>;

struct EmojiWheel {
    using Clock = std::chrono::steady_clock;
    EmojiSlots slots{};
    Clock::time_point opened{};
    int selected = -1;
    bool active = false;

    POINT origin{};
    float radius = 0;
    float start = 0;
    float step = 0;
    void Open(POINT cursor, float width, float height, const EmojiSlots& equipped);
    float Angle(int slot) const { return start + slot * step; }
    static float Radius(float width, float height);
    void Point(POINT cursor);
};

struct PngPixels {
    UINT width{}, height{};
    std::vector<BYTE> bytes;
};
PngPixels LoadEmbeddedPng(int resourceId);
const PngPixels& EmojiPixels(int id);
