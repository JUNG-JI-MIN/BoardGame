#pragma once

#include "RoomGeometry.h"
#include "Object.h"
#include "RoomPipelines.h"
#include "LobbyPackets.h"

#include <Windows.h>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

class LobbyView;
struct ID2D1RenderTarget;
struct IDWriteFactory;
using RoomCanvas = std::function<void(ID2D1RenderTarget&, IDWriteFactory&)>;

using RoomDrawLists = std::initializer_list<std::span<const RoomObject>>;

struct RoomCamera {
    DirectX::XMFLOAT3 eye;
    DirectX::XMFLOAT3 target;
    float fov = 55;
    float minimumHorizontalFov = 0;
};

struct RoomHeadPose {
    float pitch = 0;
    float yaw = 0;
};

struct RoomWorldLabel {
    DirectX::XMFLOAT3 anchor;
    std::wstring text;
    float width;
    bool highlighted = false;
};

struct RoomKeyHint {
    std::wstring_view icon;
    std::wstring_view key;
    bool enabled;
};

struct RoomWorld {
    std::span<const Object> room;
    std::span<const Object> chairs;
    std::span<const std::vector<Object>> players;
    std::span<const Object> board;
    std::span<const Object> startingPieces;
};

class RoomRenderer final {
public:
    explicit RoomRenderer(HWND viewport);
    ~RoomRenderer();

    void Resize(UINT width, UINT height);
    RoomWorld World(std::size_t capacity, std::optional<lobby::Game> game, bool preview) const;
    void BeginFrame(const LobbyView& lobby, const RoomCamera& camera, std::span<const RoomHeadPose> headPoses);
    void SetPipeline(RoomPass pass);
    void Draw(const Object& object);
    void Draw(const RoomObject& object);
    bool EndFrame(const LobbyView& lobby, int hiddenSeat, bool showPlayerLinks,
                  std::span<const RoomWorldLabel> labels = {}, std::optional<RoomKeyHint> keyHint = {});
    bool DrawCanvas(const LobbyView& lobby, const RoomCanvas& draw);
    RoomCamera Camera() const;
    std::optional<DirectX::XMFLOAT3> PointOnPlane(POINT point, float height) const;
    std::optional<std::size_t> PlayerAt(POINT point) const;

private:
    class Resources;
    std::unique_ptr<Resources> resources_;
};
