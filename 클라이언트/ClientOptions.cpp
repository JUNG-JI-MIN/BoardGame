#include "ClientOptions.h"
#include "LobbyScene.h"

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

bool ValidNickname(std::string_view name)
{
    return !name.empty() && name.size() <= lobby::MaxNameBytes &&
           std::none_of(name.begin(), name.end(), [](unsigned char byte) { return byte < 0x20 || byte == 0x7f; });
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
            for (size_t i = 0; i < emojis_.size(); ++i) {
                const auto id = prefs.emojis[i];
                if (id && id <= lobby::EmojiCount && std::find(emojis_.begin(), emojis_.end(), id) == emojis_.end())
                    emojis_[i] = id;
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

std::wstring ClientOptions::Save(std::wstring nickname, int volume, bool timestamps, const EmojiSlots& slots)
{
    const auto first = nickname.find_first_not_of(L" \t");
    if (first == std::wstring::npos) return L"닉네임을 입력하세요.";
    nickname = nickname.substr(first, nickname.find_last_not_of(L" \t") - first + 1);
    auto utf8 = ToUtf8(nickname);
    if (!ValidNickname(utf8)) return L"닉네임은 최대 48바이트입니다.";
    SavedPreferences prefs{};
    auto& saved = prefs.previous;
    prefs.emojis = slots;
    saved.player.volume = static_cast<DWORD>(volume);
    std::copy(nickname.begin(), nickname.end(), saved.player.nickname);
    saved.showChatTimestamps = timestamps;
    HKEY key = nullptr;
    auto result = RegCreateKeyExW(HKEY_CURRENT_USER, SettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (result == ERROR_SUCCESS) {
        result = RegSetValueExW(key, SettingsValue, 0, REG_BINARY, reinterpret_cast<const BYTE*>(&prefs), sizeof(prefs));
        RegCloseKey(key);
    }
    if (result != ERROR_SUCCESS) return L"설정을 저장할 수 없습니다.";
    emojis_ = slots;
    nickname_ = std::move(utf8);
    volume_ = volume;
    showChatTimestamps_ = timestamps;
    SetVolume(volume_);
    return {};
}
