#include "ClientNetwork.h"
#include "ClientOptions.h"
#include "ChessScene.h"
#include "UnoScene.h"
#include "HalliGalliScene.h"
#include "LobbyScene.h"
#include "LobbyServer.h"
#include "OmokScene.h"
#include "RummikubScene.h"
#include "RoomSetupScene.h"
#include "RoomRenderer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <exception>
#include <format>
#include <memory>
#include <optional>
#include <utility>
#include <windowsx.h>

namespace {
enum ControlId : int {
    CreateRoom = 101, JoinRoom, Settings, Exit,
    ChatHistory, ChatInput, SendChat, LeaveRoom, RoomSettings, StartGame,
    PromoteQueen, PromoteRook, PromoteBishop, PromoteKnight, FieldOverview
};
constexpr UINT_PTR CloseTimer = 1;
constexpr std::size_t ChatHistoryLimit = 120;
constexpr UINT ViewportInput = WM_APP + 2;
constexpr UINT ViewportPaint = WM_APP + 3;
constexpr wchar_t ViewportClass[] = L"BoardGameRoomViewport";

LRESULT CALLBACK ViewportProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
        TrackMouseEvent(&tracking);
        break;
    }
    }
    switch (message) {
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_KILLFOCUS:
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        SendMessageW(GetParent(window), ViewportInput, message, lParam);
        return 0;
    }
    if (message == WM_ERASEBKGND) {
        return 1;
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        wchar_t error[512]{};
        const bool failed = GetWindowTextW(window, error, ARRAYSIZE(error)) > 0;
        if (failed) {
            RECT area{};
            GetClientRect(window, &area);
            FillRect(dc, &area, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            InflateRect(&area, -22, -22);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(238, 195, 132));
            SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
            DrawTextW(dc, error, -1, &area, DT_WORDBREAK | DT_NOPREFIX);
        }
        EndPaint(window, &paint);
        if (!failed) SendMessageW(GetParent(window), ViewportPaint, 0, 0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

std::wstring_view Trim(std::wstring_view value)
{
    const auto start = value.find_first_not_of(L" \t");
    if (start == std::wstring_view::npos) {
        return {};
    }
    return value.substr(start, value.find_last_not_of(L" \t") - start + 1);
}

std::wstring GetInput(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    std::wstring value(static_cast<std::size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(control, value.data(), length + 1);
    value.resize(static_cast<std::size_t>(copied));
    return value;
}

std::wstring_view ErrorText(lobby::Error code)
{
    using enum lobby::Error;
    switch (code) {
    case InvalidPacket: return L"서버가 요청을 해석하지 못했습니다.";
    case InvalidName: return L"닉네임을 확인해 주세요.";
    case AlreadyInRoom: return L"이미 대기실에 들어와 있습니다.";
    case RoomNotFound: return L"해당 코드의 방이 없습니다.";
    case RoomFull: return L"방 정원이 가득 찼습니다.";
    case NotInRoom: return L"참가 중인 방이 없습니다.";
    case InvalidChat: return L"채팅 내용을 확인해 주세요.";
    case HostOnly: return L"방장만 할 수 있습니다.";
    case NeedTwoPlayers: return L"플레이어가 2명 이상이어야 시작할 수 있습니다.";
    case GameInProgress: return L"이미 게임이 진행 중입니다.";
    case GameNotPlaying: return L"진행 중인 게임이 없습니다.";
    case WrongTurn: return L"다른 플레이어의 차례입니다.";
    case Occupied: return L"이미 돌이 놓인 자리입니다.";
    case DoubleThree: return L"흑의 삼삼 금수입니다.";
    case DoubleFour: return L"흑의 사사 금수입니다.";
    case Overline: return L"흑의 장목 금수입니다.";
    case IllegalChessMove: return L"그 칸으로 이동할 수 없습니다.";
    case CapacityBelowOccupancy: return L"이미 입장한 인원보다 정원을 줄일 수 없습니다.";
    case SpectatorCannotMove: return L"관전석은 수를 둘 수 없습니다.";
    case IllegalUnoAction: return L"지금은 그 행동을 할 수 없습니다. 카드나 대상 선택을 확인해 주세요.";
    case StaleUnoTurn: return L"차례가 갱신되었습니다. 다시 선택해 주세요.";
    case RummikubLayout: return L"조합이 잘못됐거나 타일이 누락되었습니다. 배치를 되돌렸습니다.";
    case RummikubOpening: return L"첫 등록은 내 받침대 타일로만 30점 이상입니다. 배치를 되돌렸습니다.";
    case RummikubOwnTile: return L"받침대에서 타일을 한 장 이상 내야 합니다. 배치를 되돌렸습니다.";
    case RummikubStale: return L"경기 상태가 갱신되었습니다. 다시 선택해 주세요.";
    }
    return L"서버 오류가 발생했습니다.";
}

class ClientWindow final {
public:
    static LRESULT CALLBACK WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        auto* self = reinterpret_cast<ClientWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            self = static_cast<ClientWindow*>(create->lpCreateParams);
            self->window_ = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return self ? self->HandleMessage(message, wParam, lParam)
                    : DefWindowProcW(window, message, wParam, lParam);
    }

    ~ClientWindow()
    {
        if (fieldBrush_) {
            DeleteObject(fieldBrush_);
        }
    }

    bool HandleKeyboard(const MSG& message)
    {
        if (room_.settings.open) {
            if (message.message != WM_KEYDOWN) return false;
            if (room_.settings.Captured() && message.wParam == VK_ESCAPE) {
                room_.settings.CancelDrag();
                if (GetCapture() == viewport_) ReleaseCapture();
                frameDirty_ = true;
                return true;
            }
            if (message.wParam == VK_ESCAPE || message.wParam == VK_RETURN) {
                if (!(message.lParam & (1L << 30)))
                    SettingsAction(room_.settings.Back(message.wParam == VK_RETURN));
                return true;
            }
            if (room_.settings.joining) {
                if (message.wParam == VK_TAB && !busy_) {
                    SetFocus(message.hwnd == joinIp_ ? joinCode_ : joinIp_);
                    return true;
                }
                return message.hwnd != joinIp_ && message.hwnd != joinCode_;
            }
            return message.hwnd != nickname_;
        }
        if (room_.wheel.active) {
            if (message.message == WM_KEYUP && message.wParam == 'E') {
                FinishWheel(message.hwnd == viewport_);
                return true;
            }
            if (message.message == WM_KEYDOWN) {
                if (message.wParam == VK_ESCAPE) FinishWheel(false);
                return true;
            }
        }
        if (message.message != WM_KEYDOWN) return false;
        if (message.hwnd == Control(ChatInput) && message.wParam == VK_RETURN) {
            SendMessageToRoom();
            return true;
        }

        const auto* state = room_.Room();
        const bool repeat = (message.lParam & (1L << 30)) != 0;
        if (message.hwnd != viewport_ || !state || !state->playing || busy_ || pendingScene_ || repeat) return false;
        const auto& slots = options_.Emojis();
        if (message.wParam == 'E' && !scene_->CapturesPointer() &&
            std::any_of(slots.begin(), slots.end(), [](auto id) { return id != 0; })) {
            RECT area{};
            POINT cursor{};
            GetClientRect(viewport_, &area);
            if (!GetCursorPos(&cursor) || !ScreenToClient(viewport_, &cursor) || !PtInRect(&area, cursor)) return true;
            SetCapture(viewport_);
            if (GetCapture() == viewport_) {
                room_.wheel.Open(cursor, static_cast<float>(area.right), static_cast<float>(area.bottom), slots);
                frameDirty_ = true;
            }
            return true;
        }
        const auto overview = scene_->FieldOverview();
        const auto request = scene_->KeyDown(message.wParam);
        const bool overviewChanged = scene_->FieldOverview() != overview;
        if (request) SendSceneRequest(*request);
        if (overviewChanged) {
            UpdateControls();
            InvalidateRect(window_, nullptr, FALSE);
        }
        if (request || overviewChanged) frameDirty_ = true;
        return request.has_value() || overviewChanged;
    }

    DWORD RenderFrame()
    {
        if (!renderer_ || IsIconic(window_)) {
            lastFrame_.reset();
            return INFINITE;
        }
        const auto now = std::chrono::steady_clock::now();
        frameDirty_ |= room_.ExpireOverlays(now);
        const auto sceneRedraw = scene_->NextRedraw();
        frameDirty_ |= sceneRedraw && *sceneRedraw <= now;
        if (!frameDirty_ && !room_.wheel.active && room_.Reactions().empty() && !scene_->Animating() && !room_.DefeatFading(now)) {
            lastFrame_.reset();
            auto next = room_.NextOverlayChange(now);
            if (sceneRedraw && (!next || *sceneRedraw < *next)) next = sceneRedraw;
            if (!next) return INFINITE;
            return static_cast<DWORD>(std::chrono::ceil<std::chrono::milliseconds>(*next - now).count());
        }
        try {
            const float delta = lastFrame_ ? std::min(std::chrono::duration<float>(now - *lastFrame_).count(), 0.05f) : 0;
            lastFrame_ = now;
            scene_->Update(delta);
            if (scene_->TakePanelRefresh()) InvalidateRect(window_, nullptr, FALSE);
            frameDirty_ = !scene_->Draw(*renderer_, room_);
            return frameDirty_ ? 100 : 0;
        } catch (const std::exception& error) {
            ShowRenderError(error);
            return INFINITE;
        }
    }

private:
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message) {
        case WM_CREATE: return CreateControls() ? 0 : -1;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize = {920, 630};
            return 0;
        }
        case WM_SIZE:
            FinishWheel(false);
            frameDirty_ = true;
            if (wParam != SIZE_MINIMIZED) {
                LayoutControls();
                InvalidateRect(window_, nullptr, FALSE);
            }
            return 0;
        case WM_SETFOCUS: {
            const auto* state = room_.Room();
            const HWND target = room_.settings.open || (state && state->playing) ? viewport_ : Control(state ? ChatInput : CreateRoom);
            if (target && !busy_) SetFocus(target);
            return 0;
        }
        case WM_COMMAND:
            if (lParam != 0 && HIWORD(wParam) == BN_CLICKED) {
                HandleButton(LOWORD(wParam));
            }
            return 0;
        case ClientNetwork::MessageReady:
            HandleNetwork();
            if (GetCapture() == viewport_ && !room_.settings.Captured() && !room_.wheel.active && !scene_->CapturesPointer()) ReleaseCapture();
            frameDirty_ = true;
            return 0;
        case ViewportPaint:
            frameDirty_ = true;
            return 0;
        case ViewportInput:
            HandleViewport(static_cast<UINT>(wParam), lParam);
            return 0;
        case WM_TIMER:
            if (wParam == CloseTimer && closing_) {
                DestroyWindow(window_);
            }
            return 0;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            const auto dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, RGB(244, 239, 229));
            SetBkColor(dc, RGB(48, 42, 38));
            return reinterpret_cast<LRESULT>(fieldBrush_);
        }
        case WM_CTLCOLORSTATIC:
            if (reinterpret_cast<HWND>(lParam) == menuStatus_) {
                const auto dc = reinterpret_cast<HDC>(wParam);
                SetTextColor(dc, RGB(255, 228, 191));
                SetBkColor(dc, RGB(48, 42, 38));
                return reinterpret_cast<LRESULT>(fieldBrush_);
            }
            return DefWindowProcW(window_, message, wParam, lParam);
        case WM_DRAWITEM:
            DrawButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
            return TRUE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(window_, &paint);
            RECT area{};
            GetClientRect(window_, &area);
            scene_->DrawPanel(dc, area, room_, status_);
            EndPaint(window_, &paint);
            return 0;
        }
        case WM_CLOSE:
            if (hostedServer_ && room_.Room()) {
                if (closing_) {
                    return 0;
                }
                if (busy_ || RequestLeave()) {
                    closing_ = SetTimer(window_, CloseTimer, 1000, nullptr) != 0;
                    if (closing_) return 0;
                }
            }
            DestroyWindow(window_);
            return 0;
        case WM_DESTROY:
            KillTimer(window_, CloseTimer);
            renderer_.reset();
            network_.Close();
            hostedServer_.reset();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window_, message, wParam, lParam);
        }
    }

    HWND Control(ControlId id) const { return controls_[id - CreateRoom]; }

    void DrawButton(const DRAWITEMSTRUCT& item) const
    {
        const bool menu = !room_.Room() && item.CtlID >= CreateRoom && item.CtlID <= Exit;
        const bool primary = item.CtlID == SendChat || item.CtlID == StartGame;
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        const COLORREF color = disabled ? RGB(50, 44, 39)
            : primary ? (pressed ? RGB(173, 118, 65) : RGB(218, 163, 101))
                      : (pressed ? RGB(82, 63, 47) : RGB(61, 49, 40));
        RECT bounds = item.rcItem;
        if (menu) {
            FillRect(item.hDC, &bounds, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            InflateRect(&bounds, -3, -3);
        }
        const HBRUSH fill = CreateSolidBrush(menu ? (disabled ? RGB(174, 170, 161)
            : pressed ? RGB(209, 193, 168) : RGB(248, 244, 235)) : color);
        FillRect(item.hDC, &bounds, fill);
        DeleteObject(fill);
        const auto oldFont = SelectObject(item.hDC, GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, menu ? RGB(37, 28, 21) : disabled ? RGB(150, 133, 116)
                                      : primary ? RGB(39, 29, 22) : RGB(244, 226, 204));
        const auto text = GetInput(item.hwndItem);
        DrawTextW(item.hDC, text.c_str(), static_cast<int>(text.size()), &bounds,
                  DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        if (item.itemState & ODS_FOCUS) {
            InflateRect(&bounds, -4, -4);
            DrawFocusRect(item.hDC, &bounds);
        }
        SelectObject(item.hDC, oldFont);
    }

    void AddControl(ControlId id, const wchar_t* kind, const wchar_t* text, DWORD style = 0,
                    DWORD exStyle = 0)
    {
        auto& control = controls_[id - CreateRoom];
        control = CreateWindowExW(exStyle, kind, text, WS_CHILD | WS_CLIPSIBLINGS | WS_TABSTOP | style, 0, 0, 0, 0,
                                   window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                   GetModuleHandleW(nullptr), nullptr);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    }

    bool CreateControls()
    {
        fieldBrush_ = CreateSolidBrush(RGB(48, 42, 38));
        viewport_ = CreateWindowExW(0, ViewportClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            0, 0, 1, 1, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
        nickname_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_CLIPSIBLINGS | ES_AUTOHSCROLL,
            0, 0, 1, 1, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(nickname_, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        SendMessageW(nickname_, EM_SETLIMITTEXT, lobby::MaxNameBytes, 0);
        const auto makeJoinEdit = [&](DWORD style, int limit) {
            const HWND edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_CLIPSIBLINGS | ES_AUTOHSCROLL | style,
                0, 0, 1, 1, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), FALSE);
            SendMessageW(edit, EM_SETLIMITTEXT, limit, 0);
            return edit;
        };
        joinIp_ = makeJoinEdit(0, INET_ADDRSTRLEN - 1);
        joinCode_ = makeJoinEdit(ES_NUMBER, 6);
        AddControl(CreateRoom, L"BUTTON", L"새 게임", BS_OWNERDRAW);
        AddControl(JoinRoom, L"BUTTON", L"참가하기", BS_OWNERDRAW);
        AddControl(Settings, L"BUTTON", L"설정", BS_OWNERDRAW);
        AddControl(Exit, L"BUTTON", L"나가기", BS_OWNERDRAW);
        menuStatus_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_CLIPSIBLINGS | SS_CENTER,
            0, 0, 0, 0, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(menuStatus_, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        AddControl(ChatHistory, L"LISTBOX", L"",
                   WS_VSCROLL | WS_HSCROLL | LBS_NOINTEGRALHEIGHT | LBS_NOSEL, WS_EX_CLIENTEDGE);
        AddControl(ChatInput, L"EDIT", L"", ES_AUTOHSCROLL, WS_EX_CLIENTEDGE);
        AddControl(SendChat, L"BUTTON", L"보내기", BS_OWNERDRAW);
        AddControl(LeaveRoom, L"BUTTON", L"방 나가기", BS_OWNERDRAW);
        AddControl(RoomSettings, L"BUTTON", L"방 설정", BS_OWNERDRAW);
        AddControl(StartGame, L"BUTTON", L"게임 시작", BS_OWNERDRAW);
        AddControl(PromoteQueen, L"BUTTON", L"퀸", BS_OWNERDRAW);
        AddControl(PromoteRook, L"BUTTON", L"룩", BS_OWNERDRAW);
        AddControl(PromoteBishop, L"BUTTON", L"비숍", BS_OWNERDRAW);
        AddControl(PromoteKnight, L"BUTTON", L"나이트", BS_OWNERDRAW);
        AddControl(FieldOverview, L"BUTTON", L"필드 전체 보기", BS_OWNERDRAW);
        if (!viewport_ || !nickname_ || !joinIp_ || !joinCode_ || !menuStatus_ || !fieldBrush_ ||
            !std::all_of(controls_.begin(), controls_.end(), [](HWND control) { return control; })) {
            return false;
        }
        SendMessageW(Control(ChatInput), EM_SETLIMITTEXT, lobby::MaxChatBytes, 0);
        UpdateControls();
        LayoutControls();
        try {
            renderer_ = std::make_unique<RoomRenderer>(viewport_);
        } catch (const std::exception& error) {
            ShowRenderError(error);
        }
        return true;
    }

    void ShowRenderError(const std::exception& error)
    {
        renderer_.reset();
        const std::wstring message = L"3D 화면을 시작하거나 갱신할 수 없습니다.\n\n" + ToWide(error.what());
        SetWindowTextW(viewport_, message.c_str());
        InvalidateRect(viewport_, nullptr, FALSE);
    }

    void LayoutControls()
    {
        if (!Control(LeaveRoom)) {
            return;
        }
        auto move = [&](ControlId id, LONG x, LONG y, LONG width, LONG height) {
            MoveWindow(Control(id), x, y, std::max<LONG>(1, width), std::max<LONG>(1, height), TRUE);
        };
        RECT area{};
        GetClientRect(window_, &area);
        const bool inRoom = room_.Room() != nullptr;
        auto& panel = room_.settings;
        panel.center = {area.right / 2, area.bottom / 2};
        const LONG split = inRoom && !panel.open ? LobbyView::Split(area) : area.right;
        SetWindowPos(viewport_, HWND_BOTTOM, 0, 0, split, area.bottom, SWP_NOACTIVATE);
        if (panel.open) {
            PositionPanelInputs();
        } else if (!inRoom) {
            const LONG menuLeft = area.right * 8 / 100;
            const LONG menuWidth = std::clamp(area.right / 5, 180L, 252L);
            const LONG height = std::clamp(area.bottom * 8 / 100, 38L, 54L);
            const LONG gap = 9;
            const LONG top = area.bottom - area.bottom * 9 / 100 - height * 4 - gap * 3;
            for (int index = CreateRoom; index <= Exit; ++index) {
                move(static_cast<ControlId>(index), menuLeft, top + (index - CreateRoom) * (height + gap),
                     menuWidth, height);
            }
            MoveWindow(menuStatus_, menuLeft, top - 36, std::max(menuWidth, area.right / 3), 32, TRUE);
        } else {
            const LONG left = split + 26;
            const LONG right = area.right - 26;
            const LONG width = right - left;
            const LONG half = (width - 12) / 2;
            move(FieldOverview, right - 120, 31, 120, 31);
            move(RoomSettings, left, 205, half, 32);
            move(StartGame, left + half + 12, 205, width - half - 12, 32);
            const LONG quarter = (width - 18) / 4;
            for (int index = PromoteQueen; index <= PromoteKnight; ++index) {
                const LONG x = left + (index - PromoteQueen) * (quarter + 6);
                move(static_cast<ControlId>(index), x, 210, index == PromoteKnight ? right - x : quarter, 29);
            }
            move(ChatHistory, left, 269, width, area.bottom - 413);
            move(ChatInput, left, area.bottom - 132, width - 79, 31);
            move(SendChat, right - 69, area.bottom - 132, 69, 31);
            move(Settings, left, area.bottom - 85, half, 29);
            move(LeaveRoom, left + half + 12, area.bottom - 85, width - half - 12, 29);
        }
        if (renderer_ && split > 0 && area.bottom > 0) {
            try {
                renderer_->Resize(static_cast<UINT>(split), static_cast<UINT>(area.bottom));
            } catch (const std::exception& error) {
                ShowRenderError(error);
            }
        }
    }

    void PositionPanelInputs()
    {
        const auto& panel = room_.settings;
        SetWindowPos(nickname_, HWND_TOP, panel.center.x - 64, panel.center.y - 105, 242, 19,
                     SWP_NOACTIVATE | (panel.open && !panel.editing && !panel.joining ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        const UINT joinVisibility = SWP_NOACTIVATE | (panel.joining ? SWP_SHOWWINDOW : SWP_HIDEWINDOW);
        SetWindowPos(joinIp_, HWND_TOP, panel.center.x - 64, panel.center.y + SettingsPanel::JoinIpY - 9,
                     242, 19, joinVisibility);
        SetWindowPos(joinCode_, HWND_TOP, panel.center.x - 64, panel.center.y + SettingsPanel::JoinCodeY - 9,
                     242, 19, joinVisibility);
        EnableWindow(joinIp_, !panel.connecting);
        EnableWindow(joinCode_, !panel.connecting);
    }

    void UpdateControls() const
    {
        if (room_.settings.open) {
            for (auto control : controls_) ShowWindow(control, SW_HIDE);
            ShowWindow(menuStatus_, SW_HIDE);
            return;
        }
        const bool inRoom = room_.Room() != nullptr;
        for (int index = CreateRoom; index <= LeaveRoom; ++index) {
            const auto control = Control(static_cast<ControlId>(index));
            const bool visible = index == Settings || (index <= Exit ? !inRoom : inRoom);
            ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
            EnableWindow(control, index == Exit || !busy_);
        }
        ShowWindow(menuStatus_, !inRoom && !status_.empty() ? SW_SHOWNA : SW_HIDE);
        const auto* state = room_.Room();
        const bool host = state && state->self == state->host;
        const bool waiting = state && !state->playing;
        ShowWindow(Control(RoomSettings), host && waiting ? SW_SHOW : SW_HIDE);
        EnableWindow(Control(RoomSettings), host && waiting && !busy_ && !pendingSettings_ && !pendingScene_);
        const bool returnToLobby = scene_->CanReturnToLobby();
        const bool canStart = state && lobby::HasEnoughPlayers(state->game, state->seats);
        SetWindowTextW(Control(StartGame), returnToLobby ? L"대기실로" : L"게임 시작");
        ShowWindow(Control(StartGame), host && (waiting || returnToLobby) ? SW_SHOW : SW_HIDE);
        EnableWindow(Control(StartGame), (returnToLobby || canStart) && !busy_ && !pendingSettings_ && !pendingScene_);
        const auto overview = scene_->FieldOverview();
        if (overview.has_value()) {
            SetWindowTextW(Control(FieldOverview), *overview ? L"테이블로 돌아가기" : L"필드 전체 보기");
        }
        ShowWindow(Control(FieldOverview), overview.has_value() ? SW_SHOW : SW_HIDE);
        EnableWindow(Control(FieldOverview), overview.has_value() && !busy_);
        const bool promote = scene_->NeedsPromotion();
        for (int index = PromoteQueen; index <= PromoteKnight; ++index) {
            ShowWindow(Control(static_cast<ControlId>(index)), promote ? SW_SHOW : SW_HIDE);
            EnableWindow(Control(static_cast<ControlId>(index)), !busy_);
        }
    }

    void Status(std::wstring text)
    {
        status_ = std::move(text);
        SetWindowTextW(menuStatus_, status_.c_str());
        ShowWindow(menuStatus_, !room_.settings.open && !room_.Room() && !status_.empty() ? SW_SHOWNA : SW_HIDE);
        InvalidateRect(window_, nullptr, FALSE);
    }

    struct ChatEntry {
        SYSTEMTIME received{};
        std::wstring text;
    };

    void AppendChatLine(const ChatEntry& entry)
    {
        const auto history = Control(ChatHistory);
        const auto line = options_.ShowChatTimestamps()
            ? std::format(L"[{:02}:{:02}] {}", entry.received.wMinute, entry.received.wSecond, entry.text)
            : entry.text;
        const auto row = SendMessageW(history, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
        if (row < 0) return;
        if (const HDC dc = GetDC(history)) {
            const auto font = reinterpret_cast<HFONT>(SendMessageW(history, WM_GETFONT, 0, 0));
            const auto previous = SelectObject(dc, font);
            SIZE size{};
            GetTextExtentPoint32W(dc, line.c_str(), static_cast<int>(line.size()), &size);
            SelectObject(dc, previous);
            ReleaseDC(history, dc);
            if (size.cx + 12 > SendMessageW(history, LB_GETHORIZONTALEXTENT, 0, 0)) {
                SendMessageW(history, LB_SETHORIZONTALEXTENT, size.cx + 12, 0);
            }
        }
        SendMessageW(history, LB_SETTOPINDEX, static_cast<WPARAM>(row), 0);
    }

    void RefreshChatHistory()
    {
        const auto history = Control(ChatHistory);
        SendMessageW(history, WM_SETREDRAW, FALSE, 0);
        SendMessageW(history, LB_RESETCONTENT, 0, 0);
        SendMessageW(history, LB_SETHORIZONTALEXTENT, 0, 0);
        for (const auto& entry : chatHistory_) AppendChatLine(entry);
        SendMessageW(history, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(history, nullptr, TRUE);
    }

    void ResetRoom(std::wstring status)
    {
        network_.Close();
        hostedServer_.reset();
        if (closing_) {
            DestroyWindow(window_);
            return;
        }
        FinishWheel(false);
        if (room_.settings.joining) {
            busy_ = false;
            room_.settings.connecting = false;
            room_.settings.error = std::move(status);
            PositionPanelInputs();
            SetFocus(joinCode_);
            frameDirty_ = true;
            return;
        }
        if (room_.settings.open) SettingsAction(SettingsPanel::Action::Cancel);
        room_.Reset();
        scene_ = std::make_unique<MainMenuScene>();
        busy_ = false;
        pendingSettings_.reset();
        pendingScene_ = false;
        chatHistory_.clear();
        RefreshChatHistory();
        SetWindowTextW(Control(ChatInput), L"");
        UpdateControls();
        LayoutControls();
        SetFocus(Control(CreateRoom));
        Status(std::move(status));
    }

    void OpenRoom(bool host, std::string address, lobby::Request request)
    {
        try {
            if (host) {
                hostedServer_ = std::make_unique<LobbyServer>();
            }
            network_.Open(window_, std::move(address), std::move(request));
            busy_ = true;
            UpdateControls();
            Status(L"서버에 연결하는 중입니다…");
        } catch (const std::exception& error) {
            ResetRoom((host ? L"방을 열 수 없습니다. " : L"연결을 시작할 수 없습니다. ") +
                      ToWide(error.what()));
        }
    }

    void SendMessageToRoom()
    {
        if (busy_ || !room_.Room()) {
            return;
        }
        const auto text = ToUtf8(Trim(GetInput(Control(ChatInput))));
        if (text.empty() || text.size() > lobby::MaxChatBytes) {
            Status(L"채팅을 입력해 주세요. UTF-8 기준 최대 240바이트입니다.");
            return;
        }
        if (network_.Send(lobby::C2S_Chat{text})) {
            SetWindowTextW(Control(ChatInput), L"");
            SetFocus(Control(ChatInput));
            Status(L"");
        } else {
            Status(L"채팅을 보내지 못했습니다.");
        }
    }

    void SettingsAction(SettingsPanel::Action action)
    {
        using Action = SettingsPanel::Action;
        auto& panel = room_.settings;
        frameDirty_ = true;
        if (action == Action::None) return;
        if (GetCapture() == viewport_) ReleaseCapture();
        if (action == Action::Page) {
            PositionPanelInputs();
            options_.PlayClick();
            return;
        }
        if (panel.joining) {
            if (action == Action::Apply) {
                SubmitJoin();
                return;
            }
            if (panel.connecting) {
                network_.Close();
                busy_ = false;
                status_.clear();
                SetWindowTextW(menuStatus_, L"");
            }
        } else if (action == Action::Apply) {
            const bool previous = options_.ShowChatTimestamps();
            panel.error = options_.Save(GetInput(nickname_), panel.volume, panel.timestamps, panel.slots);
            if (!panel.error.empty()) {
                SetFocus(nickname_);
                return;
            }
            if (room_.Room() && previous != options_.ShowChatTimestamps()) RefreshChatHistory();
        } else {
            options_.SetVolume(options_.Volume());
        }
        panel = {};
        PositionPanelInputs();
        UpdateControls();
        LayoutControls();
        SetFocus(room_.Room() ? viewport_ : Control(CreateRoom));
        InvalidateRect(window_, nullptr, FALSE);
    }

    void SubmitJoin()
    {
        auto& panel = room_.settings;
        if (busy_) return;
        auto address = ToUtf8(Trim(GetInput(joinIp_)));
        in_addr ipv4{};
        if (InetPtonA(AF_INET, address.c_str(), &ipv4) != 1) {
            panel.error = L"방장 IP를 확인하세요.";
            SetFocus(joinIp_);
            return;
        }
        const auto codeInput = GetInput(joinCode_);
        const auto code = Trim(codeInput);
        if (code.size() != 6 || code.front() == L'0' ||
            !std::all_of(code.begin(), code.end(), [](wchar_t digit) { return digit >= L'0' && digit <= L'9'; })) {
            panel.error = L"방 코드 6자리를 입력하세요.";
            SetFocus(joinCode_);
            return;
        }
        lastJoin_ = {std::move(address), static_cast<lobby::RoomCode>(std::stoul(std::wstring(code)))};
        panel.error.clear();
        panel.connecting = true;
        SetFocus(viewport_);
        PositionPanelInputs();
        OpenRoom(false, lastJoin_.address, lobby::C2S_JoinRoom{lastJoin_.code, options_.Nickname()});
    }

    void HandleButton(int id)
    {
        if (room_.settings.open) return;
        if (id != Exit) options_.PlayClick();
        if (!busy_ && id >= PromoteQueen && id <= PromoteKnight) {
            constexpr std::string_view choices = "qrbn";
            if (const auto request = scene_->Promote(choices[static_cast<std::size_t>(id - PromoteQueen)])) {
                SendSceneRequest(*request);
            }
            UpdateControls();
            InvalidateRect(window_, nullptr, FALSE);
            return;
        }
        switch (id) {
        case CreateRoom:
            if (!busy_) {
                if (const auto settings = RoomSetupScene::Show(window_, draftSettings_, 0, false)) {
                    draftSettings_ = *settings;
                    if (IsWindow(window_)) {
                        OpenRoom(true, "127.0.0.1", lobby::C2S_CreateRoom{*settings, options_.Nickname()});
                    }
                }
            }
            break;
        case JoinRoom:
            if (!busy_ && renderer_) {
                auto& panel = room_.settings;
                panel = {};
                panel.open = true;
                panel.joining = true;
                SetWindowTextW(joinIp_, ToWide(lastJoin_.address).c_str());
                SetWindowTextW(joinCode_, lastJoin_.code ? std::to_wstring(lastJoin_.code).c_str() : L"");
                UpdateControls();
                LayoutControls();
                SetFocus(joinIp_);
                SendMessageW(joinIp_, EM_SETSEL, 0, -1);
                frameDirty_ = true;
            }
            break;
        case Settings:
            if (!busy_ && renderer_) {
                auto& panel = room_.settings;
                panel = {};
                panel.open = true;
                panel.slots = options_.Emojis();
                panel.volume = options_.Volume();
                panel.timestamps = options_.ShowChatTimestamps();
                SetWindowTextW(nickname_, ToWide(options_.Nickname()).c_str());
                SetFocus(viewport_);
                UpdateControls();
                LayoutControls();
                frameDirty_ = true;
            }
            break;
        case Exit: DestroyWindow(window_); break;
        case SendChat: SendMessageToRoom(); break;
        case LeaveRoom: if (!busy_) RequestLeave(); break;
        case RoomSettings: EditRoom(); break;
        case FieldOverview:
            if (!busy_ && scene_->FieldOverview().has_value()) {
                scene_->ToggleFieldOverview();
                SetFocus(viewport_);
                if (GetCapture() == viewport_ && !room_.settings.Captured() && !room_.wheel.active && !scene_->CapturesPointer()) ReleaseCapture();
                frameDirty_ = true;
                UpdateControls();
                InvalidateRect(window_, nullptr, FALSE);
            }
            break;
        case StartGame:
            if (!busy_ && !pendingScene_) {
                const lobby::Request request = scene_->CanReturnToLobby()
                    ? lobby::Request{lobby::C2S_ReturnToLobby{}} : lobby::Request{lobby::C2S_StartGame{}};
                if (network_.Send(request)) {
                    pendingScene_ = true;
                    UpdateControls();
                } else {
                    Status(L"장면 전환 요청을 보내지 못했습니다.");
                }
            }
            break;
        }
    }

    void EditRoom()
    {
        const auto* room = room_.Room();
        if (!room || room->playing || room->self != room->host || busy_ || pendingSettings_ || pendingScene_) {
            return;
        }
        const auto code = room->code;
        const auto count = std::count_if(room->seats.begin(), room->seats.end(),
                                         [](const auto& seat) { return seat.id != 0; });
        const auto settings = RoomSetupScene::Show(window_, {room->game, room->capacity, room->rules},
                                                   static_cast<std::size_t>(count), true);
        room = room_.Room();
        if (!settings || !IsWindow(window_) || !room || room->code != code || room->playing) {
            return;
        }
        if (network_.Send(lobby::C2S_ConfigureRoom{*settings})) {
            pendingSettings_ = *settings;
            UpdateControls();
        } else {
            Status(L"방 설정을 전송하지 못했습니다.");
        }
    }

    void UpdateWheel()
    {
        POINT p{};
        if (GetCursorPos(&p) && ScreenToClient(viewport_, &p)) room_.wheel.Point(p);
    }

    void FinishWheel(bool send)
    {
        auto& wheel = room_.wheel;
        if (!wheel.active) return;
        UpdateWheel();
        wheel.active = false;
        if (GetCapture() == viewport_) ReleaseCapture();
        frameDirty_ = true;
        if (send && wheel.selected >= 0 && !busy_ && room_.Room() && room_.Room()->playing &&
            !network_.Send(lobby::C2S_Emoji{wheel.slots[wheel.selected]}))
            Status(L"이모지를 전송하지 못했습니다.");
    }

    void HandleViewport(UINT message, LPARAM coords)
    {
        const auto* state = room_.Room();
        if (!renderer_) return;
        auto& panel = room_.settings;
        if (panel.open) {
            if (message == WM_LBUTTONDOWN) SetFocus(viewport_);
            const int volume = panel.volume;
            const bool sliding = panel.sliding;
            const auto action = panel.Input(message, {GET_X_LPARAM(coords), GET_Y_LPARAM(coords)});
            if (panel.volume != volume) options_.SetVolume(panel.volume);
            if (sliding && message == WM_LBUTTONUP) options_.PlayClick();
            if (panel.Captured() && GetCapture() != viewport_) SetCapture(viewport_);
            if (!panel.Captured() && GetCapture() == viewport_) ReleaseCapture();
            SettingsAction(action);
            return;
        }
        if (room_.wheel.active) {
            if (message == WM_KILLFOCUS || message == WM_CANCELMODE || message == WM_CAPTURECHANGED)
                FinishWheel(false);
            else if (message == WM_MOUSEMOVE) UpdateWheel();
            return;
        }
        if (busy_ || !state || !state->playing) {
            if (scene_->CapturesPointer()) scene_->Pointer(ScenePointer::Cancel, {}, *renderer_);
            if (GetCapture() == viewport_) ReleaseCapture();
            return;
        }
        ScenePointer action;
        switch (message) {
        case WM_MOUSEMOVE: action = ScenePointer::Move; break;
        case WM_MOUSELEAVE: action = ScenePointer::Leave; break;
        case WM_LBUTTONDOWN:
            SetFocus(viewport_);
            action = ScenePointer::Click;
            break;
        case WM_LBUTTONUP:
            if (!scene_->CapturesPointer()) return;
            action = ScenePointer::Release;
            break;
        case WM_CANCELMODE:
        case WM_CAPTURECHANGED:
            if (!scene_->CapturesPointer()) return;
            action = ScenePointer::Cancel;
            break;
        default: return;
        }
        if ((action == ScenePointer::Move || action == ScenePointer::Leave) && !scene_->TracksPointer()) return;
        frameDirty_ = true;
        if (const auto request = scene_->Pointer(action, {GET_X_LPARAM(coords), GET_Y_LPARAM(coords)}, *renderer_)) {
            SendSceneRequest(*request);
        }
        if (action == ScenePointer::Click && scene_->CapturesPointer()) {
            SetCapture(viewport_);
            if (GetCapture() != viewport_) scene_->Pointer(ScenePointer::Cancel, {}, *renderer_);
        } else if (GetCapture() == viewport_ && !scene_->CapturesPointer()) {
            ReleaseCapture();
        }
        if (action == ScenePointer::Click || action == ScenePointer::Release) {
            UpdateControls();
            InvalidateRect(window_, nullptr, FALSE);
        }
    }

    void SendSceneRequest(const lobby::Request& request)
    {
        const bool halliGalli = std::holds_alternative<lobby::C2S_HalliGalliAction>(request);
        const bool committing = halliGalli ||
                                std::holds_alternative<lobby::C2S_PlaceStone>(request) ||
                                std::holds_alternative<lobby::C2S_ChessMove>(request) ||
                                std::holds_alternative<lobby::C2S_UnoPlay>(request) ||
                                std::holds_alternative<lobby::C2S_UnoDraw>(request) ||
                                std::holds_alternative<lobby::C2S_UnoEffect>(request) ||
                                std::holds_alternative<lobby::C2S_RummikubDraw>(request) ||
                                std::holds_alternative<lobby::C2S_RummikubSubmit>(request);
        if (network_.Send(request)) {
            if (committing) {
                Status(L"");
            }
        } else if (committing) {
            scene_->OnRejection();
            Status(halliGalli ? L"행동 요청을 보내지 못했습니다." : L"수를 전송하지 못했습니다.");
        }
    }

    bool RequestLeave()
    {
        if (!network_.Send(lobby::C2S_LeaveRoom{})) {
            Status(L"나가기 요청을 보내지 못했습니다.");
            return false;
        }
        busy_ = true;
        UpdateControls();
        Status(hostedServer_ ? L"방을 닫는 중입니다…" : L"방에서 나가는 중입니다…");
        return true;
    }

    void HandleNetwork()
    {
        for (auto& event : network_.TakeEvents()) {
            if (auto* error = std::get_if<std::string>(&event)) {
                if (room_.settings.joining) ResetRoom(L"연결할 수 없습니다. 방장 IP를 확인하세요.");
                else ResetRoom((room_.Room() ? L"연결이 끊겨 방이 닫혔습니다. " : L"서버 연결이 종료되었습니다. ") +
                               ToWide(*error));
                return;
            }
            const bool keepReading = std::visit([this](auto& packet) { return Apply(packet); },
                                                std::get<lobby::Reply>(event));
            if (!keepReading) {
                return;
            }
        }
    }

    bool Apply(lobby::S2C_RoomState& room)
    {
        const auto* previous = room_.Room();
        const bool entering = !previous;
        const bool returned = previous && previous->playing && !room.playing;
        if (pendingSettings_ && (room.playing ||
            (pendingSettings_->game == room.game && pendingSettings_->rules == room.rules &&
             pendingSettings_->capacity == room.capacity))) {
            pendingSettings_.reset();
        }
        if (!room.playing) FinishWheel(false);
        room_.SetState(std::move(room));
        if (entering || returned) {
            scene_ = std::make_unique<LobbyScene>(CurrentCamera());
            pendingScene_ = false;
        }
        scene_->ApplyRoomState(*room_.Room());
        if (entering) {
            if (room_.settings.joining) {
                room_.settings = {};
                PositionPanelInputs();
            }
            busy_ = false;
            SetWindowTextW(Control(LeaveRoom), hostedServer_ ? L"방 닫기" : L"방 나가기");
            UpdateControls();
            LayoutControls();
            SetFocus(Control(ChatInput));
            Status(L"");
        } else {
            UpdateControls();
            InvalidateRect(window_, nullptr, FALSE);
        }
        return true;
    }

    bool Apply(const lobby::S2C_OmokState& state)
    {
        return ApplyGameState<OmokScene>(lobby::Game::Omok, state, &Scene::ApplyOmokState);
    }

    bool Apply(const lobby::S2C_ChessState& state)
    {
        return ApplyGameState<ChessScene>(lobby::Game::Chess, state, &Scene::ApplyChessState);
    }

    bool Apply(const lobby::S2C_UnoState& state)
    {
        frameDirty_ = true;
        return ApplyGameState<UnoScene>(lobby::Game::Uno, state, &Scene::ApplyUnoState);
    }

    bool Apply(const lobby::S2C_UnoHand& hand)
    {
        scene_->ApplyUnoHand(hand);
        frameDirty_ = true;
        InvalidateRect(window_, nullptr, FALSE);
        return true;
    }

    bool Apply(const lobby::S2C_HalliGalliState& state)
    {
        return ApplyGameState<HalliGalliScene>(lobby::Game::HalliGalli, state, &Scene::ApplyHalliGalliState);
    }

    bool Apply(const lobby::S2C_HalliGalliRejected& rejection)
    {
        using enum lobby::HalliGalliRejection;
        if (!scene_->ApplyHalliGalliRejection(rejection)) return true;
        switch (rejection.reason) {
        case NoMatch: Status(L"진행 중인 게임이 없습니다."); break;
        case Inactive: Status(L"플레이 중인 참가자만 행동할 수 있습니다."); break;
        case WrongTurn: Status(L"내 차례에 카드 더미를 클릭해 주세요."); break;
        case Stale: Status(L"공개 카드 또는 종의 판정이 갱신되었습니다."); break;
        case BellClosed: Status(L"다음 카드가 공개되면 종을 칠 수 있습니다."); break;
        }
        return true;
    }

    bool Apply(const lobby::S2C_RummikubState& state)
    {
        return ApplyGameState<RummikubScene>(lobby::Game::Rummikub, state, &Scene::ApplyRummikubState);
    }

    bool Apply(const lobby::S2C_RummikubRack& rack)
    {
        const auto* room = room_.Room();
        if (room && room->game == lobby::Game::Rummikub && room->playing && scene_->ApplyRummikubRack(rack)) {
            InvalidateRect(window_, nullptr, FALSE);
        }
        return true;
    }

    template<class GameScene, class State>
    bool ApplyGameState(lobby::Game game, const State& state, bool (Scene::*apply)(const State&))
    {
        const auto* room = room_.Room();
        if (!room || room->game != game || !room->playing) {
            return true;
        }
        if (!(scene_.get()->*apply)(state)) {
            auto next = std::make_unique<GameScene>(*room, CurrentCamera());
            if (!(next.get()->*apply)(state)) {
                ResetRoom(L"서버의 게임 상태를 읽을 수 없습니다.");
                return false;
            }
            scene_ = std::move(next);
            pendingScene_ = false;
            if (GetActiveWindow() == window_) SetFocus(viewport_);
        }
        UpdateControls();
        InvalidateRect(window_, nullptr, FALSE);
        return true;
    }

    bool Apply(const lobby::S2C_LeftRoom&)
    {
        ResetRoom(hostedServer_ ? L"방을 닫았습니다." : L"방에서 나왔습니다.");
        return false;
    }

    bool Apply(const lobby::S2C_PlayerLook& look)
    {
        scene_->ApplyTableLook(look);
        return true;
    }

    bool Apply(const lobby::S2C_PlayerDefeated& defeated)
    {
        room_.AddDefeat(defeated.player);
        scene_->ApplyDefeat(defeated.player);
        InvalidateRect(window_, nullptr, FALSE);
        return true;
    }

    bool Apply(const lobby::S2C_RoomClosed&)
    {
        ResetRoom(L"방장이 나가서 방이 닫혔습니다.");
        return false;
    }

    bool Apply(const lobby::S2C_Emoji& emoji)
    {
        room_.React(emoji);
        frameDirty_ = true;
        return true;
    }

    bool Apply(const lobby::S2C_Chat& chat)
    {
        if (room_.Room()) {
            if (chatHistory_.size() == ChatHistoryLimit) {
                chatHistory_.pop_front();
                SendMessageW(Control(ChatHistory), LB_DELETESTRING, 0, 0);
            }
            auto& entry = chatHistory_.emplace_back();
            GetLocalTime(&entry.received);
            entry.text = ToWide(chat.name) + L": " + ToWide(chat.text);
            AppendChatLine(entry);
            room_.AddChat(chat);
            InvalidateRect(window_, nullptr, FALSE);
        }
        return true;
    }

    bool Apply(const lobby::S2C_Error& error)
    {
        const auto status = std::wstring(ErrorText(error.code));
        if (!room_.Room() || (busy_ && error.code == lobby::Error::NotInRoom)) {
            ResetRoom(status);
            return false;
        }
        busy_ = false;
        pendingSettings_.reset();
        pendingScene_ = false;
        scene_->OnRejection();
        UpdateControls();
        Status(status);
        return true;
    }

    RoomCamera CurrentCamera() const
    {
        if (renderer_) return renderer_->Camera();
        return {{2.17f, 2.12f, 3.62f}, {0, 1.12f, 0}};
    }

    HWND window_ = nullptr;
    HWND viewport_ = nullptr;
    HWND menuStatus_ = nullptr;
    std::array<HWND, FieldOverview - CreateRoom + 1> controls_{};
    HBRUSH fieldBrush_ = nullptr;
    LobbyView room_;
    std::deque<ChatEntry> chatHistory_;
    ClientOptions options_;
    JoinTarget lastJoin_;
    std::unique_ptr<Scene> scene_ = std::make_unique<MainMenuScene>();
    std::unique_ptr<RoomRenderer> renderer_;
    std::unique_ptr<LobbyServer> hostedServer_;
    ClientNetwork network_;
    bool closing_ = false;
    bool busy_ = false;
    lobby::RoomSettings draftSettings_;
    bool pendingScene_ = false;
    std::optional<lobby::RoomSettings> pendingSettings_;
    std::optional<std::chrono::steady_clock::time_point> lastFrame_;
    HWND nickname_ = nullptr;
    HWND joinIp_ = nullptr;
    HWND joinCode_ = nullptr;
    bool frameDirty_ = true;
    std::wstring status_;
};
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    try {
        Winsock winsock;
        ClientWindow client;
        WNDCLASSW viewportClass{};
        viewportClass.hInstance = instance;
        viewportClass.lpfnWndProc = ViewportProc;
        viewportClass.lpszClassName = ViewportClass;
        viewportClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        if (!RegisterClassW(&viewportClass)) {
            MessageBoxW(nullptr, L"3D 화면 클래스를 등록할 수 없습니다.", L"보드게임", MB_ICONERROR);
            return 1;
        }
        WNDCLASSW windowClass{};
        windowClass.hInstance = instance;
        windowClass.lpfnWndProc = ClientWindow::WndProc;
        windowClass.lpszClassName = L"BoardGameClient";
        windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        if (!RegisterClassW(&windowClass)) {
            MessageBoxW(nullptr, L"창 클래스를 등록할 수 없습니다.", L"보드게임", MB_ICONERROR);
            return 1;
        }
        const auto window = CreateWindowExW(0, windowClass.lpszClassName, L"보드게임",
            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 1170, 760,
            nullptr, nullptr, instance, &client);
        if (!window) {
            MessageBoxW(nullptr, L"클라이언트 창을 만들 수 없습니다.", L"보드게임", MB_ICONERROR);
            return 1;
        }

        ShowWindow(window, show);
        MSG message{};
        for (;;) {
            for (int count = 0; count < 64 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++count) {
                if (message.message == WM_QUIT) return static_cast<int>(message.wParam);
                if (!client.HandleKeyboard(message) && !IsDialogMessageW(window, &message)) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
            }
            if (const DWORD wait = client.RenderFrame(); wait != 0 &&
                MsgWaitForMultipleObjectsEx(0, nullptr, wait, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED) {
                return 1;
            }
        }
    } catch (const std::exception& error) {
        const auto description = ToWide(error.what());
        MessageBoxW(nullptr, description.c_str(), L"보드게임", MB_ICONERROR);
        return 1;
    }
}
