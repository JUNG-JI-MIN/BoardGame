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

class RummikubScene final : public TableGameScene {
public:
    RummikubScene(const lobby::S2C_RoomState& room, const RoomCamera& entry);

    void Update(float seconds) override;
    bool Animating() const override {
        return !fieldOverview_ && (TableGameScene::Animating() || turnFlash_ > 0 || (drag_ && drag_->pageStep != 0));
    }
    std::optional<std::chrono::steady_clock::time_point> NextRedraw() const override;
    bool TracksPointer() const override { return CapturesPointer(); }
    bool CapturesPointer() const override { return drag_.has_value(); }
    std::optional<bool> FieldOverview() const override { return fieldOverview_; }
    void ToggleFieldOverview() override;
    std::optional<lobby::Request> KeyDown(WPARAM key) override;
    bool Draw(RoomRenderer& renderer, const LobbyView& room) const override;
    void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const override;
    bool CanReturnToLobby() const override { return state_.revision && state_.turn == 0; }
    void ApplyRoomState(const lobby::S2C_RoomState& room) override;
    bool ApplyRummikubState(const lobby::S2C_RummikubState& state) override;
    bool ApplyRummikubRack(const lobby::S2C_RummikubRack& rack) override;
    std::optional<lobby::Request> Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer) override;
    void OnRejection() override;

private:
    enum class Zone { Table, Rack };
    enum class RackOrder { Color, Number };
    struct Slot {
        Zone zone;
        std::size_t row, column;
        bool operator==(const Slot&) const = default;
    };
    struct Drag {
        Slot source;
        lobby::RummikubTile tile;
        int pageStep = 0;
        float pageDelay = 0;
    };

    struct RecentDraw {
        lobby::RummikubTile tile;
        std::chrono::steady_clock::time_point expires;
    };

    bool Participating() const;
    bool CanEdit() const;
    bool CanSortRack() const;
    bool LockedRow(std::size_t row) const;
    void Restore();
    void SortRack();
    void RefreshObjects();
    std::size_t BuildTurnIndicators(std::span<RoomObject, 4> objects) const;
    std::optional<DirectX::XMFLOAT3> LocalPoint(const RoomRenderer& renderer, POINT point, float height) const;
    std::optional<Slot> SlotAt(const DirectX::XMFLOAT3& local) const;
    std::optional<lobby::RummikubTile> TileAt(Slot slot) const;
    bool CanDrop(Slot destination) const;
    void MoveTile(Slot source, Slot destination);
    void UpdateDrag(POINT point, const RoomRenderer& renderer);
    std::optional<lobby::Request> UseControl(std::size_t control);
    std::size_t TablePages() const;

    lobby::PlayerId self_;
    float facing_;
    lobby::S2C_RummikubState state_;
    lobby::S2C_RummikubRack rack_;
    lobby::RummikubLayout draft_;
    std::vector<lobby::RummikubTile> rackDraft_;
    std::vector<RecentDraw> recentDraws_;
    std::vector<RoomObject> objects_;
    std::optional<Drag> drag_;
    std::vector<RoomObject> dragObjects_;
    std::size_t tablePage_ = 0;
    RackOrder rackOrder_ = RackOrder::Color;
    bool pending_ = false;
    bool fieldOverview_ = false;
    float turnFlash_ = 0;
};
#endif
