#pragma once

#include "Scene.h"
#include "SettingsPanel.h"

#include <Windows.h>
#include <array>
#include <chrono>
#include <deque>

std::wstring ToWide(std::string_view text);
std::string ToUtf8(std::wstring_view text);

class LobbyView final {
public:
    using Clock = std::chrono::steady_clock;
    struct Bubble {
        lobby::PlayerId player;
        std::wstring text;
        std::chrono::steady_clock::time_point expires;
    };

    struct Reaction {
        lobby::PlayerId player;
        std::uint8_t id;
        Clock::time_point started;
    };
    EmojiWheel wheel;
    SettingsPanel settings;
    void React(lobby::S2C_Emoji emoji);
    const auto& Reactions() const { return reactions_; }

    LobbyView();
    ~LobbyView();
    LobbyView(const LobbyView&) = delete;
    LobbyView& operator=(const LobbyView&) = delete;

    void SetState(lobby::S2C_RoomState room);
    void AddChat(const lobby::S2C_Chat& chat);
    void AddDefeat(lobby::PlayerId player);
    float DefeatOpacity(lobby::PlayerId player) const;
    bool DefeatFading(Clock::time_point now) const;
    bool ExpireOverlays(Clock::time_point now);
    std::optional<Clock::time_point> NextOverlayChange(Clock::time_point now) const;
    void Reset();
    const lobby::S2C_RoomState* Room() const { return room_ ? &*room_ : nullptr; }
    const std::deque<Bubble>& Bubbles() const { return bubbles_; }
    std::wstring_view SeatLabel(std::size_t seat) const { return seatLabels_[seat]; }
    std::wstring_view LookLabel(std::size_t seat) const { return lookLabels_[seat]; }

    static LONG Split(const RECT& area);
    void DrawPanel(HDC dc, RECT area, const std::wstring& status, std::wstring_view title,
                   std::wstring_view subtitle, bool menu, bool waiting, std::wstring_view detail = {},
                   std::wstring_view hint = L"판 또는 상대를 클릭해 시점 전환") const;

private:
    struct Defeat {
        lobby::PlayerId player;
        std::chrono::steady_clock::time_point ends;
    };

    std::optional<lobby::S2C_RoomState> room_;
    std::deque<Bubble> bubbles_;
    std::vector<Reaction> reactions_;
    std::deque<Defeat> defeats_;
    std::array<std::wstring, lobby::MaxRoomSeats> seatLabels_;
    std::array<std::wstring, lobby::MaxRoomSeats> lookLabels_;
    HFONT title_;
    HFONT text_;
};

class MainMenuScene final : public Scene {
public:
    void Update(float seconds) override;
    bool Animating() const override { return true; }
    bool Draw(RoomRenderer& renderer, const LobbyView& room) const override;
    void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const override;

private:
    float angle_ = 0.54f;
};

class LobbyScene final : public Scene {
public:
    explicit LobbyScene(const RoomCamera& entry);
    void Update(float seconds) override;
    bool Animating() const override { return angle_ != targetAngle_; }
    void ApplyRoomState(const lobby::S2C_RoomState& state) override;
    bool Draw(RoomRenderer& renderer, const LobbyView& room) const override;
    void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const override;

private:
    float angle_;
    float targetAngle_;
};
