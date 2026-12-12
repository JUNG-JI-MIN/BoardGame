#include "RoomSetupScene.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>
#include <windowsx.h>

namespace {
constexpr LONG Width = 824;
constexpr LONG Height = 467;
constexpr wchar_t ClassName[] = L"BoardGameRoomSetup";
constexpr std::array Modes{lobby::Game::Omok, lobby::Game::Chess, lobby::Game::Uno, lobby::Game::HalliGalli, lobby::Game::Rummikub};
constexpr std::array ModeNames{L"오목", L"체스", L"프리즘 릴레이", L"할리갈리", L"숫자 공방"};
constexpr std::array Rules{lobby::NoDoubleThree, lobby::NoDoubleFour, lobby::NoOverline};
constexpr std::array RuleNames{L"흑 삼삼", L"흑 사사", L"흑 장목"};
constexpr COLORREF Canvas = RGB(25, 23, 23);
constexpr COLORREF Text = RGB(248, 233, 213);
constexpr COLORREF Muted = RGB(182, 158, 140);
constexpr COLORREF Gold = RGB(234, 176, 112);
constexpr RECT CloseButton{Width - 293, 410, Width - 179, 445};
constexpr RECT ApplyButton{Width - 166, 410, Width - 28, 445};

RECT ModeTile(int index)
{
    constexpr LONG margin = 28, gap = 8;
    constexpr auto modeCount = static_cast<LONG>(Modes.size());
    constexpr LONG tileWidth = (Width - 2 * margin - (modeCount - 1) * gap) / modeCount;
    const LONG left = margin + (tileWidth + gap) * index;
    return {left, 90, left + tileWidth, 234};
}
RECT SeatTile(int index) { return {28 + 75 * index, 273, 94 + 75 * index, 305}; }
RECT RuleTile(int index) { return {28 + 102 * index, 352, 120 + 102 * index, 384}; }

void Fill(HDC dc, RECT area, COLORREF color)
{
    const auto brush = CreateSolidBrush(color);
    FillRect(dc, &area, brush);
    DeleteObject(brush);
}

void Round(HDC dc, RECT area, COLORREF color, COLORREF border, int radius = 12)
{
    const auto brush = CreateSolidBrush(color);
    const auto pen = CreatePen(PS_SOLID, 1, border);
    const auto oldBrush = SelectObject(dc, brush);
    const auto oldPen = SelectObject(dc, pen);
    RoundRect(dc, area.left, area.top, area.right, area.bottom, radius, radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

void Label(HDC dc, RECT area, std::wstring_view label, COLORREF color, UINT align = DT_LEFT)
{
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, label.data(), static_cast<int>(label.size()), &area,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | align);
}

COLORREF Tint(COLORREF color, bool active)
{
    if (active) return color;
    const auto shade = [](BYTE c) { return static_cast<int>(c) * 58 / 100; };
    return RGB(shade(GetRValue(color)), shade(GetGValue(color)), shade(GetBValue(color)));
}

void DrawBoard(HDC dc, RECT tile, int index, bool active)
{
    const int saved = SaveDC(dc);
    if (!saved) return;
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowExtEx(dc, 107, 105, nullptr);
    SetViewportExtEx(dc, 73, 67, nullptr);
    SetViewportOrgEx(dc, (tile.left + tile.right - 73) / 2, tile.top + 10, nullptr);
    constexpr LONG x = 0, y = 0;
    Round(dc, {x, y, x + 107, y + 105}, Tint(RGB(116, 74, 46), active),
          Tint(RGB(219, 161, 96), active));
    if (Modes[index] == lobby::Game::Uno) {
        Round(dc, {x + 12, y + 9, x + 64, y + 83}, Tint(RGB(62, 155, 131), active), Tint(Gold, active));
        Round(dc, {x + 42, y + 20, x + 94, y + 94}, Tint(RGB(209, 102, 81), active), Tint(Gold, active));
        Label(dc, {x + 42, y + 20, x + 94, y + 94}, L"◇", Tint(RGB(255, 235, 192), active), DT_CENTER);
    } else if (Modes[index] == lobby::Game::HalliGalli) {
        Round(dc, {x + 14, y + 19, x + 58, y + 82}, Tint(RGB(253, 231, 188), active),
              Tint(RGB(252, 206, 140), active));
        Round(dc, {x + 50, y + 27, x + 94, y + 90}, Tint(RGB(250, 237, 201), active),
              Tint(RGB(252, 206, 140), active));
        Round(dc, {x + 23, y + 38, x + 47, y + 62}, Tint(RGB(222, 94, 76), active),
              Tint(RGB(175, 73, 54), active), 24);
        Round(dc, {x + 60, y + 51, x + 84, y + 75}, Tint(RGB(143, 159, 83), active),
              Tint(RGB(98, 120, 61), active), 24);
    } else if (Modes[index] == lobby::Game::Chess) {
        for (int rank = 0; rank < 8; ++rank) {
            for (int file = 0; file < 8; ++file) {
                const LONG left = x + 10 + file * 11;
                const LONG top = y + 9 + rank * 11;
                const COLORREF color = ((rank + file) % 2 == 0) ? RGB(223, 183, 126) : RGB(86, 54, 44);
                Fill(dc, {left, top, left + 11, top + 11}, Tint(color, active));
            }
        }
        Label(dc, {x + 28, y + 22, x + 81, y + 81}, L"♞", Tint(RGB(247, 219, 174), active), DT_CENTER);
    } else if (Modes[index] == lobby::Game::Rummikub) {
        Fill(dc, {x + 8, y + 8, x + 99, y + 97}, Tint(RGB(31, 77, 71), active));
        constexpr std::array numbers{L"9", L"10", L"11"};
        for (LONG number = 0; number < static_cast<LONG>(numbers.size()); ++number) {
            const auto left = x + 13 + 28 * number;
            const RECT piece{left, y + 34, left + 25, y + 71};
            Round(dc, piece, Tint(RGB(250, 234, 196), active), Tint(RGB(169, 138, 91), active), 6);
            Label(dc, piece, numbers[number], Tint(RGB(31, 67, 138), active), DT_CENTER);
        }
    } else {
        Fill(dc, {x + 8, y + 8, x + 99, y + 97}, Tint(RGB(210, 152, 84), active));
        const auto pen = CreatePen(PS_SOLID, 1, Tint(RGB(87, 59, 37), active));
        const auto previous = SelectObject(dc, pen);
        for (int i = 0; i < 9; ++i) {
            MoveToEx(dc, x + 14, y + 13 + 10 * i, nullptr);
            LineTo(dc, x + 94, y + 13 + 10 * i);
            MoveToEx(dc, x + 14 + 10 * i, y + 13, nullptr);
            LineTo(dc, x + 14 + 10 * i, y + 93);
        }
        SelectObject(dc, previous);
        DeleteObject(pen);
        Round(dc, {x + 46, y + 45, x + 62, y + 61}, Tint(RGB(38, 33, 29), active),
              Tint(RGB(57, 46, 35), active), 16);
        Round(dc, {x + 56, y + 55, x + 72, y + 71}, Tint(RGB(248, 228, 198), active),
              Tint(RGB(225, 199, 159), active), 16);
    }
    RestoreDC(dc, saved);
}

struct SetupWindow {
    lobby::RoomSettings settings;
    std::size_t occupants;
    bool editing;
    HWND window = nullptr;
    std::optional<lobby::RoomSettings> accepted;
    bool done = false;
    int wheel = 0;
    HFONT regular = nullptr;
    HFONT heading = nullptr;

    ~SetupWindow()
    {
        if (regular) DeleteObject(regular);
        if (heading) DeleteObject(heading);
    }

    void Step(int direction)
    {
        const int item = static_cast<int>(std::find(Modes.begin(), Modes.end(), settings.game) - Modes.begin());
        const auto count = static_cast<int>(Modes.size());
        settings.game = Modes[(item + direction + count) % count];
    }

    void Close(bool apply)
    {
        if (apply) accepted = settings;
        DestroyWindow(window);
    }

    void Click(POINT point)
    {
        if (PtInRect(&ApplyButton, point)) { Close(true); return; }
        if (PtInRect(&CloseButton, point)) { Close(false); return; }
        for (int index = 0; index < static_cast<int>(Modes.size()); ++index) {
            const auto tile = ModeTile(index);
            if (PtInRect(&tile, point)) settings.game = Modes[index];
        }
        for (int count = lobby::DuelSeats; count <= lobby::MaxRoomSeats; ++count) {
            const auto tile = SeatTile(count - lobby::DuelSeats);
            if (PtInRect(&tile, point) && static_cast<std::size_t>(count) >= occupants) {
                settings.capacity = static_cast<std::uint8_t>(count);
            }
        }
        if (settings.game == lobby::Game::Omok) {
            for (int index = 0; index < static_cast<int>(Rules.size()); ++index) {
                const auto tile = RuleTile(index);
                if (PtInRect(&tile, point)) settings.rules ^= Rules[index];
            }
        }
    }

    void Draw(HDC dc)
    {
        Fill(dc, {0, 0, Width, Height}, Canvas);
        const auto oldFont = SelectObject(dc, heading);
        Label(dc, {28, 20, Width - 28, 55}, editing ? L"방 설정" : L"새 보드게임 방", Text);
        SelectObject(dc, regular);
        Label(dc, {28, 60, 602, 83}, L"게임 종류", Muted);
        Label(dc, {350, 60, Width - 28, 83}, L"← → 또는 마우스 휠", Muted, DT_RIGHT);
        for (int index = 0; index < static_cast<int>(Modes.size()); ++index) {
            const auto tile = ModeTile(index);
            const bool active = Modes[index] == settings.game;
            Round(dc, tile, active ? RGB(62, 42, 34) : RGB(36, 32, 31), active ? Gold : RGB(72, 60, 54), 16);
            DrawBoard(dc, tile, index, active);
            Label(dc, {tile.left, tile.top + 79, tile.right, tile.top + 103},
                  ModeNames[index], active ? Text : Muted, DT_CENTER);
            const auto limit = lobby::PlaySeatLimit(Modes[index]);
            const auto players = limit == lobby::DuelSeats ? L"플레이 2인" : L"플레이 2~" + std::to_wstring(limit) + L"인";
            Label(dc, {tile.left, tile.top + 103, tile.right, tile.bottom - 5},
                  players, active ? Gold : Muted, DT_CENTER);
        }
        Label(dc, {28, 244, 602, 267}, L"방 정원", Text);
        for (int count = lobby::DuelSeats; count <= lobby::MaxRoomSeats; ++count) {
            const auto tile = SeatTile(count - lobby::DuelSeats);
            const bool active = count == settings.capacity;
            Round(dc, tile, active ? RGB(221, 160, 100) : RGB(48, 38, 33),
                  active ? Gold : RGB(89, 70, 56));
            const COLORREF color = active ? Canvas : static_cast<std::size_t>(count) < occupants ? RGB(107, 90, 81) : Text;
            Label(dc, tile, std::to_wstring(count) + L"명", color, DT_CENTER);
        }
        const auto players = std::min<std::size_t>(settings.capacity, lobby::PlaySeatLimit(settings.game));
        const auto spectators = settings.capacity - players;
        auto seats = players == lobby::DuelSeats ? L"플레이 2명" : L"플레이 2~" + std::to_wstring(players) + L"명";
        if (spectators) seats += L" · 관전 " + std::to_wstring(spectators) + L"석";
        Label(dc, {28, 312, 602, 338}, seats, Muted);
        if (settings.game == lobby::Game::Omok) {
            for (int index = 0; index < static_cast<int>(Rules.size()); ++index) {
                const auto area = RuleTile(index);
                const bool on = (settings.rules & Rules[index]) != 0;
                Round(dc, area, on ? RGB(91, 60, 38) : RGB(44, 36, 33), RGB(102, 74, 54));
                Label(dc, area, std::wstring(RuleNames[index]) + (on ? L" 금지" : L" 허용"), on ? Text : Muted, DT_CENTER);
            }
        } else if (settings.game == lobby::Game::Uno) {
            Label(dc, {28, 345, 602, 370}, L"같은 색·숫자 또는 와일드를 내고, 먼저 패를 비우면 승리합니다.", Text);
            Label(dc, {28, 371, 602, 394}, L"도약 · 다음 자리 건너뛰기      반전 · 진행 방향 바꾸기", Muted);
        }
        Round(dc, CloseButton, RGB(48, 38, 34), RGB(104, 78, 60));
        Round(dc, ApplyButton, Gold, Gold);
        Label(dc, CloseButton, L"취소", Text, DT_CENTER);
        Label(dc, ApplyButton, editing ? L"적용" : L"방 만들기", Canvas, DT_CENTER);
        SelectObject(dc, oldFont);
    }

    static LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_NCCREATE) {
            auto* self = static_cast<SetupWindow*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
            self->window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<SetupWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) return DefWindowProcW(window, message, wParam, lParam);
        switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(window, &paint);
            self->Draw(dc);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEWHEEL:
            self->wheel += GET_WHEEL_DELTA_WPARAM(wParam);
            while (std::abs(self->wheel) >= WHEEL_DELTA) {
                const int direction = self->wheel > 0 ? -1 : 1;
                self->Step(direction);
                self->wheel += direction * WHEEL_DELTA;
            }
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_LBUTTONUP:
            self->Click({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            if (!self->done) InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) { self->Close(false); return 0; }
            if (wParam == VK_RETURN) { self->Close(true); return 0; }
            if (wParam == VK_LEFT || wParam == VK_RIGHT) {
                self->Step(wParam == VK_LEFT ? -1 : 1);
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        case WM_CLOSE: self->Close(false); return 0;
        case WM_DESTROY: self->done = true; return 0;
        default: return DefWindowProcW(window, message, wParam, lParam);
        }
    }
};
}

std::optional<lobby::RoomSettings> RoomSetupScene::Show(HWND owner, lobby::RoomSettings current,
                                                       std::size_t occupants, bool editing)
{
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = SetupWindow::Proc;
    wc.lpszClassName = ClassName;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return std::nullopt;

    SetupWindow setup{current, occupants, editing};
    setup.regular = CreateFontW(-15, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"맑은 고딕");
    setup.heading = CreateFontW(-27, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"맑은 고딕");
    constexpr DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP;
    RECT size{0, 0, Width, Height};
    AdjustWindowRectEx(&size, style, FALSE, WS_EX_DLGMODALFRAME);
    const int width = size.right - size.left;
    const int height = size.bottom - size.top;
    RECT parent{};
    GetWindowRect(owner, &parent);
    const auto window = CreateWindowExW(WS_EX_DLGMODALFRAME, ClassName, editing ? L"방 설정" : L"방 만들기",
        style, (parent.left + parent.right - width) / 2, (parent.top + parent.bottom - height) / 2,
        width, height, owner, nullptr, instance, &setup);
    if (!window) return std::nullopt;

    const HWND previousFocus = GetFocus();
    EnableWindow(owner, FALSE);
    ShowWindow(window, SW_SHOW);
    SetFocus(window);
    while (!setup.done) {
        MSG message{};
        const auto result = GetMessageW(&message, nullptr, 0, 0);
        if (result <= 0) {
            if (result == 0) PostQuitMessage(static_cast<int>(message.wParam));
            setup.Close(false);
            break;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (IsWindow(owner)) {
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
        if (IsWindow(previousFocus)) SetFocus(previousFocus);
    }
    return setup.accepted;
}
