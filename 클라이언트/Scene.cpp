#include "Scene.h"
#include "LobbyScene.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace {
XMVECTOR CameraRotation(const RoomCamera& camera)
{
    const auto direction = XMLoadFloat3(&camera.target) - XMLoadFloat3(&camera.eye);
    const auto view = XMMatrixLookToLH(XMVectorZero(), direction, XMVectorSet(0, 1, 0, 0));
    return XMQuaternionRotationMatrix(XMMatrixTranspose(view));
}

RoomCamera InterpolateCamera(const RoomCamera& from, const RoomCamera& to, const XMFLOAT4& fromRotation,
                             const XMFLOAT4& toRotation, float amount)
{
    const auto rotation = XMQuaternionSlerp(XMLoadFloat4(&fromRotation), XMLoadFloat4(&toRotation), amount);
    const auto forward = XMVector3Rotate(XMVectorSet(0, 0, 1, 0), rotation);
    const auto eye = XMVectorLerp(XMLoadFloat3(&from.eye), XMLoadFloat3(&to.eye), amount);
    RoomCamera camera;
    XMStoreFloat3(&camera.eye, eye);
    XMStoreFloat3(&camera.target, eye + forward);
    camera.fov = std::lerp(from.fov, to.fov, amount);
    return camera;
}
}

TableFocus::TableFocus(std::span<const lobby::Player> players, lobby::PlayerId self, RoomCamera entry,
                       float tableHeight, float tableClearance, bool startAtTable)
    : tabletop_(tableHeight), tableClearance_(tableClearance), from_(entry), camera_(entry)
{
    for (const auto& player : players) {
        players_.push_back(player.id);
    }
    seat_ = Index(self);
    poses_.resize(players_.size());
    targetPoses_.resize(players_.size());
    for (std::size_t index = 0; index < players_.size(); ++index) {
        const auto other = std::find_if(players_.begin(), players_.end(), [&](lobby::PlayerId id) {
            return id != 0 && id != players_[index];
        });
        const auto target = startAtTable || other == players_.end() ? 0 : *other;
        SetGaze(index, target);
        if (index == seat_) target_ = target;
    }
    to_ = Destination(target_);
    XMStoreFloat4(&fromRotation_, CameraRotation(from_));
    XMStoreFloat4(&toRotation_, CameraRotation(to_));
}

std::size_t TableFocus::Index(lobby::PlayerId id) const
{
    return static_cast<std::size_t>(std::find(players_.begin(), players_.end(), id) - players_.begin());
}

std::optional<std::size_t> TableFocus::SeatOf(lobby::PlayerId player) const
{
    if (player == 0) return std::nullopt;
    const auto seat = Index(player);
    return seat < players_.size() ? std::optional{seat} : std::nullopt;
}

RoomCamera TableFocus::Destination(lobby::PlayerId target) const
{
    if (target == 0) {
        return {RoomSeatPoint(seat_, players_.size(), tabletop_ + tableClearance_, ChairDistance - 0.97f),
                RoomSeatPoint(seat_, players_.size(), tabletop_, ChairDistance - 0.19f), 76};
    }
    return {RoomSeatPoint(seat_, players_.size(), 1.65f, 0.12f),
            RoomSeatPoint(Index(target), players_.size(), 1.28f, 0.12f), 56};
}

std::optional<lobby::C2S_TableLook> TableFocus::Select(lobby::PlayerId target)
{
    if (target == target_) {
        return std::nullopt;
    }
    from_ = camera_;
    to_ = Destination(target);
    XMStoreFloat4(&fromRotation_, CameraRotation(from_));
    XMStoreFloat4(&toRotation_, CameraRotation(to_));
    target_ = target;
    SetGaze(seat_, target);
    turnTime_ = 0;
    duration_ = 0.32f;
    return lobby::C2S_TableLook{target};
}

std::optional<lobby::C2S_TableLook> TableFocus::LookAtPlayer(std::size_t seat)
{
    if (seat >= players_.size() || seat == seat_ || players_[seat] == 0) {
        return std::nullopt;
    }
    return Select(players_[seat]);
}

std::optional<lobby::C2S_TableLook> TableFocus::LookAtTable()
{
    return Select(0);
}

void TableFocus::Apply(const lobby::S2C_PlayerLook& look)
{
    const auto player = Index(look.player);
    if (player < players_.size() && player != seat_ && (look.target == 0 || Index(look.target) < players_.size())) {
        SetGaze(player, look.target);
    }
}

void TableFocus::ApplySeats(std::span<const lobby::Player> players)
{
    if (players.size() != players_.size()) return;
    for (std::size_t index = 0; index < players_.size(); ++index) {
        if (players_[index] == players[index].id) continue;
        players_[index] = players[index].id;
        poses_[index] = {};
        targetPoses_[index] = {};
        SetGaze(index, 0);
    }
    if (target_ != 0 && Index(target_) == players_.size()) Select(0);
}

void TableFocus::LookAtDefeated(lobby::PlayerId player)
{
    const auto index = Index(player);
    if (index < players_.size() && index != seat_) {
        LookAtPlayer(index);
    }
}

void TableFocus::SetGaze(std::size_t seat, lobby::PlayerId target)
{
    if (players_[seat] == 0) return;
    RoomHeadPose pose{};
    if (target == 0) {
        pose.pitch = 0.51f;
    } else {
        const auto other = RoomSeatPoint(Index(target), players_.size(), 1.24f);
        const auto source = RoomSeatPoint(seat, players_.size(), 1.24f);
        const float heading = std::atan2(other.x - source.x, other.z - source.z);
        pose.yaw = std::clamp(std::remainder(heading - RoomSeatFacing(seat, players_.size()), XM_2PI), -1.30f, 1.30f);
    }
    targetPoses_[seat] = pose;
}

bool TableFocus::Animating() const
{
    if (!Ready() || !FirstPerson()) return true;
    for (std::size_t seat = 0; seat < poses_.size(); ++seat) {
        if (poses_[seat].pitch != targetPoses_[seat].pitch || poses_[seat].yaw != targetPoses_[seat].yaw) return true;
    }
    return false;
}

void TableFocus::Update(float seconds)
{
    age_ = std::min(age_ + seconds, 0.64f);
    if (!Ready()) {
        turnTime_ = std::min(turnTime_ + seconds, duration_);
        const float t = turnTime_ / duration_;
        camera_ = InterpolateCamera(from_, to_, fromRotation_, toRotation_, t * t * (3 - 2 * t));
    }
    const float blend = 1 - std::exp(-seconds * 14);
    for (std::size_t index = 0; index < players_.size(); ++index) {
        const auto approach = [blend](float from, float to) {
            return std::abs(from - to) <= 0.001f ? to : std::lerp(from, to, blend);
        };
        poses_[index].pitch = approach(poses_[index].pitch, targetPoses_[index].pitch);
        poses_[index].yaw = approach(poses_[index].yaw, targetPoses_[index].yaw);
    }
}

TableGameScene::TableGameScene(const lobby::S2C_RoomState& room, const RoomCamera& entry, float tableHeight,
                               float tableClearance, bool startAtTable)
    : focus_(std::span(room.seats).first(room.capacity), room.self, entry, tableHeight, tableClearance, startAtTable)
{
}

void TableGameScene::Update(float seconds)
{
    focus_.Update(seconds);
    turnElapsed_ = std::min(turnElapsed_ + seconds, TurnSlideTime);
}

std::optional<lobby::Request> TableGameScene::KeyDown(WPARAM key)
{
    if (key == VK_OEM_3) return focus_.LookAtTable();
    if (key >= '1' && key <= '6') return focus_.LookAtPlayer(key - '1');
    if (key >= VK_NUMPAD1 && key <= VK_NUMPAD6) return focus_.LookAtPlayer(key - VK_NUMPAD1);
    return std::nullopt;
}

void TableGameScene::SetTurnPlayer(lobby::PlayerId player)
{
    SetTurnSeat(focus_.SeatOf(player));
}

void TableGameScene::SetTurnSeat(std::optional<std::size_t> seat)
{
    if (seat == turnSeat_) return;
    const auto current = TurnFacing();
    turnSeat_ = seat;
    if (!seat) {
        turnElapsed_ = TurnSlideTime;
        return;
    }

    const float facing = RoomSeatFacing(*seat, focus_.SeatCount());
    turnFrom_ = current ? std::remainder(*current, XM_2PI) : facing;
    turnTo_ = turnFrom_ + std::remainder(facing - turnFrom_, XM_2PI);
    turnElapsed_ = current ? 0.0f : TurnSlideTime;
}

std::optional<float> TableGameScene::TurnFacing() const
{
    if (!turnSeat_) return std::nullopt;
    const float t = turnElapsed_ / TurnSlideTime;
    return std::lerp(turnFrom_, turnTo_, t * t * (3.0f - 2.0f * t));
}

std::size_t TableGameScene::BuildTurnArrow(float radius, float height, std::span<RoomObject, 3> arrow) const
{
    const auto facing = TurnFacing();
    if (!facing) return 0;

    const float x = -radius * std::sin(*facing);
    const float z = -radius * std::cos(*facing);
    const auto& eye = focus_.Camera().eye;
    const float yaw = std::atan2(eye.x - x, eye.z - z);
    const float t = turnElapsed_ / TurnSlideTime;
    const float lift = 0.24f * t * (1 - t);
    const auto anchor = XMMatrixRotationY(yaw) * XMMatrixTranslation(x, height + lift, z);
    const auto color = *turnSeat_ == static_cast<std::size_t>(focus_.Seat())
        ? XMFLOAT4{1.0f, 0.76f, 0.33f, 1} : XMFLOAT4{0.31f, 0.84f, 0.76f, 1};
    const auto bar = [&](float offset, float y, float length, float rotation) {
        return MakeRoomObject(RoomShape::Box, RoomMaterial::Plaster,
            XMMatrixScaling(0.030f, length, 0.025f) * XMMatrixRotationZ(rotation) *
            XMMatrixTranslation(offset, y, 0) * anchor, color, 0.9f);
    };
    arrow[0] = bar(0, 0.111f, 0.150f, 0);
    arrow[1] = bar(-0.041f, 0.044f, 0.126f, XM_PIDIV4);
    arrow[2] = bar(0.041f, 0.044f, 0.126f, -XM_PIDIV4);
    return arrow.size();
}

bool Scene::DrawWorld(RoomRenderer& renderer, const LobbyView& room, const RoomCamera& camera,
                      std::optional<lobby::Game> game, bool preview, RoomDrawLists objects,
                      int hiddenSeat, std::span<const RoomHeadPose> poses, bool showPlayerLinks,
                      std::span<const RoomWorldLabel> labels, std::optional<RoomKeyHint> keyHint) const
{
    const auto* state = room.Room();
    const auto world = renderer.World(state ? state->capacity : lobby::DuelSeats, game, preview);
    renderer.BeginFrame(room, camera, poses);

    renderer.SetPipeline(RoomPass::Textured);
    for (const auto group : {world.room, world.chairs, world.board, world.startingPieces}) {
        for (const auto& object : group) renderer.Draw(object);
    }
    if (state) {
        for (const auto pass : {RoomPass::Outline, RoomPass::Toon}) {
            for (std::size_t seat = 0; seat < world.players.size(); ++seat) {
                if (static_cast<int>(seat) == hiddenSeat || state->seats[seat].id == 0) continue;
                renderer.SetPipeline(pass);
                for (const auto& object : world.players[seat]) renderer.Draw(object);
            }
        }
    }
    for (const bool transparent : {false, true}) {
        for (const auto group : objects) {
            for (const auto& object : group) {
                if ((object.tint.w < 1) != transparent) continue;
                const auto pass = transparent ? (object.toon ? RoomPass::TransparentToon : RoomPass::Transparent)
                                              : (object.toon ? RoomPass::Toon : RoomPass::Textured);
                renderer.SetPipeline(pass);
                renderer.Draw(object);
            }
        }
    }
    return renderer.EndFrame(room, hiddenSeat, showPlayerLinks, labels, keyHint);
}
