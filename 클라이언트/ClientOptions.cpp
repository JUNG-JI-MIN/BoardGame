#include "ClientOptions.h"
#include "LobbyScene.h"
#include "RoomResources.h"

#include <commctrl.h>
#include <wrl/client.h>
#include <xaudio2.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace {
constexpr wchar_t SettingsKey[] = L"Software\\BoardGame";
constexpr wchar_t SettingsValue[] = L"PlayerPreferences";

struct SavedOptions {
    DWORD volume;
    wchar_t nickname[lobby::MaxNameBytes + 1];
};

struct SavedOptionsWithChatTime {
    SavedOptions player;
    DWORD showChatTimestamps;
};

struct SavedPreferences {
    SavedOptionsWithChatTime previous;
    EmojiSlots emojis;
};

void RefreshEmojiSelection(HWND dialog, const EmojiSlots& slots)
{
    const auto count = std::count_if(slots.begin(), slots.end(), [](auto id) { return id != 0; });
    SetDlgItemTextW(dialog, IDC_EMOJI_COUNT, (std::to_wstring(count) + L" / 9").c_str());
    for (int i = 0; i < lobby::EmojiCount; ++i)
        InvalidateRect(GetDlgItem(dialog, IDC_EMOJI_FIRST + i), nullptr, FALSE);
}

bool ValidNickname(std::string_view name)
{
    return !name.empty() && name.size() <= lobby::MaxNameBytes &&
           std::none_of(name.begin(), name.end(), [](unsigned char byte) { return byte < 0x20 || byte == 0x7f; });
}

std::wstring ReadEdit(HWND dialog, int id)
{
    wchar_t buffer[128]{};
    GetDlgItemTextW(dialog, id, buffer, ARRAYSIZE(buffer));
    const std::wstring_view text(buffer);
    const auto first = text.find_first_not_of(L" \t");
    if (first == std::wstring_view::npos) {
        return {};
    }
    return std::wstring(text.substr(first, text.find_last_not_of(L" \t") - first + 1));
}

INT_PTR CALLBACK JoinProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INITDIALOG) {
        auto& target = *reinterpret_cast<JoinTarget*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        SendDlgItemMessageW(dialog, IDC_JOIN_IP, EM_SETLIMITTEXT, INET_ADDRSTRLEN - 1, 0);
        SendDlgItemMessageW(dialog, IDC_JOIN_CODE, EM_SETLIMITTEXT, 6, 0);
        SetDlgItemTextW(dialog, IDC_JOIN_IP, ToWide(target.address).c_str());
        if (target.code != 0) {
            SetDlgItemInt(dialog, IDC_JOIN_CODE, target.code, FALSE);
        }
        return TRUE;
    }
    if (message != WM_COMMAND) {
        return FALSE;
    }
    if (LOWORD(wParam) == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wParam) != IDOK) {
        return FALSE;
    }

    auto address = ToUtf8(ReadEdit(dialog, IDC_JOIN_IP));
    in_addr ipv4{};
    if (InetPtonA(AF_INET, address.c_str(), &ipv4) != 1) {
        SetDlgItemTextW(dialog, IDC_DIALOG_STATUS, L"방장의 IPv4 주소를 입력해 주세요.");
        SetFocus(GetDlgItem(dialog, IDC_JOIN_IP));
        return TRUE;
    }
    const auto code = ReadEdit(dialog, IDC_JOIN_CODE);
    if (code.size() != 6 || code.front() == L'0' || !std::all_of(code.begin(), code.end(),
            [](wchar_t digit) { return digit >= L'0' && digit <= L'9'; })) {
        SetDlgItemTextW(dialog, IDC_DIALOG_STATUS, L"방 코드 6자리를 입력해 주세요.");
        SetFocus(GetDlgItem(dialog, IDC_JOIN_CODE));
        return TRUE;
    }
    auto& target = *reinterpret_cast<JoinTarget*>(GetWindowLongPtrW(dialog, DWLP_USER));
    target = {std::move(address), static_cast<lobby::RoomCode>(std::stoul(code))};
    EndDialog(dialog, IDOK);
    return TRUE;
}
}

struct ClientOptions::Audio {
    Microsoft::WRL::ComPtr<IXAudio2> engine;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SourceVoice* source = nullptr;
    std::array<short, 1440> click{};
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    Audio()
    {
        if (FAILED(com) || FAILED(XAudio2Create(engine.GetAddressOf())) ||
            FAILED(engine->CreateMasteringVoice(&master))) {
            return;
        }
        constexpr DWORD rate = 24000;
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, rate, rate * sizeof(short), sizeof(short), 16, 0};
        if (FAILED(engine->CreateSourceVoice(&source, &format))) {
            return;
        }
        for (std::size_t sample = 0; sample < click.size(); ++sample) {
            const float time = static_cast<float>(sample) / rate;
            const float envelope = std::min(time * 600.0f, 1.0f) * std::exp(-time * 80.0f);
            click[sample] = static_cast<short>(2700 * envelope * std::sin(2 * std::numbers::pi_v<float> * 560 * time));
        }
        source->Start();
    }

    ~Audio()
    {
        if (source) source->DestroyVoice();
        if (master) master->DestroyVoice();
        engine.Reset();
        if (SUCCEEDED(com)) CoUninitialize();
    }
};

ClientOptions::ClientOptions() : audio_(std::make_unique<Audio>()), nickname_(ToUtf8(L"플레이어"))
{
    SavedPreferences prefs{};
    auto& saved = prefs.previous;
    DWORD size = sizeof(prefs);
    if (RegGetValueW(HKEY_CURRENT_USER, SettingsKey, SettingsValue, RRF_RT_REG_BINARY, nullptr, &prefs, &size) ==
        ERROR_SUCCESS && (size == sizeof(prefs) || size == sizeof(saved) || size == sizeof(saved.player))) {
        saved.player.nickname[lobby::MaxNameBytes] = L'\0';
        auto name = ToUtf8(saved.player.nickname);
        if (ValidNickname(name)) nickname_ = std::move(name);
        if (saved.player.volume <= 100) volume_ = static_cast<int>(saved.player.volume);
        if (size >= sizeof(saved) && saved.showChatTimestamps <= 1) {
            showChatTimestamps_ = saved.showChatTimestamps != 0;
        }
        if (size == sizeof(prefs)) {
            emojis_.fill(0);
            size_t next = 0;
            for (auto id : prefs.emojis) {
                if (id && id <= lobby::EmojiCount && std::find(emojis_.begin(), emojis_.end(), id) == emojis_.end())
                    emojis_[next++] = id;
            }
        }
    }
    SetVolume(volume_);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
}

ClientOptions::~ClientOptions() = default;

void ClientOptions::SetVolume(int value)
{
    if (audio_->master) audio_->master->SetVolume(static_cast<float>(value) / 100.0f);
}

void ClientOptions::PlayClick()
{
    if (!audio_->source) return;
    XAUDIO2_VOICE_STATE state{};
    audio_->source->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    if (state.BuffersQueued != 0) return;
    XAUDIO2_BUFFER buffer{};
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    buffer.AudioBytes = static_cast<UINT32>(audio_->click.size() * sizeof(short));
    buffer.pAudioData = reinterpret_cast<const BYTE*>(audio_->click.data());
    audio_->source->SubmitSourceBuffer(&buffer);
}

void ClientOptions::ShowSettings(HWND owner)
{
    draft_ = emojis_;
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CLIENT_SETTINGS), owner, SettingsProc,
                        reinterpret_cast<LPARAM>(this)) != IDOK) {
        SetVolume(volume_);
    }
}

std::optional<JoinTarget> ClientOptions::ShowJoin(HWND owner, const JoinTarget& previous)
{
    JoinTarget target = previous;
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_JOIN_ROOM), owner, JoinProc,
                        reinterpret_cast<LPARAM>(&target)) == IDOK) {
        return target;
    }
    return std::nullopt;
}

INT_PTR CALLBACK ClientOptions::SettingsProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INITDIALOG) {
        auto& options = *reinterpret_cast<ClientOptions*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        SetDlgItemTextW(dialog, IDC_NICKNAME, ToWide(options.nickname_).c_str());
        SendDlgItemMessageW(dialog, IDC_NICKNAME, EM_SETLIMITTEXT, lobby::MaxNameBytes, 0);
        SendDlgItemMessageW(dialog, IDC_VOLUME, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendDlgItemMessageW(dialog, IDC_VOLUME, TBM_SETPOS, TRUE, options.volume_);
        SetDlgItemInt(dialog, IDC_VOLUME_VALUE, static_cast<UINT>(options.volume_), FALSE);
        for (int i = 0; i < lobby::EmojiCount; ++i) {
            RECT r{12 + (i % 4) * 54, 105 + (i / 4) * 36, 63 + (i % 4) * 54, 139 + (i / 4) * 36};
            MapDialogRect(dialog, &r);
            CreateWindowW(L"BUTTON", (L"이모지 " + std::to_wstring(i + 1)).c_str(),
                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          r.left, r.top, r.right - r.left, r.bottom - r.top, dialog,
                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EMOJI_FIRST + i)), GetModuleHandleW(nullptr), nullptr);
        }
        RefreshEmojiSelection(dialog, options.draft_);
        CheckDlgButton(dialog, IDC_CHAT_TIMESTAMPS, options.showChatTimestamps_ ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    }
    if (message == WM_DRAWITEM && wParam >= IDC_EMOJI_FIRST && wParam < IDC_EMOJI_FIRST + lobby::EmojiCount) {
        auto* settings = reinterpret_cast<ClientOptions*>(GetWindowLongPtrW(dialog, DWLP_USER));
        DrawEmojiButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), settings->draft_);
        return TRUE;
    }
    if (message != WM_HSCROLL && message != WM_COMMAND) {
        return FALSE;
    }
    auto& options = *reinterpret_cast<ClientOptions*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_HSCROLL) {
        if (reinterpret_cast<HWND>(lParam) != GetDlgItem(dialog, IDC_VOLUME)) return FALSE;
        const int volume = static_cast<int>(SendDlgItemMessageW(dialog, IDC_VOLUME, TBM_GETPOS, 0, 0));
        SetDlgItemInt(dialog, IDC_VOLUME_VALUE, static_cast<UINT>(volume), FALSE);
        options.SetVolume(volume);
        if (LOWORD(wParam) == TB_ENDTRACK) options.PlayClick();
        return TRUE;
    }
    if (LOWORD(wParam) == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    auto& slots = options.draft_;
    const int index = LOWORD(wParam) - IDC_EMOJI_FIRST;
    if (index >= 0 && index < lobby::EmojiCount && HIWORD(wParam) == BN_CLICKED) {
        const auto id = static_cast<BYTE>(index + 1);
        const auto it = std::find(slots.begin(), slots.end(), id);
        if (it != slots.end()) {
            std::move(it + 1, slots.end(), it);
            slots.back() = 0;
        } else if (auto empty = std::find(slots.begin(), slots.end(), 0); empty != slots.end()) {
            *empty = id;
        } else {
            SetDlgItemTextW(dialog, IDC_DIALOG_STATUS, L"최대 9개입니다. 선택한 이모지를 눌러 해제하세요.");
            return TRUE;
        }
        SetDlgItemTextW(dialog, IDC_DIALOG_STATUS, L"");
        RefreshEmojiSelection(dialog, slots);
        return TRUE;
    }
    if (LOWORD(wParam) != IDOK) return FALSE;

    const auto nickname = ReadEdit(dialog, IDC_NICKNAME);
    auto utf8 = ToUtf8(nickname);
    if (!ValidNickname(utf8)) {
        SetDlgItemTextW(dialog, IDC_DIALOG_STATUS, L"닉네임을 확인해 주세요. 최대 48바이트까지 입력할 수 있습니다.");
        SetFocus(GetDlgItem(dialog, IDC_NICKNAME));
        return TRUE;
    }
    SavedPreferences prefs{};
    auto& saved = prefs.previous;
    prefs.emojis = slots;
    saved.player.volume = static_cast<DWORD>(SendDlgItemMessageW(dialog, IDC_VOLUME, TBM_GETPOS, 0, 0));
    std::copy(nickname.begin(), nickname.end(), saved.player.nickname);
    saved.showChatTimestamps = IsDlgButtonChecked(dialog, IDC_CHAT_TIMESTAMPS) == BST_CHECKED;
    HKEY key = nullptr;
    auto result = RegCreateKeyExW(HKEY_CURRENT_USER, SettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (result == ERROR_SUCCESS) {
        result = RegSetValueExW(key, SettingsValue, 0, REG_BINARY, reinterpret_cast<const BYTE*>(&prefs), sizeof(prefs));
        RegCloseKey(key);
    }
    if (result != ERROR_SUCCESS) {
        SetDlgItemTextW(dialog, IDC_DIALOG_STATUS, L"설정을 저장할 수 없습니다.");
        return TRUE;
    }
    options.emojis_ = slots;
    options.nickname_ = std::move(utf8);
    options.volume_ = static_cast<int>(saved.player.volume);
    options.showChatTimestamps_ = saved.showChatTimestamps != 0;
    options.SetVolume(options.volume_);
    EndDialog(dialog, IDOK);
    return TRUE;
}
