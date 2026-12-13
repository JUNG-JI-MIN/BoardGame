#pragma once

#include "LobbyPackets.h"
#include "RoomRenderer.h"

#include <chrono>

class LobbyView;

enum class ScenePointer { Move, Leave, Click, Release, Cancel };

class TableFocus final {
public:
    TableFocus(std::span<const lobby::Player> players, lobby::PlayerId self, RoomCamera entry, float tableHeight,
               float tableClearance = 1.34f, bool startAtTable = false);

    void Update(float seconds);
    std::optional<lobby::C2S_TableLook> LookAtPlayer(std::size_t seat);
    std::optional<lobby::C2S_TableLook> LookAtTable();
    void Apply(const lobby::S2C_PlayerLook& look);
    void LookAtDefeated(lobby::PlayerId player);
    void ApplySeats(std::span<const lobby::Player> players);
    const RoomCamera& Camera() const { return camera_; }
    int Seat() const { return static_cast<int>(seat_); }
    std::size_t SeatCount() const { return players_.size(); }
    std::optional<std::size_t> SeatOf(lobby::PlayerId player) const;
    bool FirstPerson() const { return age_ >= 0.64f; }
    bool LookingAtTable() const { return target_ == 0; }
    bool Ready() const { return turnTime_ >= duration_; }
    bool Animating() const;
    std::span<const RoomHeadPose> HeadPoses() const { return poses_; }

private:
    std::optional<lobby::C2S_TableLook> Select(lobby::PlayerId target);
    RoomCamera Destination(lobby::PlayerId target) const;
    std::size_t Index(lobby::PlayerId id) const;
    void SetGaze(std::size_t seat, lobby::PlayerId target);

    std::vector<lobby::PlayerId> players_;
    std::vector<RoomHeadPose> poses_;
    std::vector<RoomHeadPose> targetPoses_;
    std::size_t seat_ = 0;
    lobby::PlayerId target_ = 0;
    float tabletop_;
    float tableClearance_;
    RoomCamera from_;
    RoomCamera to_;
    RoomCamera camera_;
    DirectX::XMFLOAT4 fromRotation_;
    DirectX::XMFLOAT4 toRotation_;
    float age_ = 0;
    float turnTime_ = 0;
    float duration_ = 0.80f;
};

class Scene {
public:
    virtual ~Scene() = default;
    virtual void Update(float) {}
    virtual bool Animating() const { return false; }
    virtual std::optional<std::chrono::steady_clock::time_point> NextRedraw() const { return std::nullopt; }
    virtual bool TakePanelRefresh() { return false; }
    virtual bool TracksPointer() const { return false; }
    virtual bool CapturesPointer() const { return false; }
    virtual std::optional<bool> FieldOverview() const { return std::nullopt; }
    virtual void ToggleFieldOverview() {}
    virtual void ApplyRoomState(const lobby::S2C_RoomState&) {}
    virtual bool Draw(RoomRenderer& renderer, const LobbyView& room) const = 0;
    virtual void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const = 0;
    virtual bool CanReturnToLobby() const { return false; }
    virtual bool ApplyOmokState(const lobby::S2C_OmokState&) { return false; }
    virtual bool ApplyChessState(const lobby::S2C_ChessState&) { return false; }
    virtual bool ApplyUnoState(const lobby::S2C_UnoState&) { return false; }
    virtual void ApplyUnoHand(const lobby::S2C_UnoHand&) {}
    virtual bool ApplyHalliGalliState(const lobby::S2C_HalliGalliState&) { return false; }
    virtual bool ApplyHalliGalliRejection(const lobby::S2C_HalliGalliRejected&) { return false; }
    virtual bool ApplyRummikubState(const lobby::S2C_RummikubState&) { return false; }
    virtual bool ApplyRummikubRack(const lobby::S2C_RummikubRack&) { return false; }
    virtual void ApplyTableLook(const lobby::S2C_PlayerLook&) {}
    virtual void ApplyDefeat(lobby::PlayerId) {}
    virtual std::optional<lobby::Request> Pointer(ScenePointer, POINT, const RoomRenderer&) { return std::nullopt; }
    virtual std::optional<lobby::Request> KeyDown(WPARAM) { return std::nullopt; }
    virtual bool NeedsPromotion() const { return false; }
    virtual std::optional<lobby::Request> Promote(char) { return std::nullopt; }
    virtual void OnRejection() {}

protected:
    bool DrawWorld(RoomRenderer& renderer, const LobbyView& room, const RoomCamera& camera,
                   std::optional<lobby::Game> game = {}, bool preview = false, RoomDrawLists objects = {},
                   int hiddenSeat = -1, std::span<const RoomHeadPose> poses = {}, bool showPlayerLinks = false,
                   std::span<const RoomWorldLabel> labels = {}, std::optional<RoomKeyHint> keyHint = {}) const;
};

class TableGameScene : public Scene {
public:
    void Update(float seconds) override;
    bool Animating() const override { return focus_.Animating() || turnElapsed_ < TurnSlideTime; }
    void ApplyTableLook(const lobby::S2C_PlayerLook& look) override { focus_.Apply(look); }
    std::optional<lobby::Request> KeyDown(WPARAM key) override;

protected:
    TableGameScene(const lobby::S2C_RoomState& room, const RoomCamera& entry, float tableHeight,
                   float tableClearance = 1.34f, bool startAtTable = false);
    void SetTurnPlayer(lobby::PlayerId player);
    void SetTurnSeat(std::optional<std::size_t> seat);
    std::optional<float> TurnFacing() const;
    std::size_t BuildTurnArrow(float radius, float height, std::span<RoomObject, 3> arrow) const;

    TableFocus focus_;

private:
    static constexpr float TurnSlideTime = 0.40f;
    std::optional<std::size_t> turnSeat_;
    float turnFrom_ = 0;
    float turnTo_ = 0;
    float turnElapsed_ = TurnSlideTime;
};
