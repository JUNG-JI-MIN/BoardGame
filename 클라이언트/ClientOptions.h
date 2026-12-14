#pragma once

#include "ClientNetwork.h"
#include "Emoji.h"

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
    const EmojiSlots& Emojis() const { return emojis_; }
    int Volume() const { return volume_; }
    void SetVolume(int value);
    std::wstring Save(std::wstring nickname, int volume, bool timestamps, const EmojiSlots& slots);
    static std::optional<JoinTarget> ShowJoin(HWND owner, const JoinTarget& previous);
    void PlayClick();

private:
    struct Audio;
    std::unique_ptr<Audio> audio_;
    std::string nickname_;
    int volume_ = 70;
    EmojiSlots emojis_{1,2,3,4,5,6,7,8,9};
    bool showChatTimestamps_ = true;
};
