#include "LobbyScene.h"
#include "HalliGalliScene.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr COLORREF Panel = RGB(29, 27, 26);
constexpr COLORREF Light = RGB(243, 237, 222);
constexpr COLORREF Muted = RGB(198, 185, 168);
constexpr COLORREF Gold = RGB(236, 190, 116);

HFONT MakeFont(int height, int weight)
{
    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"맑은 고딕");
}

void Fill(HDC dc, RECT rect, COLORREF color)
{
    const HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void Label(HDC dc, RECT rect, std::wstring_view value, COLORREF color, UINT alignment = DT_LEFT)
{
    SetTextColor(dc, color);
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &rect,
              DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | alignment);
}
}

std::wstring ToWide(std::string_view text)
{
    if (text.empty()) {
        return {};
    }
    const int inputSize = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), inputSize, nullptr, 0);
    if (length == 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), inputSize, result.data(), length);
    return result;
}

std::string ToUtf8(std::wstring_view text)
{
    if (text.empty()) {
        return {};
    }
    const int inputSize = static_cast<int>(text.size());
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), inputSize,
                                           nullptr, 0, nullptr, nullptr);
    if (length == 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), inputSize,
                        result.data(), length, nullptr, nullptr);
    return result;
}

LobbyView::LobbyView() : title_(MakeFont(30, FW_BOLD)), text_(MakeFont(17, FW_NORMAL)) {}

LobbyView::~LobbyView()
{
    DeleteObject(title_);
    DeleteObject(text_);
}

void LobbyView::SetState(lobby::S2C_RoomState room)
{
    for (std::size_t index = 0; index < room.seats.size(); ++index) {
        const auto& seat = room.seats[index];
        auto name = ToWide(seat.name);
        lookLabels_[index].clear();
        if (seat.id != 0) {
            if (room.playing) {
                name = std::to_wstring(index + 1) + L"번 " + name;
            }
            lookLabels_[index] = name + L" 보기";
            if (seat.id == room.host) name += L" · 방장";
            if (seat.id == room.self) name += L" · 나";
            if (!room.playing && room.game == lobby::Game::Rummikub && index >= lobby::PlaySeatLimit(room.game)) {
                name += L" · 관전";
            }
        }
        seatLabels_[index] = std::move(name);
    }
    std::erase_if(bubbles_, [&](const Bubble& bubble) {
        return std::none_of(room.seats.begin(), room.seats.end(),
                            [&](const auto& seat) { return seat.id == bubble.player; });
    });
    std::erase_if(defeats_, [&](const Defeat& defeat) {
        return !room.playing || std::none_of(room.seats.begin(), room.seats.end(),
            [&](const auto& seat) { return seat.id == defeat.player; });
    });
    std::erase_if(reactions_, [&](const Reaction& reaction) {
        return !room.playing || std::none_of(room.seats.begin(), room.seats.end(),
            [&](const auto& seat) { return seat.id == reaction.player; });
    });
    room_ = std::move(room);
}

void LobbyView::React(lobby::S2C_Emoji emoji)
{
    if (!room_ || !room_->playing || std::none_of(room_->seats.begin(), room_->seats.end(),
        [&](const auto& seat) { return seat.id == emoji.sender; })) return;
    const Reaction next{emoji.sender, emoji.id, Clock::now()};
    for (auto& reaction : reactions_) {
        if (reaction.player == emoji.sender) {
            reaction = next;
            return;
        }
    }
    reactions_.push_back(next);
}

void LobbyView::AddChat(const lobby::S2C_Chat& chat)
{
    using namespace std::chrono_literals;
    if (!room_) {
        return;
    }
    auto oldest = std::find_if(bubbles_.begin(), bubbles_.end(),
                                [&](const Bubble& bubble) { return bubble.player == chat.sender; });
    if (std::count_if(bubbles_.begin(), bubbles_.end(),
                      [&](const Bubble& bubble) { return bubble.player == chat.sender; }) >= 3) {
        bubbles_.erase(oldest);
    }
    bubbles_.push_back({chat.sender, ToWide(chat.text), std::chrono::steady_clock::now() + 5s});
}

void LobbyView::AddDefeat(lobby::PlayerId player)
{
    using namespace std::chrono_literals;
    if (!room_ || !room_->playing || std::none_of(room_->seats.begin(), room_->seats.end(),
            [player](const auto& seat) { return seat.id == player; })) {
        return;
    }
    std::erase_if(defeats_, [player](const Defeat& entry) { return entry.player == player; });
    defeats_.push_back({player, std::chrono::steady_clock::now() + 6s});
}

float LobbyView::DefeatOpacity(lobby::PlayerId player) const
{
    const auto entry = std::find_if(defeats_.begin(), defeats_.end(),
                                    [player](const Defeat& value) { return value.player == player; });
    if (entry == defeats_.end()) {
        return 0;
    }
    const float seconds = std::chrono::duration<float>(entry->ends - std::chrono::steady_clock::now()).count();
    return std::clamp(seconds, 0.0f, 1.0f);
}

bool LobbyView::DefeatFading(Clock::time_point now) const
{
    return std::any_of(defeats_.begin(), defeats_.end(), [now](const Defeat& defeat) {
        return defeat.ends > now && defeat.ends - now <= std::chrono::seconds(1);
    });
}

bool LobbyView::ExpireOverlays(Clock::time_point now)
{
    const auto removed = std::erase_if(reactions_, [now](const Reaction& reaction) {
        return now - reaction.started >= std::chrono::seconds(2);
    });
    const auto expired = removed + std::erase_if(bubbles_, [now](const Bubble& bubble) { return bubble.expires <= now; });
    return std::erase_if(defeats_, [now](const Defeat& entry) { return entry.ends <= now; }) + expired != 0;
}

std::optional<LobbyView::Clock::time_point> LobbyView::NextOverlayChange(Clock::time_point now) const
{
    auto next = Clock::time_point::max();
    for (const auto& bubble : bubbles_) next = std::min(next, bubble.expires);
    for (const auto& defeat : defeats_) {
        const auto fade = defeat.ends - std::chrono::seconds(1);
        next = std::min(next, fade > now ? fade : defeat.ends);
    }
    return next == Clock::time_point::max() ? std::nullopt : std::optional{next};
}

void LobbyView::Reset()
{
    room_.reset();
    reactions_.clear();
    wheel = {};
    bubbles_.clear();
    defeats_.clear();
}

LONG LobbyView::Split(const RECT& area)
{
    const LONG width = area.right - area.left;
    return area.right - std::clamp(width / 3, 305L, 390L);
}

void LobbyView::DrawPanel(HDC dc, RECT area, const std::wstring& status, std::wstring_view title,
                          std::wstring_view subtitle, bool menu, bool waiting, std::wstring_view detail,
                          std::wstring_view hint) const
{
    const LONG split = Split(area);
    const LONG left = split + 26;
    const LONG right = area.right - 26;
    Fill(dc, {split, 0, area.right, area.bottom}, Panel);
    Fill(dc, {split, 0, split + 1, area.bottom}, RGB(83, 66, 51));
    SetBkMode(dc, TRANSPARENT);
    const auto oldFont = SelectObject(dc, title_);

    Label(dc, {left, 27, right, 69}, title, Light);
    SelectObject(dc, text_);
    if (!menu && room_) {
        const auto seated = std::count_if(room_->seats.begin(), room_->seats.end(),
                                           [](const auto& seat) { return seat.id != 0; });
        const auto roomInfo = L"방 코드  " + std::to_wstring(room_->code) + L"     |     " +
                              std::to_wstring(seated) + L" / " + std::to_wstring(room_->capacity);
        Label(dc, {left, 83, right, 115}, roomInfo, Gold);
        Label(dc, {left, 115, right, 143}, subtitle, waiting ? Light : Gold);
        if (waiting) {
            Label(dc, {left, 146, right, 170}, detail, Muted);
            Label(dc, {left, 241, right, 266}, L"채팅", Light);
        } else {
            Label(dc, {left, 149, right, 177}, detail, Light);
            Label(dc, {left, 181, right, 209}, hint, Muted);
            Label(dc, {left, 241, right, 266}, L"채팅", Light);
        }
    }
    RECT statusArea{left, area.bottom - 53, right, area.bottom - 8};
    SetTextColor(dc, Gold);
    DrawTextW(dc, status.c_str(), static_cast<int>(status.size()), &statusArea, DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

namespace {
RoomCamera OrbitCamera(float angle)
{
    return {{4.22f * std::sin(angle), 2.12f, 4.22f * std::cos(angle)}, {0, 1.12f, 0}};
}
}

void MainMenuScene::Update(float seconds)
{
    angle_ = std::remainder(angle_ + seconds * 0.21f, DirectX::XM_2PI);
}

bool MainMenuScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    return DrawWorld(renderer, room, OrbitCamera(angle_));
}

void MainMenuScene::DrawPanel(HDC, RECT, const LobbyView&, const std::wstring&) const {}

LobbyScene::LobbyScene(const RoomCamera& entry) : angle_(std::atan2(entry.eye.x, entry.eye.z)), targetAngle_(angle_) {}

void LobbyScene::ApplyRoomState(const lobby::S2C_RoomState& state)
{
    for (std::size_t seat = 0; seat < state.capacity; ++seat) {
        if (state.seats[seat].id == state.self) {
            targetAngle_ = std::remainder(DirectX::XM_PI + RoomSeatFacing(seat, state.capacity) - 0.66f,
                                         DirectX::XM_2PI);
            return;
        }
    }
}

void LobbyScene::Update(float seconds)
{
    if (!Animating()) return;
    const float distance = std::remainder(targetAngle_ - angle_, DirectX::XM_2PI);
    angle_ = std::abs(distance) < 0.002f ? targetAngle_ :
        std::remainder(angle_ + distance * (1 - std::exp(-seconds * 3.8f)), DirectX::XM_2PI);
}

bool LobbyScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    const auto* state = room.Room();
    if (state && state->game == lobby::Game::HalliGalli) {
        return DrawWorld(renderer, room, OrbitCamera(angle_), state->game, true, {HalliGalliTable()});
    }
    return DrawWorld(renderer, room, OrbitCamera(angle_), state ? std::optional{state->game} : std::nullopt, true);
}

void LobbyScene::DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const
{
    const auto* state = room.Room();
    const bool ready = state && lobby::HasEnoughPlayers(state->game, state->seats);
    if (state && state->game == lobby::Game::HalliGalli) {
        room.DrawPanel(dc, area, status, L"할리갈리 대기실",
                       ready ? L"게임을 시작할 수 있습니다" : L"2명부터 시작할 수 있습니다",
                       false, true, L"입장자 전원 플레이 · 카드 소진 시 탈락", L"");
        return;
    }
    if (state && state->game == lobby::Game::Rummikub) {
        const auto players = std::min<std::size_t>(state->capacity, lobby::PlaySeatLimit(state->game));
        const auto spectators = state->capacity - players;
        auto detail = L"플레이 최대 " + std::to_wstring(players) + L"명";
        if (spectators) detail += L" · 관전 " + std::to_wstring(spectators) + L"석";
        room.DrawPanel(dc, area, status, L"루미큐브 대기실",
                       ready ? L"게임을 시작할 수 있습니다" : L"플레이어 2명부터 시작", false, true, detail, L"");
        return;
    }
    const bool chess = state && state->game == lobby::Game::Chess;
    const bool uno = state && state->game == lobby::Game::Uno;
    room.DrawPanel(dc, area, status, uno ? L"우노 대기실" : chess ? L"체스 대기실" : L"오목 대기실",
                   ready ? L"게임을 시작할 수 있습니다" : L"플레이어 입장 대기 중",
                   false, true, uno ? L"2~6인 · 입장한 모든 사람이 플레이" :
                       state && state->capacity > lobby::DuelSeats ? L"플레이 2석 · 나머지 관전석" :
                       (chess ? L"백 선공 · 방장 백" : L"흑 선공 · 방장 흑"), L"");
}
