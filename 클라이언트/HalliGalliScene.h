#pragma once

#include "LobbyPackets.h"

#include <deque>
#include <vector>

namespace halli_galli {

class Match final {
public:
    Match(const std::array<lobby::Player, lobby::MaxRoomSeats>& seats, std::uint32_t matchId, std::uint32_t seed);

    const lobby::S2C_HalliGalliState& State() const { return state_; }
    bool Finished() const { return state_.winner != lobby::HalliGalliNoSeat; }
    std::optional<lobby::HalliGalliRejection> Play(lobby::PlayerId id, const lobby::C2S_HalliGalliAction& request);

private:
    void StartRound();
    void Flip(std::uint8_t seat);
    void Ring(std::uint8_t seat);
    void ResolveTurn();

    std::array<std::deque<lobby::HalliGalliCard>, lobby::MaxRoomSeats> decks_;
    std::array<std::vector<lobby::HalliGalliCard>, lobby::MaxRoomSeats> piles_;
    std::array<bool, lobby::MaxRoomSeats> revealedThisRound_{};
    lobby::S2C_HalliGalliState state_;
};

}

#ifndef HALLI_GALLI_MATCH_ONLY

#include "Scene.h"

const std::vector<RoomObject>& HalliGalliTable();

class HalliGalliScene final : public Scene {
public:
    HalliGalliScene(const lobby::S2C_RoomState& room, const RoomCamera& entry);

    void Update(float seconds) override;
    bool Animating() const override
    {
        return focus_.Animating() || animationTime_ > 0 || turnMarkerTime_ > 0 || collection_.has_value();
    }
    bool TracksPointer() const override { return true; }
    bool Draw(RoomRenderer& renderer, const LobbyView& room) const override;
    void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const override;
    bool CanReturnToLobby() const override { return state_.winner != lobby::HalliGalliNoSeat; }
    bool ApplyHalliGalliState(const lobby::S2C_HalliGalliState& state) override;
    bool ApplyHalliGalliRejection(const lobby::S2C_HalliGalliRejected& rejection) override;
    void ApplyTableLook(const lobby::S2C_PlayerLook& look) override { focus_.Apply(look); }
    std::optional<lobby::Request> Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer) override;
    std::optional<lobby::Request> KeyDown(WPARAM key) override;
    void OnRejection() override { pending_.reset(); hover_.reset(); }

private:
    bool CanAct() const;
    bool CanRing() const { return state_.bellOpen && CanAct(); }
    lobby::Request BeginAction(lobby::HalliGalliAction action);
    std::array<RoomObject, 3> TurnMarker() const;
    std::optional<lobby::HalliGalliAction> ActionAt(POINT point, const RoomRenderer& renderer) const;
    void RefreshTable(lobby::HalliGalliCard previousFace);
    std::size_t DrawCollection(std::span<RoomObject> cards) const;

    struct Collection {
        std::array<lobby::HalliGalliPlayer, lobby::MaxRoomSeats> from;
        std::uint8_t winner;
        float time;
    };

    TableFocus focus_;
    std::array<lobby::Player, lobby::MaxRoomSeats> seats_;
    std::size_t capacity_;
    lobby::S2C_HalliGalliState state_;
    std::optional<lobby::C2S_HalliGalliAction> pending_;
    std::optional<lobby::HalliGalliAction> hover_;
    std::vector<RoomObject> tableObjects_;
    std::vector<RoomWorldLabel> labels_;
    std::optional<RoomObject> animatedCard_;
    std::optional<Collection> collection_;
    float animationTime_ = 0;
    float turnMarkerTime_ = 0;
};

#endif
