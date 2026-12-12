// From the Tools directory in a Visual Studio x64 developer shell:
// cl /nologo /O2 /EHsc /std:c++20 /DNOMINMAX BakeRoomShadows.cpp ..\클라이언트\RoomGeometry.cpp
// BakeRoomShadows.exe ..\Models\RoomShadows.bin
#include "../클라이언트/RoomGeometry.h"
#include "../클라이언트/RoomShadowData.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

using namespace DirectX;
using namespace room_shadows;

namespace {
constexpr int FaceSize = 192;
constexpr float NoHit = std::numeric_limits<float>::infinity();

struct Blocker {
    XMFLOAT4X4 inverse;
    RoomShape shape;
};

struct LightBlocker {
    const Blocker& blocker;
    XMFLOAT3 origin;
};

std::vector<Blocker> Blockers(const std::vector<RoomObject>& objects)
{
    std::vector<Blocker> result;
    for (const auto& object : objects) {
        if (object.seat >= 0 || !object.castsShadow) continue;
        Blocker blocker{{}, object.mesh.shape};
        XMStoreFloat4x4(&blocker.inverse, XMMatrixInverse(nullptr, XMLoadFloat4x4(&object.world)));
        result.push_back(blocker);
    }
    return result;
}

bool IntersectSlab(float origin, float direction, float& near, float& far)
{
    if (std::abs(direction) < 1e-7f) return std::abs(origin) <= 0.5f;
    const float inverse = 1.0f / direction;
    const float first = (-0.5f - origin) * inverse;
    const float second = (0.5f - origin) * inverse;
    near = std::max(near, std::min(first, second));
    far = std::min(far, std::max(first, second));
    return near <= far;
}

float Hit(const LightBlocker& object, XMVECTOR ray, float closest)
{
    XMFLOAT3 direction;
    XMStoreFloat3(&direction, XMVector3TransformNormal(ray, XMLoadFloat4x4(&object.blocker.inverse)));
    const auto& origin = object.origin;
    float near = 0;
    float far = closest;
    if (!IntersectSlab(origin.y, direction.y, near, far) ||
        !IntersectSlab(origin.x, direction.x, near, far) ||
        !IntersectSlab(origin.z, direction.z, near, far)) {
        return closest;
    }
    if (object.blocker.shape == RoomShape::Cylinder) {
        const float a = direction.x * direction.x + direction.z * direction.z;
        const float b = origin.x * direction.x + origin.z * direction.z;
        const float c = origin.x * origin.x + origin.z * origin.z - 0.25f;
        if (a < 1e-12f) return c <= 0 ? near : closest;
        const float discriminant = b * b - a * c;
        if (discriminant < 0) return closest;
        const float root = std::sqrt(discriminant);
        near = std::max(near, (-b - root) / a);
        far = std::min(far, (-b + root) / a);
    }
    return near <= far ? near : closest;
}

using Cube = std::vector<float>;

std::size_t Offset(int face, int x, int y)
{
    return static_cast<std::size_t>((face * FaceSize + y) * FaceSize + x);
}

Cube BakeDepth(const std::vector<Blocker>& objects, XMFLOAT3 light)
{
    std::vector<LightBlocker> blockers;
    for (const auto& object : objects) {
        XMFLOAT3 origin;
        XMStoreFloat3(&origin, XMVector3TransformCoord(XMLoadFloat3(&light), XMLoadFloat4x4(&object.inverse)));
        blockers.push_back({object, origin});
    }
    Cube cube(6 * FaceSize * FaceSize, NoHit);
    for (int face = 0; face < 6; ++face) {
        for (int y = 0; y < FaceSize; ++y) {
            const float v = 2 * (static_cast<float>(y) + 0.5f) / FaceSize - 1;
            for (int x = 0; x < FaceSize; ++x) {
                const float u = 2 * (static_cast<float>(x) + 0.5f) / FaceSize - 1;
                const float sign = (face & 1) != 0 ? -1.0f : 1.0f;
                const XMVECTOR ray = face < 2 ? XMVectorSet(sign, u, v, 0)
                    : face < 4 ? XMVectorSet(u, sign, v, 0) : XMVectorSet(u, v, sign, 0);
                float closest = NoHit;
                for (const auto& object : blockers) closest = Hit(object, ray, closest);
                cube[Offset(face, x, y)] = closest;
            }
        }
    }
    return cube;
}

bool Lit(const Cube& cube, XMFLOAT3 delta)
{
    const float x = std::abs(delta.x);
    const float y = std::abs(delta.y);
    const float z = std::abs(delta.z);
    const float major = std::max({x, y, z});
    if (major < 0.001f) return true;
    const int face = major == x ? (delta.x < 0 ? 1 : 0)
                   : major == y ? (delta.y < 0 ? 3 : 2) : (delta.z < 0 ? 5 : 4);
    const auto pixel = [major](float coordinate) {
        return std::clamp(static_cast<int>((coordinate / major + 1) * (FaceSize / 2)), 0, FaceSize - 1);
    };
    const int u = pixel(face < 2 ? delta.y : delta.x);
    const int v = pixel(face < 4 ? delta.z : delta.y);
    return major <= cube[Offset(face, u, v)] + 0.037f;
}

std::vector<std::uint8_t> BakeVisibility(const std::vector<Blocker>& objects)
{
    constexpr std::array<XMFLOAT2, 5> offsets{{{0, 0}, {0.12f, 0}, {-0.12f, 0}, {0, 0.12f}, {0, -0.12f}}};
    std::vector<std::uint8_t> counts(VolumeBytes);
    for (const auto& offset : offsets) {
        const XMFLOAT3 light{Lamp.x + offset.x, Lamp.y, Lamp.z + offset.y};
        const auto cube = BakeDepth(objects, light);
        std::size_t index = 0;
        for (std::uint32_t z = 0; z < Depth; ++z) {
            const float dz = Origin.z + (static_cast<float>(z) + 0.5f) * Extent.z / Depth - light.z;
            for (std::uint32_t y = 0; y < Height; ++y) {
                const float dy = Origin.y + (static_cast<float>(y) + 0.5f) * Extent.y / Height - light.y;
                for (std::uint32_t x = 0; x < Width; ++x) {
                    const float dx = Origin.x + (static_cast<float>(x) + 0.5f) * Extent.x / Width - light.x;
                    if (Lit(cube, {dx, dy, dz})) ++counts[index];
                    ++index;
                }
            }
        }
    }
    for (auto& count : counts) count = static_cast<std::uint8_t>(count * 255 / offsets.size());
    return counts;
}
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2) {
        std::cerr << "Usage: BakeRoomShadows <output.bin>\n";
        return 1;
    }
    std::ofstream output(std::filesystem::path(argv[1]), std::ios::binary);
    if (!output) return 1;
    output.write(reinterpret_cast<const char*>(Header.data()), sizeof(Header));
    const auto room = Blockers(MakeRoomObjects());
    for (unsigned capacity = MinSeats; capacity <= MaxSeats; ++capacity) {
        auto objects = room;
        const auto chairs = Blockers(MakeSeatObjects(capacity));
        objects.insert(objects.end(), chairs.begin(), chairs.end());
        const auto visibility = BakeVisibility(objects);
        output.write(reinterpret_cast<const char*>(visibility.data()), visibility.size());
        std::cout << "Baked " << capacity << " seats\n";
    }
    output.close();
    return output ? 0 : 1;
}
