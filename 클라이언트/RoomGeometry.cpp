#include "RoomGeometry.h"

#include <array>
#include <cmath>

using namespace DirectX;

RoomMeshData MakeBoxMesh()
{
    RoomMeshData mesh;
    const auto face = [&](XMFLOAT3 normal, XMFLOAT3 right, XMFLOAT3 up) {
        const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
        for (const XMFLOAT2 uv : std::array<XMFLOAT2, 4>{{{0, 1}, {0, 0}, {1, 0}, {1, 1}}}) {
            const float u = uv.x - 0.5f;
            const float v = 0.5f - uv.y;
            mesh.vertices.push_back({{normal.x * 0.5f + right.x * u + up.x * v,
                                      normal.y * 0.5f + right.y * u + up.y * v,
                                      normal.z * 0.5f + right.z * u + up.z * v}, normal, uv});
        }
        mesh.indices.insert(mesh.indices.end(), {first, first + 3, first + 2, first, first + 2, first + 1});
    };
    face({0, 0, 1}, {1, 0, 0}, {0, 1, 0});
    face({0, 0, -1}, {-1, 0, 0}, {0, 1, 0});
    face({1, 0, 0}, {0, 0, -1}, {0, 1, 0});
    face({-1, 0, 0}, {0, 0, 1}, {0, 1, 0});
    face({0, 1, 0}, {1, 0, 0}, {0, 0, -1});
    face({0, -1, 0}, {1, 0, 0}, {0, 0, 1});
    return mesh;
}

RoomMeshData MakeCylinderMesh()
{
    constexpr std::uint32_t segments = 64;
    RoomMeshData mesh;
    for (std::uint32_t segment = 0; segment <= segments; ++segment) {
        const float u = static_cast<float>(segment) / static_cast<float>(segments);
        const float angle = u * XM_2PI;
        const float x = std::cos(angle);
        const float z = std::sin(angle);
        mesh.vertices.push_back({{x * 0.5f, -0.5f, z * 0.5f}, {x, 0, z}, {u, 1}});
        mesh.vertices.push_back({{x * 0.5f, 0.5f, z * 0.5f}, {x, 0, z}, {u, 0}});
        if (segment < segments) {
            const auto first = segment * 2;
            mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 3, first, first + 3, first + 2});
        }
    }
    for (const float sign : {-1.0f, 1.0f}) {
        const auto center = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({{0, sign * 0.5f, 0}, {0, sign, 0}, {0.5f, 0.5f}});
        for (std::uint32_t segment = 0; segment <= segments; ++segment) {
            const float angle = XM_2PI * static_cast<float>(segment) / static_cast<float>(segments);
            const float x = std::cos(angle) * 0.5f;
            const float z = std::sin(angle) * 0.5f;
            mesh.vertices.push_back({{x, sign * 0.5f, z}, {0, sign, 0}, {x + 0.5f, z + 0.5f}});
            if (segment < segments) {
                const auto rim = center + 1 + segment;
                if (sign > 0) {
                    mesh.indices.insert(mesh.indices.end(), {center, rim + 1, rim});
                } else {
                    mesh.indices.insert(mesh.indices.end(), {center, rim, rim + 1});
                }
            }
        }
    }
    return mesh;
}

RoomMeshData MakeSphereMesh()
{
    constexpr std::uint32_t rings = 12;
    constexpr std::uint32_t segments = 24;
    RoomMeshData mesh;
    for (std::uint32_t ring = 0; ring <= rings; ++ring) {
        const float v = static_cast<float>(ring) / rings;
        const float height = std::cos(v * XM_PI);
        const float radius = std::sin(v * XM_PI);
        for (std::uint32_t segment = 0; segment <= segments; ++segment) {
            const float u = static_cast<float>(segment) / segments;
            const XMFLOAT3 normal{radius * std::cos(u * XM_2PI), height, radius * std::sin(u * XM_2PI)};
            mesh.vertices.push_back({{normal.x * 0.5f, normal.y * 0.5f, normal.z * 0.5f}, normal, {u, v}});
            if (ring < rings && segment < segments) {
                const auto first = ring * (segments + 1) + segment;
                const auto next = first + segments + 1;
                mesh.indices.insert(mesh.indices.end(), {first, first + 1, next, first + 1, next + 1, next});
            }
        }
    }
    return mesh;
}

RoomObject MakeRoomObject(RoomShape shape, RoomMaterial material, CXMMATRIX world, XMFLOAT4 tint, float emission)
{
    RoomObject object{};
    XMStoreFloat4x4(&object.world, world);
    XMStoreFloat4x4(&object.normal, XMMatrixTranspose(XMMatrixInverse(nullptr, world)));
    object.tint = tint;
    object.surface = {1, 1, 0, emission};
    object.mesh = {shape};
    object.material = material;
    object.seat = -1;
    return object;
}

float RoomSeatFacing(std::size_t seat, std::size_t count)
{
    if (seat < 2) {
        return -XM_PI * static_cast<float>(seat);
    }
    const std::size_t extra = seat - 2;
    const std::size_t observers = count - 2;
    const std::size_t onThisSide = (observers + (extra % 2 == 0 ? 1 : 0)) / 2;
    return (extra % 2 == 0 ? -XM_PI : XM_PI) *
           static_cast<float>(extra / 2 + 1) / static_cast<float>(onThisSide + 1);
}

XMFLOAT3 RoomSeatPoint(std::size_t seat, std::size_t count, float height, float forward)
{
    const float facing = RoomSeatFacing(seat, count);
    const float distance = forward - ChairDistance;
    return {distance * std::sin(facing), height, distance * std::cos(facing)};
}

namespace {
using Material = RoomMaterial;

void Add(std::vector<RoomObject>& objects, RoomShape shape, Material material,
         XMFLOAT3 position, XMFLOAT3 scale, XMFLOAT2 uv = {1, 1}, float metal = 0,
         XMFLOAT4 tint = {1, 1, 1, 1}, float emission = 0, bool castsShadow = true,
         int seat = -1, XMMATRIX parent = XMMatrixIdentity())
{
    const auto world = XMMatrixScaling(scale.x, scale.y, scale.z) *
                       XMMatrixTranslation(position.x, position.y, position.z) * parent;
    RoomObject object{};
    XMStoreFloat4x4(&object.world, world);
    XMStoreFloat4x4(&object.normal, XMMatrixTranspose(XMMatrixInverse(nullptr, world)));
    object.tint = tint;
    object.surface = {uv.x, uv.y, metal, emission};
    object.mesh = {shape};
    object.material = material;
    object.seat = seat;
    object.castsShadow = castsShadow;
    objects.push_back(object);
}

void AddChair(std::vector<RoomObject>& objects, int seat, std::size_t count)
{
    const auto position = RoomSeatPoint(static_cast<std::size_t>(seat), count, 0);
    const auto pose = XMMatrixRotationY(RoomSeatFacing(static_cast<std::size_t>(seat), count)) *
                      XMMatrixTranslation(position.x, position.y, position.z);
    const auto wood = [&](XMFLOAT3 at, XMFLOAT3 size) {
        Add(objects, RoomShape::Box, Material::Walnut, at, size, {1, 1}, 0, {1, 1, 1, 1}, 0, true, -1, pose);
    };
    for (float x : {-0.24f, 0.24f}) {
        wood({x, 0.25f, 0.23f}, {0.08f, 0.50f, 0.08f});
        wood({x, 0.49f, -0.25f}, {0.08f, 0.98f, 0.08f});
    }
    wood({0, 0.47f, 0}, {0.59f, 0.11f, 0.58f});
    wood({0, 0.84f, -0.25f}, {0.54f, 0.23f, 0.10f});
    wood({0, 0.68f, -0.25f}, {0.52f, 0.07f, 0.09f});
    Add(objects, RoomShape::Box, Material::Felt, {0, 0.54f, 0.015f}, {0.52f, 0.05f, 0.50f},
        {1, 1}, 0, {0.80f, 0.92f, 0.90f, 1}, 0, true, -1, pose);

    const XMFLOAT4 jacket = seat == 0 ? XMFLOAT4{0.12f, 0.45f, 0.40f, 1}
                                      : XMFLOAT4{0.47f, 0.18f, 0.33f, 1};
    const XMFLOAT4 skin = seat == 0 ? XMFLOAT4{0.83f, 0.49f, 0.33f, 1}
                                    : XMFLOAT4{0.54f, 0.30f, 0.20f, 1};
    const XMFLOAT4 dark{0.085f, 0.07f, 0.11f, 1};
    const auto part = [&](XMFLOAT3 at, XMFLOAT3 size, XMFLOAT4 color, bool head = false) {
        Add(objects, RoomShape::Box, Material::Plaster, at, size, {1, 1}, 0, color, 0, true, seat, pose);
        objects.back().head = head;
    };
    part({0, 0.80f, 0.01f}, {0.43f, 0.46f, 0.32f}, jacket);
    part({0, 1.05f, 0.015f}, {0.15f, 0.12f, 0.14f}, skin);
    part({0, 1.24f, 0.02f}, {0.37f, 0.34f, 0.34f}, skin, true);
    part({0, 1.43f, 0}, {0.40f, 0.11f, 0.37f}, dark, true);
    if (seat == 1) {
        part({0.13f, 1.49f, -0.06f}, {0.15f, 0.10f, 0.19f}, dark, true);
    }
    for (float x : {-0.115f, 0.115f}) {
        part({x, 0.58f, 0.22f}, {0.18f, 0.16f, 0.43f}, dark);
        part({x, 0.32f, 0.40f}, {0.16f, 0.42f, 0.16f}, dark);
        part({x, 0.10f, 0.46f}, {0.19f, 0.12f, 0.27f}, dark);
    }
    for (float x : {-0.28f, 0.28f}) {
        part({x, 0.94f, 0.02f}, {0.14f, 0.19f, 0.16f}, jacket);
        part({x, 0.85f, 0.17f}, {0.13f, 0.12f, 0.21f}, jacket);
        part({x, 0.85f, 0.31f}, {0.115f, 0.105f, 0.12f}, skin);
    }
    for (float x : {-0.079f, 0.079f}) {
        part({x, 1.26f, 0.192f}, {0.041f, 0.045f, 0.014f}, dark, true);
    }
}
}

std::vector<RoomObject> MakeRoomObjects()
{
    using Shape = RoomShape;
    std::vector<RoomObject> objects;
    Add(objects, Shape::Box, Material::Planks, {0, -0.09f, 0}, {11, 0.18f, 11}, {3, 3});
    Add(objects, Shape::Box, Material::Plaster, {0, 3.56f, 0}, {11, 0.16f, 11}, {3, 3});
    for (float angle : {0.0f, XM_PIDIV2, XM_PI, XM_PI + XM_PIDIV2}) {
        const auto wall = XMMatrixRotationY(angle);
        const auto addWall = [&](Material material, XMFLOAT3 at, XMFLOAT3 size, XMFLOAT2 tile) {
            Add(objects, Shape::Box, material, at, size, tile, 0, {1, 1, 1, 1}, 0, true, -1, wall);
        };
        addWall(Material::Brick, {0, 1.76f, 5.15f}, {10.5f, 3.55f, 0.18f}, {5, 2});
        addWall(Material::Walnut, {0, 0.48f, 5.03f}, {10.25f, 0.92f, 0.12f}, {8, 1});
        addWall(Material::Oak, {0, 0.97f, 4.99f}, {10.25f, 0.10f, 0.20f}, {1, 6});
        for (float x : {-3.45f, 0.0f, 3.45f}) {
            addWall(Material::Walnut, {x, 2.25f, 4.98f}, {0.16f, 2.44f, 0.22f}, {1, 2});
        }
    }
    for (float x : {-3.0f, 0.0f, 3.0f}) {
        Add(objects, Shape::Box, Material::Walnut, {x, 3.37f, 0}, {0.22f, 0.25f, 10.25f}, {1, 5});
    }
    Add(objects, Shape::Box, Material::Walnut, {-2.20f, 0.58f, 4.67f}, {2.03f, 1.16f, 0.52f}, {2, 1});
    Add(objects, Shape::Box, Material::Oak, {-2.20f, 1.18f, 4.64f}, {2.13f, 0.09f, 0.59f}, {2, 1});
    for (const float x : {-2.72f, -1.67f}) {
        Add(objects, Shape::Box, Material::Oak, {x, 0.66f, 4.395f}, {0.88f, 0.83f, 0.05f}, {1, 2});
        Add(objects, Shape::Box, Material::Brass, {x, 0.80f, 4.355f}, {0.13f, 0.045f, 0.03f}, {1, 1}, 0.74f);
    }
    Add(objects, Shape::Cylinder, Material::Brass, {-2.83f, 1.36f, 4.62f}, {0.31f, 0.28f, 0.31f}, {2, 1}, 0.67f);
    Add(objects, Shape::Cylinder, Material::Brass, {-2.26f, 1.30f, 4.72f}, {0.22f, 0.16f, 0.22f}, {1, 1}, 0.72f);

    Add(objects, Shape::Cylinder, Material::Walnut, {0, 0.08f, 0}, {0.95f, 0.16f, 0.95f});
    Add(objects, Shape::Cylinder, Material::Brass, {0, 0.18f, 0}, {0.76f, 0.05f, 0.76f}, {2, 1}, 0.76f);
    Add(objects, Shape::Cylinder, Material::Walnut, {0, 0.50f, 0}, {0.42f, 0.64f, 0.42f}, {2, 1});
    Add(objects, Shape::Cylinder, Material::Oak, {0, 0.86f, 0}, {2.91f, 0.19f, 2.91f});
    Add(objects, Shape::Cylinder, Material::Brass, {0, 0.91f, 0}, {2.93f, 0.021f, 2.93f}, {3, 1}, 0.74f);
    Add(objects, Shape::Cylinder, Material::Oak, {0, 0.96f, 0}, {2.87f, 0.05f, 2.87f});
    Add(objects, Shape::Cylinder, Material::Brass, {0, 0.990f, 0}, {2.39f, 0.012f, 2.39f}, {2, 1}, 0.72f);
    Add(objects, Shape::Cylinder, Material::Felt, {0, 0.999f, 0}, {2.35f, 0.015f, 2.35f}, {2, 2});

    Add(objects, Shape::Cylinder, Material::Brass, {0, 3.27f, 0}, {0.062f, 0.50f, 0.062f},
        {1, 1}, 0.70f, {1, 1, 1, 1}, 0, false);
    Add(objects, Shape::Cylinder, Material::Brass, {0, 3.02f, 0}, {0.70f, 0.20f, 0.70f},
        {1, 1}, 0.70f, {1, 1, 1, 1}, 0, false);
    Add(objects, Shape::Cylinder, Material::Plaster, {0, 2.915f, 0}, {0.58f, 0.025f, 0.58f},
        {1, 1}, 0, {1, 0.61f, 0.27f, 1}, 2.7f, false);
    return objects;
}

std::vector<RoomObject> MakeSeatObjects(std::size_t count)
{
    std::vector<RoomObject> seats;
    for (std::size_t index = 0; index < count; ++index) {
        AddChair(seats, static_cast<int>(index), count);
    }
    return seats;
}
