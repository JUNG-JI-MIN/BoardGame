#pragma once

#include "RoomResources.h"
#include <cstddef>
#include <iterator>

enum class RoomMaterial : std::size_t { Oak, Walnut, Planks, Brick, Plaster, Brass, Felt, Stone, Count };

struct MaterialDefinition {
    RoomMaterial slot;
    unsigned albedo, normal;
    float roughness, metalness;
};
inline constexpr MaterialDefinition RoomMaterialDefinitions[]{
    {RoomMaterial::Oak, IDR_OAK_ALBEDO, IDR_OAK_NORMAL, 0.46f, 0.0f},
    {RoomMaterial::Walnut, IDR_WALNUT_ALBEDO, IDR_WALNUT_NORMAL, 0.39f, 0.0f},
    {RoomMaterial::Planks, IDR_PLANKS_ALBEDO, IDR_PLANKS_NORMAL, 0.65f, 0.0f},
    {RoomMaterial::Brick, IDR_BRICK_ALBEDO, IDR_BRICK_NORMAL, 0.84f, 0.0f},
    {RoomMaterial::Plaster, IDR_PLASTER_ALBEDO, IDR_PLASTER_NORMAL, 0.88f, 0.0f},
    {RoomMaterial::Brass, IDR_BRASS_ALBEDO, IDR_BRASS_NORMAL, 0.30f, 0.82f},
    {RoomMaterial::Felt, IDR_FELT_ALBEDO, IDR_FELT_NORMAL, 0.94f, 0.0f},
    {RoomMaterial::Stone, IDR_STONE_ALBEDO, IDR_STONE_NORMAL, 0.27f, 0.0f},
};
static_assert(std::size(RoomMaterialDefinitions) == static_cast<std::size_t>(RoomMaterial::Count));
