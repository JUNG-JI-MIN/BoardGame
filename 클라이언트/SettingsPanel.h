#pragma once

#include "Emoji.h"
#include <d2d1.h>
#include <dwrite.h>
#include <functional>
#include <string>

struct SettingsPanel {
    enum class Action { None, Apply, Cancel, Page };
    bool open = false;
    bool editing = false;
    bool joining = false;
    bool connecting = false;
    static constexpr LONG JoinIpY = -60;
    static constexpr LONG JoinCodeY = 0;
    bool timestamps = true;
    int volume = 0;
    EmojiSlots slots{};
    EmojiSlots snapshot{};
    std::wstring error;
    POINT center{};
    POINT pointer{};
    int source = -1;
    int dragged = 0;
    bool sliding = false;

    bool Captured() const { return sliding || dragged; }
    void CancelDrag();
    Action Back(bool accept);
    Action Input(UINT message, POINT position);
    void Draw(ID2D1RenderTarget& canvas, ID2D1SolidColorBrush* brush, IDWriteTextFormat* font,
              IDWriteTextFormat* title, const std::function<void(int,float,float,float,float)>& image) const;
};
