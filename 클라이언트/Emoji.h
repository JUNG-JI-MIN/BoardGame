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

    int Count() const;
    static float Radius(float width, float height);
    void Point(float dx, float dy, float radius);
};

struct PngPixels {
    UINT width{}, height{};
    std::vector<BYTE> bytes;
};
PngPixels LoadEmbeddedPng(int resourceId);
const PngPixels& EmojiPixels(int id);
void DrawEmojiButton(const DRAWITEMSTRUCT& item, const EmojiSlots& slots);
