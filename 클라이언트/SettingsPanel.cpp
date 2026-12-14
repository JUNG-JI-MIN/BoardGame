#include "SettingsPanel.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
using Point = D2D1_POINT_2F;
Point Tile(int i) { return {-319.f + 81 * (i % 4), -119.f + 81 * (i / 4)}; }
Point Slot(int i)
{
    const float a = 2 * std::numbers::pi_v<float> * i / 9;
    return {193 + 133 * std::sin(a), 4 - 133 * std::cos(a)};
}
bool Near(POINT p, Point q, float radius)
{
    return std::hypot(p.x - q.x, p.y - q.y) <= radius;
}
int SlotAt(POINT p)
{
    for (int i = 0; i < 9; ++i) if (Near(p, Slot(i), 44)) return i;
    return -1;
}
bool Within(POINT p, float x, float y, float w, float h)
{
    return std::abs(p.x - x) <= w/2 && std::abs(p.y - y) <= h/2;
}
bool OnTile(POINT p, int i)
{
    const auto q = Tile(i);
    return Within(p, q.x, q.y, 74, 74);
}
}

void SettingsPanel::CancelDrag()
{
    sliding = false;
    source = -1;
    dragged = 0;
}

SettingsPanel::Action SettingsPanel::Back(bool accept)
{
    CancelDrag();
    if (!editing) return accept ? Action::Apply : Action::Cancel;
    if (!accept) slots = snapshot;
    editing = false;
    return Action::Page;
}

SettingsPanel::Action SettingsPanel::Input(UINT message, POINT position)
{
    if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE || message == WM_KILLFOCUS) {
        CancelDrag();
        return Action::None;
    }
    if (message == WM_MOUSELEAVE) {
        if (!Captured()) pointer = {-2000,-2000};
        return Action::None;
    }
    pointer = {position.x - center.x, position.y - center.y};
    const auto p = pointer;
    if (message == WM_LBUTTONDOWN) {
        error.clear();
        const float x = editing ? 320.f : 134.f, y = editing ? 207.f : joining ? 103.f : 151.f;
        if (Within(p, x, y, 108, 40)) return Back(true);
        if (Within(p, x - 122, y, 108, 40)) return Back(false);
        if (joining) return Action::None;
        if (editing) {
            const int slot = SlotAt(p);
            if (slot >= 0 && slots[slot]) {
                source = slot;
                dragged = slots[slot];
            } else {
                for (int i = 0; i < lobby::EmojiCount; ++i)
                    if (OnTile(p, i)) dragged = i + 1;
            }
        } else if (Within(p, 0, 71, 376, 46)) {
            snapshot = slots;
            editing = true;
            return Action::Page;
        } else if (Within(p, 0, 14, 376, 40)) {
            timestamps = !timestamps;
        } else if (Within(p, 44, -40, 220, 32)) {
            sliding = true;
        }
    }
    if (sliding) volume = std::clamp<int>((p.x + 56) / 2, 0, 100);
    if (message == WM_LBUTTONUP) {
        const int target = SlotAt(p);
        if (dragged && target >= 0) {
            const auto it = std::find(slots.begin(), slots.end(), dragged);
            if (it != slots.end()) std::swap(*it, slots[target]);
            else slots[target] = static_cast<BYTE>(dragged);
        } else if (source >= 0 && (Near(p, {193,4}, 66) || Within(p, -198, 2, 330, 330))) {
            slots[source] = 0;
        }
        CancelDrag();
    }
    return Action::None;
}

void SettingsPanel::Draw(ID2D1RenderTarget& canvas, ID2D1SolidColorBrush* brush, IDWriteTextFormat* font,
                         IDWriteTextFormat* title, const std::function<void(int,float,float,float,float)>& image) const
{
    constexpr UINT32 cream = 0xFFF1D9, gold = 0xF3BD79, base = 0x231E1B, soft = 0x40352D;
    const float cx = static_cast<float>(center.x), cy = static_cast<float>(center.y);
    const auto box = [&](float x, float y, float w, float h, float r, UINT32 color, float opacity = 1.f) {
        brush->SetColor(D2D1::ColorF(color, opacity));
        canvas.FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(cx+x-w/2, cy+y-h/2, cx+x+w/2, cy+y+h/2), r, r), brush);
    };
    const auto disc = [&](float x, float y, float r, UINT32 color) {
        brush->SetColor(D2D1::ColorF(color));
        canvas.FillEllipse(D2D1::Ellipse({cx+x,cy+y},r,r), brush);
    };
    const auto label = [&](const std::wstring& s, float x, float y, UINT32 color, bool large = false) {
        brush->SetColor(D2D1::ColorF(color));
        canvas.DrawText(s.c_str(), static_cast<UINT32>(s.size()), large ? title : font,
                        D2D1::RectF(cx+x-180,cy+y-22,cx+x+180,cy+y+22), brush);
    };
    const auto size = canvas.GetSize();
    box(0,0,size.width+2,size.height+2,0,0x090706,.65f);
    const float w = editing ? 810.f : 444.f, h = editing ? 496.f : joining ? 310.f : 400.f;
    box(0,6,w+8,h+8,24,0x090604,.35f);
    box(0,0,w,h,20,0x655041);
    box(0,0,w-2,h-2,19,base);
    const float x = editing ? 320.f : 134.f, y = editing ? 207.f : joining ? 103.f : 151.f;
    box(x-122,y,108,40,10,Within(pointer,x-122,y,108,40) ? 0x584638 : soft);
    label(L"취소",x-122,y,cream);
    box(x,y,108,40,10,connecting ? soft : Within(pointer,x,y,108,40) ? 0xFFD498 : gold);
    label(editing ? L"완료" : joining ? L"참가" : L"적용",x,y,connecting ? cream : base);
    if (joining) {
        label(L"참가하기",0,-116,cream,true);
        label(L"방장 IP",-150,JoinIpY,cream);
        label(L"방 코드",-150,JoinCodeY,cream);
        box(57,JoinIpY,262,38,8,0x302A26);
        box(57,JoinCodeY,262,38,8,0x302A26);
        if (connecting) label(L"연결 중…",0,51,gold);
        else if (!error.empty()) label(error,0,51,0xFFA894);
        return;
    }
    if (!editing) {
        label(L"설정",0,-156,cream,true);
        label(L"닉네임",-156,-96,cream);
        box(57,-96,262,38,8,0x302A26);
        label(L"볼륨",-163,-40,cream);
        box(44,-40,200,6,3,soft);
        if (volume) box(-56.f+volume,-40,2.f*volume,6,3,gold);
        disc(-56.f+volume*2,-40,8,cream);
        label(std::to_wstring(volume),174,-40,gold);
        label(L"채팅 시간",-149,14,cream);
        box(164,14,46,26,13,timestamps ? gold : soft);
        disc(timestamps ? 174.f : 154.f,14,10,timestamps ? base : cream);
        box(0,71,376,46,10,Within(pointer,0,71,376,46) ? 0x584638 : soft);
        label(L"이모지 설정",-130,71,cream);
        label(L"›",163,69,gold,true);
        if (!error.empty()) label(error,0,112,0xFFA894);
        return;
    }

    label(L"이모지 설정",-198,-203,cream,true);
    const auto used = std::count_if(slots.begin(),slots.end(),[](auto id){return id != 0;});
    label(std::to_wstring(used) + L" / 9",193,-203,gold);
    box(-6,-2,1,342,0,0x544437);
    for (int i = 0; i < lobby::EmojiCount; ++i) {
        const auto q = Tile(i);
        const bool equipped = std::find(slots.begin(),slots.end(),i+1) != slots.end();
        box(q.x,q.y,74,74,13,equipped ? gold : soft);
        box(q.x,q.y,71,71,12,OnTile(pointer,i) ? 0x63503D : 0x362E28);
        image(i+1,cx+q.x,cy+q.y,31,dragged == i+1 ? .4f : 1.f);
    }
    disc(193,4,176,0x171412);
    disc(193,4,134,0x594735);
    disc(193,4,132,0x171412);
    const int target = SlotAt(pointer);
    for (int i = 0; i < 9; ++i) {
        const auto q = Slot(i);
        disc(q.x,q.y,40,target == i ? gold : 0x70553E);
        disc(q.x,q.y,38,target == i ? 0x674932 : soft);
        if (slots[i]) image(slots[i],cx+q.x,cy+q.y,34,source == i ? .3f : 1.f);
        else label(L"+",q.x,q.y,0xB8A48E,true);
    }
    if (source >= 0) {
        disc(193,4,64,Near(pointer,{193,4},66) ? 0xAD4F38 : soft);
        label(L"해제",193,4,cream);
    } else {
        label(L"E",193,4,gold,true);
    }
    if (dragged) image(dragged,cx+pointer.x,cy+pointer.y,39,.95f);
}
