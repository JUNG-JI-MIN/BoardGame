#pragma once

#include "RoomResources.h"
#include <cstddef>
#include <iterator>

enum class RoomMaterial : std::size_t {
    Oak, Walnut, Planks, Brick, Plaster, Brass, Felt, Stone,
    UnoZero, UnoOne, UnoTwo, UnoThree, UnoFour, UnoFive, UnoSix, UnoSeven, UnoLeap, UnoReverse, UnoPrism,
    UnoBack, UnoSubmit, UnoPrevious, UnoNext, UnoPass,
    UnoEight, UnoNine, UnoDrawTwo, UnoDrawFour, UnoCustom,
    UnoRuleGroup, UnoRuleAttack, UnoRuleRecycle, UnoRuleTrade, UnoRulePass, UnoRuleDetect, UnoRuleReserve, UnoRuleBlock,
    Count
};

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
    {RoomMaterial::UnoZero, IDR_PRISM_RELAY_ZERO, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoOne, IDR_PRISM_RELAY_ONE, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoTwo, IDR_PRISM_RELAY_TWO, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoThree, IDR_PRISM_RELAY_THREE, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoFour, IDR_PRISM_RELAY_FOUR, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoFive, IDR_PRISM_RELAY_FIVE, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoSix, IDR_PRISM_RELAY_SIX, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoSeven, IDR_PRISM_RELAY_SEVEN, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoLeap, IDR_PRISM_RELAY_LEAP, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoReverse, IDR_PRISM_RELAY_REVERSE, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoPrism, IDR_PRISM_RELAY_PRISM, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoBack, IDR_PRISM_RELAY_BACK, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoSubmit, IDR_PRISM_RELAY_SUBMIT, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoPrevious, IDR_PRISM_RELAY_PREVIOUS, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoNext, IDR_PRISM_RELAY_NEXT, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoPass, IDR_PRISM_RELAY_PASS, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoEight, IDR_PRISM_RELAY_EIGHT, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoNine, IDR_PRISM_RELAY_NINE, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoDrawTwo, IDR_PRISM_RELAY_DRAW_TWO, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoDrawFour, IDR_PRISM_RELAY_DRAW_FOUR, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoCustom, IDR_PRISM_RELAY_CUSTOM, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoRuleGroup, IDR_PRISM_RELAY_RULE_GROUP, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoRuleAttack, IDR_PRISM_RELAY_RULE_ATTACK, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoRuleRecycle, IDR_PRISM_RELAY_RULE_RECYCLE, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoRuleTrade, IDR_PRISM_RELAY_RULE_TRADE, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoRulePass, IDR_PRISM_RELAY_RULE_PASS, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoRuleDetect, IDR_PRISM_RELAY_RULE_DETECT, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoRuleReserve, IDR_PRISM_RELAY_RULE_RESERVE, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
    {RoomMaterial::UnoRuleBlock, IDR_PRISM_RELAY_RULE_BLOCK, IDR_PRISM_RELAY_NORMAL, 0.74f, 0.0f},
};
static_assert(std::size(RoomMaterialDefinitions) == static_cast<std::size_t>(RoomMaterial::Count));
