#pragma once

#include "Scene.h"

const std::vector<RoomObject>& OmokBoardPreview();

namespace omok {
class Match final {
public:
    explicit Match(std::uint8_t rules) : rules_(rules) {}
    const lobby::S2C_OmokState& State() const { return state_; }
    std::optional<lobby::Error> Place(lobby::Stone player, int x, int z);

private:
    std::uint8_t rules_;
    lobby::S2C_OmokState state_;
};
}

class OmokScene final : public Scene {
public:
    OmokScene(const lobby::S2C_RoomState& room, const RoomCamera& entryCamera);

    void Update(float seconds) override;
    bool Animating() const override { return animatedCell_ >= 0 || focus_.Animating(); }
    bool TracksPointer() const override { return true; }
    bool Draw(RoomRenderer& renderer, const LobbyView& room) const override;
    void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const override;
    bool CanReturnToLobby() const override { return state_.turn == lobby::Stone::Empty; }
    bool ApplyOmokState(const lobby::S2C_OmokState& state) override;
    void ApplyTableLook(const lobby::S2C_PlayerLook& look) override { focus_.Apply(look); }
    void ApplyDefeat(lobby::PlayerId player) override { focus_.LookAtDefeated(player); }
    std::optional<lobby::Request> Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer) override;
    void OnRejection() override { pending_.reset(); }

private:
    DirectX::XMFLOAT3 HeldStone() const;
    std::optional<POINT> Intersection(const RoomRenderer& renderer) const;
    void RefreshStones();

    TableFocus focus_;
    lobby::Stone color_;
    bool spectator_;
    std::optional<POINT> pointer_;
    std::optional<int> pending_;
    int animatedCell_ = -1;
    DirectX::XMFLOAT3 handStart_{};
    float placement_ = 0;
    lobby::S2C_OmokState state_;
    std::vector<RoomObject> stones_;
};
