#pragma once

#include "ClientNetwork.h"

#include <optional>
#include <memory>

struct JoinTarget {
    std::string address = "127.0.0.1";
    lobby::RoomCode code = 0;
};

class ClientOptions final {
public:
    ClientOptions();
    ~ClientOptions();

    const std::string& Nickname() const { return nickname_; }
    bool ShowChatTimestamps() const { return showChatTimestamps_; }
    void ShowSettings(HWND owner);
    static std::optional<JoinTarget> ShowJoin(HWND owner, const JoinTarget& previous);
    void PlayClick();

private:
    static INT_PTR CALLBACK SettingsProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam);
    void SetVolume(int value);

    struct Audio;
    std::unique_ptr<Audio> audio_;
    std::string nickname_;
    int volume_ = 70;
    bool showChatTimestamps_ = true;
};
