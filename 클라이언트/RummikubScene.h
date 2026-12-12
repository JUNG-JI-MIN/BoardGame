#pragma once

#include "LobbyPackets.h"

#include <random>
#include <span>

namespace rummikub {

class Match final {
public:
    Match(std::span<const lobby::Player> seats, std::mt19937& random);

    const lobby::S2C_RummikubState& State() const { return state_; }
    const lobby::S2C_RummikubRack* RackFor(lobby::PlayerId id) const;
    std::optional<lobby::Error> Draw(lobby::PlayerId id, std::uint32_t revision);
    std::optional<lobby::Error> Submit(lobby::PlayerId id, const lobby::C2S_RummikubSubmit& request);

private:
    std::size_t PlayerIndex(lobby::PlayerId id) const;
    std::optional<lobby::Error> CheckTurn(std::size_t player, std::uint32_t revision) const;
    void Advance(std::size_t player);
    void SettleEmptyPool();
    void Publish();

    lobby::S2C_RummikubState state_;
    std::array<lobby::S2C_RummikubRack, lobby::RummikubSeats> racks_;
    std::vector<lobby::RummikubTile> pool_;
    std::size_t playerCount_ = 0;
    std::size_t passes_ = 0;
};

}

#ifndef RUMMIKUB_RULES_ONLY
#include "Scene.h"

const std::vector<RoomObject>& RummikubTableGeometry();

class RummikubScene final : public Scene {
public:
    RummikubScene(const lobby::S2C_RoomState& room, const RoomCamera& entry);

    void Update(float seconds) override;
    bool Animating() const override { return focus_.Animating() || turnFlash_ > 0; }
    bool Draw(RoomRenderer& renderer, const LobbyView& room) const override;
    void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const override;
    bool CanReturnToLobby() const override { return state_.revision && state_.turn == 0; }
    void ApplyRoomState(const lobby::S2C_RoomState& room) override;
    bool ApplyRummikubState(const lobby::S2C_RummikubState& state) override;
    bool ApplyRummikubRack(const lobby::S2C_RummikubRack& rack) override;
    void ApplyTableLook(const lobby::S2C_PlayerLook& look) override { focus_.Apply(look); }
    std::optional<lobby::Request> Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer) override;
    void OnRejection() override;

private:
    enum class Zone { Table, Rack };
    struct Slot { Zone zone; std::size_t row, column; };

    bool Participating() const;
    bool CanEdit() const;
    bool LockedRow(std::size_t row) const;
    void Restore();
    void RefreshObjects();
    std::size_t BuildTurnIndicators(const lobby::S2C_RoomState& room, std::span<RoomObject, 4> objects) const;
    void SelectSlot(Slot slot);
    void MoveSelected(Slot slot);
    std::optional<lobby::Request> UseControl(std::size_t control);
    std::size_t TablePages() const;
    std::size_t RackPages() const;

    TableFocus focus_;
    lobby::PlayerId self_;
    float facing_;
    lobby::S2C_RummikubState state_;
    lobby::S2C_RummikubRack rack_;
    lobby::RummikubLayout draft_;
    std::vector<lobby::RummikubTile> rackDraft_;
    std::vector<RoomObject> objects_;
    std::optional<Slot> selected_;
    std::size_t tablePage_ = 0;
    std::size_t rackPage_ = 0;
    bool pending_ = false;
    float turnFlash_ = 0;
};
#endif
