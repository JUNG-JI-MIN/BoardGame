#pragma once

#include "RoomMaterials.h"

#include <DirectXMath.h>
#include <cstdint>
#include <vector>

struct RoomVertex {
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT2 uv;
};

struct RoomMeshData {
    std::vector<RoomVertex> vertices;
    std::vector<std::uint32_t> indices;
};

enum class RoomShape { Box, Cylinder, Sphere, Asset };

struct RoomMeshRef {
    RoomShape shape;
    std::uint16_t resource = 0;
    std::uint16_t index = 0;
};

struct RoomObject {
    DirectX::XMFLOAT4X4 world;
    DirectX::XMFLOAT4X4 normal;
    DirectX::XMFLOAT4 tint;
    DirectX::XMFLOAT4 surface;
    RoomMeshRef mesh;
    RoomMaterial material;
    int seat;
    bool castsShadow;
    bool toon = false;
    bool head = false;
};

inline constexpr float ChairDistance = 2.02f;
float RoomSeatFacing(std::size_t seat, std::size_t count);
DirectX::XMFLOAT3 RoomSeatPoint(std::size_t seat, std::size_t count, float height, float forward = 0);
RoomMeshData MakeBoxMesh();
RoomMeshData MakeCylinderMesh();
RoomMeshData MakeSphereMesh();
std::vector<RoomObject> MakeRoomObjects();
std::vector<RoomObject> MakeSeatObjects(std::size_t count);
RoomObject MakeRoomObject(RoomShape shape, RoomMaterial material, DirectX::CXMMATRIX world,
                          DirectX::XMFLOAT4 tint = {1, 1, 1, 1}, float emission = 0);
