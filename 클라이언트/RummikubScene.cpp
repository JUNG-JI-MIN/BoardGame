#include "RummikubScene.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace {
using lobby::RummikubTile;

constexpr int Numbers = 13;
constexpr int Colors = 4;
constexpr int RegularTiles = 2 * Numbers * Colors;
constexpr int OpeningScore = 30;
constexpr int OpeningRackSize = 14;

bool Joker(RummikubTile tile) { return tile >= RegularTiles; }
int Value(RummikubTile tile) { return tile % Numbers + 1; }
int Color(RummikubTile tile) { return tile / Numbers % Colors; }
int Penalty(RummikubTile tile) { return Joker(tile) ? 30 : Value(tile); }

int MeldScore(const std::vector<RummikubTile>& meld)
{
    if (meld.size() < 3 || meld.size() > lobby::RummikubMeldLimit) return 0;
    const auto natural = std::find_if(meld.begin(), meld.end(), [](auto tile) { return !Joker(tile); });
    if (natural == meld.end()) return 0;

    const int length = static_cast<int>(meld.size());
    const int first = Value(*natural) - static_cast<int>(natural - meld.begin());
    const int color = Color(*natural);
    const int value = Value(*natural);
    bool run = first >= 1 && first + length - 1 <= Numbers;
    bool group = length <= Colors;
    std::array<bool, Colors> usedColors{};
    for (int position = 0; position < length; ++position) {
        const auto tile = meld[position];
        if (Joker(tile)) continue;
        const int tileColor = Color(tile);
        run &= tileColor == color && Value(tile) == first + position;
        group &= Value(tile) == value && !usedColors[tileColor];
        usedColors[tileColor] = true;
    }
    // An ambiguous joker meld takes the higher of its valid scores.
    const int runScore = run ? length * (2 * first + length - 1) / 2 : 0;
    const int groupScore = group ? length * value : 0;
    return std::max(runScore, groupScore);
}
}

rummikub::Match::Match(std::span<const lobby::Player> seats, std::mt19937& random)
    : pool_(lobby::RummikubTileCount)
{
    for (const auto& seat : seats.first(std::min<std::size_t>(seats.size(), lobby::RummikubSeats))) {
        if (seat.id != 0) state_.players[playerCount_++].id = seat.id;
    }
    if (playerCount_ < lobby::DuelSeats) throw std::invalid_argument("Rummikub needs at least two players");
    std::iota(pool_.begin(), pool_.end(), RummikubTile{0});
    std::shuffle(pool_.begin(), pool_.end(), random);
    for (std::size_t player = 0; player < playerCount_; ++player) {
        auto& rack = racks_[player].tiles;
        rack.assign(pool_.end() - OpeningRackSize, pool_.end());
        pool_.resize(pool_.size() - OpeningRackSize);
    }
    state_.turn = state_.players.front().id;
    Publish();
}

std::size_t rummikub::Match::PlayerIndex(lobby::PlayerId id) const
{
    const auto begin = state_.players.begin();
    const auto end = begin + playerCount_;
    return static_cast<std::size_t>(std::find_if(begin, end, [id](const auto& seat) { return seat.id == id; }) - begin);
}

const lobby::S2C_RummikubRack* rummikub::Match::RackFor(lobby::PlayerId id) const
{
    const auto index = PlayerIndex(id);
    return index < playerCount_ ? &racks_[index] : nullptr;
}

std::optional<lobby::Error> rummikub::Match::CheckTurn(std::size_t player, std::uint32_t revision) const
{
    using lobby::Error;
    if (player >= playerCount_) return Error::SpectatorCannotMove;
    if (state_.turn == 0) return Error::GameNotPlaying;
    if (revision != state_.revision) return Error::RummikubStale;
    if (state_.players[player].id != state_.turn) return Error::WrongTurn;
    return std::nullopt;
}

void rummikub::Match::Advance(std::size_t player)
{
    state_.turn = state_.players[(player + 1) % playerCount_].id;
}

void rummikub::Match::SettleEmptyPool()
{
    state_.turn = 0;
    int best = (std::numeric_limits<int>::max)();
    for (std::size_t player = 0; player < playerCount_; ++player) {
        const auto& rack = racks_[player].tiles;
        const int points = std::accumulate(rack.begin(), rack.end(), 0,
                                           [](int sum, RummikubTile tile) { return sum + Penalty(tile); });
        if (points < best) {
            best = points;
            state_.winner = state_.players[player].id;
        } else if (points == best) {
            state_.winner = 0;
        }
    }
}

void rummikub::Match::Publish()
{
    ++state_.revision;
    state_.poolCount = static_cast<std::uint8_t>(pool_.size());
    for (std::size_t index = 0; index < playerCount_; ++index) {
        auto& rack = racks_[index];
        rack.revision = state_.revision;
        state_.players[index].rackCount = static_cast<std::uint8_t>(rack.tiles.size());
    }
}

std::optional<lobby::Error> rummikub::Match::Draw(lobby::PlayerId id, std::uint32_t revision)
{
    const auto player = PlayerIndex(id);
    if (const auto error = CheckTurn(player, revision)) return error;
    if (!pool_.empty()) {
        racks_[player].tiles.push_back(pool_.back());
        pool_.pop_back();
        passes_ = 0;
        Advance(player);
    } else if (++passes_ == playerCount_) {
        SettleEmptyPool();
    } else {
        Advance(player);
    }
    Publish();
    return std::nullopt;
}

std::optional<lobby::Error> rummikub::Match::Submit(lobby::PlayerId id, const lobby::C2S_RummikubSubmit& request)
{
    using lobby::Error;
    const auto player = PlayerIndex(id);
    if (const auto error = CheckTurn(player, request.revision)) return error;
    const auto& table = request.table;
    auto& rack = racks_[player];
    const auto existing = state_.table.size();
    if (table.size() > lobby::RummikubTileCount / 3) return Error::RummikubLayout;
    if (!rack.opened && (table.size() < existing ||
        !std::equal(state_.table.begin(), state_.table.end(), table.begin()))) {
        return Error::RummikubOpening;
    }

    enum class Source { Unavailable, Public, Rack };
    std::array<Source, lobby::RummikubTileCount> source{};
    std::array<bool, lobby::RummikubTileCount> used{};
    for (const auto& meld : state_.table) {
        for (const auto tile : meld) source[tile] = Source::Public;
    }
    for (const auto tile : rack.tiles) source[tile] = Source::Rack;

    int openingPoints = 0;
    std::size_t added = 0;
    for (std::size_t index = 0; index < table.size(); ++index) {
        const auto& meld = table[index];
        if (meld.size() < 3 || meld.size() > lobby::RummikubMeldLimit) return Error::RummikubLayout;
        for (const auto tile : meld) {
            if (tile >= source.size() || used[tile] || source[tile] == Source::Unavailable) {
                return Error::RummikubLayout;
            }
            used[tile] = true;
            added += source[tile] == Source::Rack;
        }
        const int score = MeldScore(meld);
        if (score == 0) return Error::RummikubLayout;
        if (index >= existing) openingPoints += score;
    }
    for (const auto& meld : state_.table) {
        for (const auto tile : meld) {
            if (!used[tile]) return Error::RummikubLayout;
        }
    }
    if (added == 0) return Error::RummikubOwnTile;
    if (!rack.opened && openingPoints < OpeningScore) return Error::RummikubOpening;

    state_.table = table;
    std::erase_if(rack.tiles, [&](RummikubTile tile) { return used[tile]; });
    rack.opened = true;
    passes_ = 0;
    if (rack.tiles.empty()) {
        state_.turn = 0;
        state_.winner = id;
    } else {
        Advance(player);
    }
    Publish();
    return std::nullopt;
}

#ifndef RUMMIKUB_RULES_ONLY
#include "LobbyScene.h"
#include "RoomResources.h"

#include <cmath>
#include <d2d1.h>
#include <dwrite.h>

using namespace DirectX;

namespace {
constexpr float Top = 1.03f;
constexpr float TileFace = Top + 0.034f;
constexpr std::size_t Columns = lobby::RummikubMeldLimit + 1;
constexpr std::size_t TableRows = 7;
constexpr float PitchX = 0.115f;
constexpr float PitchZ = 0.158f;
constexpr float TableZ = 0.66f;
constexpr float RackFront = -1.02f;
constexpr float RackWidth = 1.66f;
constexpr float RackDepth = 0.48f;
constexpr float TableHitRadius = 1.34f;
constexpr float DragLift = 0.054f;
constexpr float DragPageDelay = 0.55f;
constexpr float TurnFlashSeconds = 1.10f;
constexpr auto DrawHighlightDuration = std::chrono::seconds(2);
constexpr XMFLOAT4 DrawHighlight{0.15f, 0.86f, 1.0f, 1};
constexpr XMFLOAT4 Ivory{1.18f, 1.06f, 0.85f, 1};
constexpr XMFLOAT4 Selection{1.55f, 1.10f, 0.40f, 1};
constexpr XMFLOAT4 Tray{0.17f, 0.31f, 0.29f, 1};
constexpr std::array Inks{
    XMFLOAT4{0.66f, 0.045f, 0.030f, 1}, XMFLOAT4{0.039f, 0.23f, 0.80f, 1},
    XMFLOAT4{0.79f, 0.26f, 0.029f, 1}, XMFLOAT4{0.035f, 0.043f, 0.06f, 1},
    XMFLOAT4{0.47f, 0.070f, 0.51f, 1}
};
// Mesh indices in RummikubGlyphs.mesh: digits 0–9, then the joker and controls.
constexpr int Star = 10;
constexpr int Left = 11;
constexpr int Right = 12;
constexpr int Plus = 13;
constexpr int Tick = 14;
constexpr int Cross = 15;
enum Control : std::size_t {
    PreviousTable, NextTable, DrawTile, SubmitTiles, CancelEdit, NumberSort, ColorSort
};
struct Button { float x, z; int glyph = -1; };
constexpr std::array Buttons{
    Button{-0.69f, -0.46f, Left}, Button{-0.49f, -0.46f, Right},
    Button{-0.16f, -0.46f, Plus}, Button{0.11f, -0.46f, Tick}, Button{0.38f, -0.46f, Cross},
    Button{-0.33f, -1.10f}, Button{0.33f, -1.10f}
};

std::optional<std::size_t> ButtonAt(const XMFLOAT3& local)
{
    for (std::size_t index = 0; index < Buttons.size(); ++index) {
        const auto& button = Buttons[index];
        if (std::abs(local.x - button.x) <= 0.083f && std::abs(local.z - button.z) <= 0.059f) return index;
    }
    return std::nullopt;
}

float ColumnX(std::size_t column)
{
    return (static_cast<float>(column) - (Columns - 1) * 0.5f) * PitchX;
}

float RowZ(std::size_t row, float start)
{
    return start - static_cast<float>(row) * PitchZ;
}

struct RackGrid {
    std::size_t columns, rows;
    float stepX, stepZ;

    float Depth() const { return stepZ * static_cast<float>(rows); }
    float LeftEdge() const { return -stepX * static_cast<float>(columns) / 2; }
    float X(std::size_t slot) const { return LeftEdge() + (static_cast<float>(slot % columns) + 0.5f) * stepX; }
    float Z(std::size_t slot) const { return RackFront + Depth() - (static_cast<float>(slot / columns) + 0.5f) * stepZ; }
    XMFLOAT2 Scale() const { return {stepX / PitchX, stepZ / PitchZ}; }
};

RackGrid RackLayout(std::size_t tiles)
{
    // Fit the full set even when public tiles are temporarily staged on the rack.
    const std::size_t rows = tiles <= 28 ? 2 : tiles <= 45 ? 3 : tiles <= 72 ? 4 : 5;
    const auto columns = std::max(Columns, (tiles + rows - 1) / rows);
    return {columns, rows, std::min(PitchX, RackWidth / static_cast<float>(columns)),
            std::min(PitchZ, RackDepth / static_cast<float>(rows))};
}

RoomObject Part(RoomShape shape, RoomMaterial material, XMFLOAT3 center, XMFLOAT3 size,
                XMFLOAT4 tint, float facing = 0, float emission = 0)
{
    return MakeRoomObject(shape, material, XMMatrixScaling(size.x, size.y, size.z) *
        XMMatrixTranslation(center.x, center.y, center.z) * XMMatrixRotationY(facing), tint, emission);
}

RoomObject Glyph(int glyph, float x, float y, float z, float width, float depth, XMFLOAT4 ink, float facing)
{
    auto object = Part(RoomShape::Asset, RoomMaterial::Plaster, {x, y, z}, {width, 1, depth}, ink, facing, 0.19f);
    object.mesh = {RoomShape::Asset, IDR_RUMMIKUB_GLYPHS, static_cast<std::uint16_t>(glyph)};
    return object;
}

void AddTile(std::vector<RoomObject>& objects, RummikubTile tile, float x, float z, float facing,
             bool held, bool staged, XMFLOAT2 scale = {1, 1}, float lift = 0)
{
    const auto face = held ? Selection : staged ? XMFLOAT4{0.71f, 0.91f, 0.79f, 1} : Ivory;
    objects.push_back(Part(RoomShape::Box, RoomMaterial::Plaster, {x, TileFace + lift - 0.015f, z},
                           {0.103f * scale.x, 0.030f, 0.136f * scale.y}, face, facing, 0.12f));
    const float y = TileFace + lift + 0.0007f;
    const int number = Value(tile);
    const auto ink = Inks[Joker(tile) ? Colors : Color(tile)];
    if (Joker(tile) || number < 10) {
        objects.push_back(Glyph(Joker(tile) ? Star : number, x, y, z,
                                0.069f * scale.x, 0.093f * scale.y, ink, facing));
    } else {
        objects.push_back(Glyph(1, x - 0.021f * scale.x, y, z,
                                0.039f * scale.x, 0.089f * scale.y, ink, facing));
        objects.push_back(Glyph(number % 10, x + 0.021f * scale.x, y, z,
                                0.039f * scale.x, 0.089f * scale.y, ink, facing));
    }
}

std::size_t Pages(std::size_t items, std::size_t perPage)
{
    return std::max<std::size_t>(1, (items + perPage - 1) / perPage);
}

constexpr float OverviewTileHeight = 1.24f;
constexpr float OverviewTileStep = 1.08f;
constexpr float OverviewGroupPadding = 0.18f;
constexpr float OverviewGroupGap = 0.30f;
constexpr float OverviewGroupHeight = OverviewTileHeight + 2 * OverviewGroupPadding;
constexpr float OverviewRackHeader = 46.0f;
constexpr float OverviewPanelGap = 12.0f;

struct OverviewGroup {
    std::size_t row;
    float x, y, width;
};

struct OverviewLayout {
    float tileSize = 1;
    float rackHeight = 0;
    std::size_t rackColumns = 1;
    std::vector<OverviewGroup> groups;
};

OverviewLayout PackOverview(const lobby::RummikubLayout& table, std::size_t rackSize, bool hasRack,
                            float width, float height)
{
    OverviewLayout layout;
    layout.groups.reserve(table.size());
    for (int pixels = 48; pixels >= 1; --pixels) {
        layout.tileSize = static_cast<float>(pixels);
        const float lineWidth = width / layout.tileSize;
        float x = 0;
        float y = 0;
        bool widestFits = true;
        layout.groups.clear();
        for (std::size_t row = 0; row < table.size(); ++row) {
            const auto count = table[row].size();
            if (count == 0) continue;
            const float groupWidth = (static_cast<float>(count) - 1) * OverviewTileStep + 1 + 2 * OverviewGroupPadding;
            if (x > 0 && x + groupWidth > lineWidth) {
                x = 0;
                y += OverviewGroupHeight + OverviewGroupGap;
            }
            widestFits &= groupWidth <= lineWidth;
            layout.groups.push_back({row, x, y, groupWidth});
            x += groupWidth + OverviewGroupGap;
        }

        layout.rackColumns = static_cast<std::size_t>(std::max(1.0f, std::floor((lineWidth + OverviewTileStep - 1) /
                                                                                 OverviewTileStep)));
        const auto rackRows = (rackSize + layout.rackColumns - 1) / layout.rackColumns;
        const float rackTilesHeight = rackRows == 0 ? 22.0f :
            ((static_cast<float>(rackRows) - 1) * (OverviewTileHeight + OverviewTileStep - 1) + OverviewTileHeight) *
                layout.tileSize;
        layout.rackHeight = hasRack ? OverviewRackHeader + rackTilesHeight : 0;
        const float fieldHeight = layout.groups.empty() ? 29.0f : (y + OverviewGroupHeight) * layout.tileSize;
        const float reservedRack = hasRack ? layout.rackHeight + OverviewPanelGap : 0;
        if (widestFits && fieldHeight + reservedRack <= height) break;
    }
    return layout;
}

Microsoft::WRL::ComPtr<IDWriteTextFormat> OverviewFont(IDWriteFactory& fonts, float size,
                                                    DWRITE_TEXT_ALIGNMENT alignment, DWRITE_FONT_WEIGHT weight)
{
    Microsoft::WRL::ComPtr<IDWriteTextFormat> font;
    if (FAILED(fonts.CreateTextFormat(L"맑은 고딕", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, size, L"ko-KR", font.GetAddressOf()))) {
        throw std::runtime_error("Create field overview font");
    }
    font->SetTextAlignment(alignment);
    font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return font;
}

void DrawFieldOverview(ID2D1RenderTarget& canvas, IDWriteFactory& fonts,
                       const lobby::RummikubLayout& table, std::span<const RummikubTile> rack,
                       std::span<const RummikubTile> privateTiles,
                       const std::array<bool, lobby::RummikubTileCount>& highlighted, bool hasRack, bool editing)
{
    const auto viewport = canvas.GetSize();
    canvas.Clear(D2D1::ColorF(0x10221F));
    if (viewport.width < 160 || viewport.height < 240) return;

    constexpr float pad = 20;
    constexpr float panelInset = 12;
    constexpr float fieldTop = 67;
    const float right = viewport.width - pad;
    const float bottom = viewport.height - pad;
    const float leftTiles = pad + panelInset;
    const auto layout = PackOverview(table, rack.size(), hasRack, right - pad - 2 * panelInset,
                                     bottom - fieldTop - 2 * panelInset);
    const float rackTop = bottom - layout.rackHeight;
    const float fieldBottom = hasRack ? rackTop - OverviewPanelGap : bottom;
    const float tileSize = layout.tileSize;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(canvas.CreateSolidColorBrush(D2D1::ColorF(0xF5E9D1), brush.GetAddressOf()))) {
        throw std::runtime_error("Create field overview brush");
    }
    const auto heading = OverviewFont(fonts, 25, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_FONT_WEIGHT_BOLD);
    const auto label = OverviewFont(fonts, 14, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const auto digit = OverviewFont(fonts, tileSize * 0.60f, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_FONT_WEIGHT_EXTRA_BOLD);
    const auto fill = [&](D2D1_RECT_F rect, UINT32 color, float radius) {
        brush->SetColor(D2D1::ColorF(color));
        canvas.FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get());
    };
    const auto text = [&](std::wstring_view value, IDWriteTextFormat* format, D2D1_RECT_F rect, D2D1_COLOR_F color) {
        brush->SetColor(color);
        canvas.DrawText(value.data(), static_cast<UINT32>(value.size()), format, rect, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    const auto drawTile = [&](RummikubTile tile, float x, float y, bool staged, bool recent) {
        constexpr std::array values{L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"10", L"11", L"12", L"13"};
        const auto rect = D2D1::RectF(x, y, x + tileSize, y + tileSize * OverviewTileHeight);
        const float radius = tileSize * 0.13f;
        fill(rect, staged ? 0xC5DFC4 : 0xF4ECD9, radius);
        if (recent) {
            const float thickness = std::clamp(tileSize * 0.085f, 1.0f, 3.0f);
            const float inset = thickness / 2;
            const auto outline = D2D1::RectF(rect.left + inset, rect.top + inset, rect.right - inset, rect.bottom - inset);
            brush->SetColor(D2D1::ColorF(0x007D9F));
            canvas.DrawRoundedRectangle(D2D1::RoundedRect(outline, radius, radius), brush.Get(), thickness);
        }
        const auto ink = Inks[Joker(tile) ? Colors : Color(tile)];
        text(Joker(tile) ? L"★" : values[Value(tile) - 1], digit.Get(), rect, D2D1::ColorF(ink.x, ink.y, ink.z));
    };

    const auto paper = D2D1::ColorF(0xF5E9D1);
    const auto muted = D2D1::ColorF(0xB5CBC3);
    text(L"공개 필드", heading.Get(), D2D1::RectF(pad, 9, right, 42), paper);
    const auto fieldTiles = std::accumulate(table.begin(), table.end(), std::size_t{0},
                                           [](std::size_t sum, const auto& group) { return sum + group.size(); });
    auto summary = L"조합 " + std::to_wstring(layout.groups.size()) + L"개  ·  타일 " + std::to_wstring(fieldTiles) + L"장";
    if (editing) summary += L"  ·  편집 중";
    text(summary, label.Get(), D2D1::RectF(pad, 41, right, 63), muted);
    fill(D2D1::RectF(pad, fieldTop, right, fieldBottom), 0x162D29, 10);
    if (layout.groups.empty()) {
        text(L"필드에 놓인 타일이 없습니다.", label.Get(), D2D1::RectF(leftTiles, fieldTop + 12, right, fieldTop + 41), muted);
    }
    for (const auto& group : layout.groups) {
        const float x = leftTiles + group.x * tileSize;
        const float y = fieldTop + panelInset + group.y * tileSize;
        const auto border = D2D1::RoundedRect(D2D1::RectF(x, y, x + group.width * tileSize,
                                                          y + OverviewGroupHeight * tileSize), 5, 5);
        brush->SetColor(D2D1::ColorF(0x203B35));
        canvas.FillRoundedRectangle(border, brush.Get());
        brush->SetColor(D2D1::ColorF(0x416357));
        canvas.DrawRoundedRectangle(border, brush.Get());
        for (std::size_t index = 0; index < table[group.row].size(); ++index) {
            drawTile(table[group.row][index], x + (OverviewGroupPadding + static_cast<float>(index) * OverviewTileStep) * tileSize,
                     y + OverviewGroupPadding * tileSize, false, false);
        }
    }

    if (!hasRack) return;
    fill(D2D1::RectF(pad, rackTop, right, bottom), 0x253B33, 10);
    const auto title = L"내 받침대  ·  " + std::to_wstring(rack.size()) + L"장";
    text(title, label.Get(), D2D1::RectF(leftTiles, rackTop + 5, right, rackTop + 32), paper);
    if (rack.empty()) {
        text(L"받침대가 비었습니다.", label.Get(), D2D1::RectF(leftTiles, rackTop + 33, right, bottom - 8), muted);
    }
    const float rackTileStep = (OverviewTileHeight + OverviewTileStep - 1) * tileSize;
    for (std::size_t index = 0; index < rack.size(); ++index) {
        const float x = leftTiles + static_cast<float>(index % layout.rackColumns) * OverviewTileStep * tileSize;
        const float y = rackTop + 34 + static_cast<float>(index / layout.rackColumns) * rackTileStep;
        const bool staged = std::find(privateTiles.begin(), privateTiles.end(), rack[index]) == privateTiles.end();
        drawTile(rack[index], x, y, staged, highlighted[rack[index]]);
    }
}

bool PrivateRackMatches(const lobby::S2C_RummikubState& state, lobby::PlayerId self,
                        const lobby::S2C_RummikubRack& rack)
{
    const auto player = std::find_if(state.players.begin(), state.players.end(),
                                     [self](const auto& seat) { return seat.id == self; });
    if (player == state.players.end() || player->rackCount != rack.tiles.size() ||
        rack.revision != state.revision) return false;
    return std::none_of(state.table.begin(), state.table.end(), [&](const auto& meld) {
        return std::any_of(meld.begin(), meld.end(), [&](auto tile) {
            return std::find(rack.tiles.begin(), rack.tiles.end(), tile) != rack.tiles.end();
        });
    });
}
}

const std::vector<RoomObject>& RummikubTableGeometry()
{
    static const std::vector<RoomObject> board{
        Part(RoomShape::Cylinder, RoomMaterial::Walnut, {0, 1.013f, 0}, {2.48f, 0.024f, 2.48f},
             {0.72f, 0.62f, 0.50f, 1}),
        Part(RoomShape::Cylinder, RoomMaterial::Felt, {0, Top - 0.004f, 0}, {2.39f, 0.008f, 2.39f},
             {0.28f, 0.57f, 0.49f, 1}, 0, 0.12f)
    };
    return board;
}

RummikubScene::RummikubScene(const lobby::S2C_RoomState& room, const RoomCamera& entry)
    : TableGameScene(room, entry, Top, 1.81f, true),
      self_(room.self), facing_(RoomSeatFacing(static_cast<std::size_t>(focus_.Seat()), room.capacity))
{
}

void RummikubScene::Update(float seconds)
{
    TableGameScene::Update(seconds);
    turnFlash_ = std::max(0.0f, turnFlash_ - seconds);
    const auto now = std::chrono::steady_clock::now();
    if (std::erase_if(recentDraws_, [now](const auto& draw) { return draw.expires <= now; }) != 0) {
        RefreshObjects();
    }
    if (!drag_ || drag_->pageStep == 0) return;
    drag_->pageDelay -= seconds;
    if (drag_->pageDelay > 0) return;
    if (drag_->pageStep < 0) --tablePage_;
    else ++tablePage_;
    if (tablePage_ == 0 || tablePage_ + 1 == TablePages()) drag_->pageStep = 0;
    drag_->pageDelay = DragPageDelay;
    RefreshObjects();
}

std::optional<std::chrono::steady_clock::time_point> RummikubScene::NextRedraw() const
{
    if (recentDraws_.empty()) return std::nullopt;
    return recentDraws_.front().expires;
}

std::optional<lobby::Request> RummikubScene::KeyDown(WPARAM key)
{
    auto request = TableGameScene::KeyDown(key);
    if (fieldOverview_ && (key == VK_OEM_3 || request)) ToggleFieldOverview();
    return request;
}

void RummikubScene::ToggleFieldOverview()
{
    fieldOverview_ = !fieldOverview_;
    if (fieldOverview_) turnFlash_ = 0;
    if (drag_) {
        drag_.reset();
        dragObjects_.clear();
        RefreshObjects();
    }
}

void RummikubScene::ApplyRoomState(const lobby::S2C_RoomState& room)
{
    focus_.ApplySeats(std::span(room.seats).first(room.capacity));
}

bool RummikubScene::Participating() const
{
    return std::any_of(state_.players.begin(), state_.players.end(),
                       [&](const auto& player) { return player.id == self_; });
}

bool RummikubScene::CanEdit() const
{
    return !pending_ && state_.turn == self_ && rack_.revision == state_.revision;
}

bool RummikubScene::CanSortRack() const
{
    return rack_.revision != 0 && rack_.revision == state_.revision;
}

bool RummikubScene::LockedRow(std::size_t row) const
{
    return !rack_.opened && row < state_.table.size();
}

bool RummikubScene::ApplyRummikubState(const lobby::S2C_RummikubState& state)
{
    if (state.revision <= state_.revision) return true;
    if (state.turn != state_.turn) {
        turnFlash_ = state.turn == self_ && !fieldOverview_ ? TurnFlashSeconds : 0.0f;
    }
    state_ = state;
    SetTurnPlayer(state.turn);
    Restore();
    return true;
}

bool RummikubScene::ApplyRummikubRack(const lobby::S2C_RummikubRack& rack)
{
    if (!PrivateRackMatches(state_, self_, rack) || rack_.revision == rack.revision) return false;
    if (rack_.revision != 0) {
        const auto expires = std::chrono::steady_clock::now() + DrawHighlightDuration;
        for (const auto tile : rack.tiles) {
            if (std::find(rack_.tiles.begin(), rack_.tiles.end(), tile) == rack_.tiles.end()) {
                recentDraws_.push_back({tile, expires});
            }
        }
    }
    rack_ = rack;
    Restore();
    return true;
}

void RummikubScene::Restore()
{
    draft_ = state_.table;
    rackDraft_ = rack_.revision == state_.revision ? rack_.tiles : std::vector<RummikubTile>{};
    drag_.reset();
    dragObjects_.clear();
    pending_ = false;
    SortRack();
    tablePage_ = std::min(tablePage_, TablePages() - 1);
    RefreshObjects();
}

void RummikubScene::SortRack()
{
    const auto key = [&](RummikubTile tile) -> std::pair<int, int> {
        if (Joker(tile)) return {Numbers + 1, tile};
        if (rackOrder_ == RackOrder::Number) return {Value(tile), Color(tile)};
        return {Color(tile), Value(tile)};
    };
    std::stable_sort(rackDraft_.begin(), rackDraft_.end(), [&](auto left, auto right) {
        return key(left) < key(right);
    });
}

void RummikubScene::OnRejection()
{
    if (pending_) Restore();
}

std::size_t RummikubScene::TablePages() const
{
    return Pages(draft_.size() + (CanEdit() ? 1 : 0), TableRows);
}

void RummikubScene::RefreshObjects()
{
    objects_.clear();
    const auto held = [&](Slot slot) { return drag_ && drag_->source == slot; };
    for (std::size_t visibleRow = 0; visibleRow < TableRows; ++visibleRow) {
        const auto row = tablePage_ * TableRows + visibleRow;
        const float z = RowZ(visibleRow, TableZ);
        objects_.push_back(Part(RoomShape::Box, RoomMaterial::Felt, {0, Top + 0.003f, z},
                               {1.65f, 0.006f, 0.147f}, Tray, facing_));
        if (row > draft_.size()) continue;
        const auto columns = row < draft_.size() ? draft_[row].size() : 0;
        for (std::size_t column = 0; column < columns; ++column) {
            if (!held({Zone::Table, row, column})) {
                AddTile(objects_, draft_[row][column], ColumnX(column), z, facing_, false, false);
            }
        }
        if (CanEdit() && !LockedRow(row) && columns < lobby::RummikubMeldLimit) {
            const float x = ColumnX(columns);
            objects_.push_back(Part(RoomShape::Box, RoomMaterial::Felt, {x, Top + 0.009f, z},
                                   {0.103f, 0.007f, 0.134f}, {0.35f, 0.57f, 0.46f, 1}, facing_));
            objects_.push_back(Glyph(Plus, x, Top + 0.014f, z, 0.046f, 0.055f, Ivory, facing_));
        }
    }
    if (Participating()) {
        const auto grid = RackLayout(rackDraft_.size());
        objects_.push_back(Part(RoomShape::Box, RoomMaterial::Walnut, {0, Top + 0.010f, RackFront + grid.Depth() / 2},
                               {RackWidth, 0.020f, grid.Depth()}, {0.57f, 0.43f, 0.32f, 1}, facing_));
        for (std::size_t slot = 0; slot < rackDraft_.size(); ++slot) {
            if (held({Zone::Rack, 0, slot})) continue;
            const auto tile = rackDraft_[slot];
            const bool staged = std::find(rack_.tiles.begin(), rack_.tiles.end(), tile) == rack_.tiles.end();
            const float x = grid.X(slot);
            const float z = grid.Z(slot);
            const auto scale = grid.Scale();
            if (std::any_of(recentDraws_.begin(), recentDraws_.end(), [tile](const auto& draw) { return draw.tile == tile; })) {
                objects_.push_back(Part(RoomShape::Box, RoomMaterial::Plaster, {x, TileFace - 0.005f, z},
                                       {0.114f * scale.x, 0.006f, 0.151f * scale.y}, DrawHighlight, facing_, 1.05f));
            }
            AddTile(objects_, tile, x, z, facing_, false, staged, scale);
        }
    }
    const std::array enabled{
        tablePage_ > 0, tablePage_ + 1 < TablePages(), CanEdit(), CanEdit(), CanEdit(),
        CanSortRack(), CanSortRack()
    };
    for (std::size_t index = 0; index < Buttons.size(); ++index) {
        if (index >= NumberSort && !Participating()) break;
        const auto& button = Buttons[index];
        const bool activeSort = (index == NumberSort && rackOrder_ == RackOrder::Number) ||
                                (index == ColorSort && rackOrder_ == RackOrder::Color);
        auto tint = enabled[index] ? XMFLOAT4{0.38f, 0.65f, 0.55f, 1} : Tray;
        if (enabled[index] && activeSort) tint = {0.88f, 0.58f, 0.25f, 1};
        objects_.push_back(Part(RoomShape::Box, RoomMaterial::Stone, {button.x, Top + 0.017f, button.z},
                               {0.165f, 0.034f, 0.116f}, tint, facing_));
        const auto ink = enabled[index] ? Ivory : XMFLOAT4{0.47f, 0.49f, 0.43f, 1};
        const float y = TileFace + 0.0007f;
        if (index == NumberSort) {
            objects_.push_back(Glyph(1, button.x - 0.023f, y, button.z, 0.040f, 0.068f, ink, facing_));
            objects_.push_back(Glyph(2, button.x + 0.023f, y, button.z, 0.040f, 0.068f, ink, facing_));
        } else if (index == ColorSort) {
            for (int swatch = 0; swatch < 3; ++swatch) {
                const float x = button.x + static_cast<float>(swatch - 1) * 0.035f;
                objects_.push_back(Part(RoomShape::Box, RoomMaterial::Plaster, {x, y, button.z},
                                       {0.025f, 0.002f, 0.047f}, enabled[index] ? Inks[swatch] : ink, facing_, 0.55f));
            }
        } else {
            objects_.push_back(Glyph(button.glyph, button.x, y, button.z, 0.075f, 0.068f, ink, facing_));
        }
    }
}

std::optional<XMFLOAT3> RummikubScene::LocalPoint(const RoomRenderer& renderer, POINT point, float height) const
{
    const auto hit = renderer.PointOnPlane(point, height);
    if (!hit) return std::nullopt;
    XMFLOAT3 local;
    XMStoreFloat3(&local, XMVector3TransformCoord(XMLoadFloat3(&*hit), XMMatrixRotationY(-facing_)));
    return local;
}

std::optional<RummikubScene::Slot> RummikubScene::SlotAt(const XMFLOAT3& local) const
{
    const auto column = std::lround((local.x - ColumnX(0)) / PitchX);
    const auto row = std::lround((TableZ - local.z) / PitchZ);
    if (column >= 0 && column < static_cast<long>(Columns) && row >= 0 && row < static_cast<long>(TableRows)) {
        return Slot{Zone::Table, tablePage_ * TableRows + static_cast<std::size_t>(row),
                    static_cast<std::size_t>(column)};
    }

    const auto grid = RackLayout(rackDraft_.size());
    const auto rackColumn = static_cast<long>(std::floor((local.x - grid.LeftEdge()) / grid.stepX));
    const auto rackRow = static_cast<long>(std::floor((RackFront + grid.Depth() - local.z) / grid.stepZ));
    if (rackColumn < 0 || rackColumn >= static_cast<long>(grid.columns) ||
        rackRow < 0 || rackRow >= static_cast<long>(grid.rows)) return std::nullopt;
    return Slot{Zone::Rack, 0, static_cast<std::size_t>(rackRow) * grid.columns + static_cast<std::size_t>(rackColumn)};
}

std::optional<RummikubTile> RummikubScene::TileAt(Slot slot) const
{
    if (slot.zone == Zone::Table && (slot.row >= draft_.size() || LockedRow(slot.row))) return std::nullopt;
    const auto& tiles = slot.zone == Zone::Rack ? rackDraft_ : draft_[slot.row];
    if (slot.column >= tiles.size()) return std::nullopt;
    return tiles[slot.column];
}

bool RummikubScene::CanDrop(Slot destination) const
{
    if (!drag_ || !CanEdit() || destination == drag_->source) return false;
    if (destination.zone == Zone::Rack) return true;
    if (destination.row > draft_.size() || LockedRow(destination.row)) return false;
    return destination.row == draft_.size() || draft_[destination.row].size() < lobby::RummikubMeldLimit ||
           (drag_->source.zone == Zone::Table && drag_->source.row == destination.row);
}

void RummikubScene::MoveTile(Slot source, Slot destination)
{
    if (destination.zone == Zone::Table && destination.row == draft_.size()) draft_.emplace_back();
    auto& from = source.zone == Zone::Rack ? rackDraft_ : draft_[source.row];
    auto& to = destination.zone == Zone::Rack ? rackDraft_ : draft_[destination.row];
    const auto tile = from[source.column];
    from.erase(from.begin() + source.column);
    const auto insertion = std::min(destination.column, to.size());
    to.insert(to.begin() + insertion, tile);
    std::erase_if(draft_, [](const auto& row) { return row.empty(); });
    tablePage_ = std::min(tablePage_, TablePages() - 1);
}

void RummikubScene::UpdateDrag(POINT point, const RoomRenderer& renderer)
{
    dragObjects_.clear();
    const auto local = LocalPoint(renderer, point, TileFace);
    const auto control = local ? ButtonAt(*local) : std::nullopt;
    int pageStep = 0;
    if (control == PreviousTable && tablePage_ > 0) pageStep = -1;
    if (control == NextTable && tablePage_ + 1 < TablePages()) pageStep = 1;
    if (drag_->pageStep != pageStep) {
        drag_->pageStep = pageStep;
        drag_->pageDelay = DragPageDelay;
    }

    const auto location = LocalPoint(renderer, point, TileFace + DragLift);
    if (!location) return;
    const auto grid = RackLayout(rackDraft_.size());
    auto scale = drag_->source.zone == Zone::Rack ? grid.Scale() : XMFLOAT2{1, 1};
    if (local) {
        if (const auto slot = SlotAt(*local); slot && CanDrop(*slot)) {
            const bool rack = slot->zone == Zone::Rack;
            const auto columns = rack ? rackDraft_.size() : slot->row < draft_.size() ? draft_[slot->row].size() : 0;
            const bool sameRow = slot->zone == drag_->source.zone && slot->row == drag_->source.row;
            auto column = std::min(slot->column, columns - (sameRow ? 1 : 0));
            if (rack) column = std::min(column, grid.columns * grid.rows - 1);
            scale = rack ? grid.Scale() : XMFLOAT2{1, 1};
            const float x = rack ? grid.X(column) : ColumnX(column);
            const float z = rack ? grid.Z(column) : RowZ(slot->row % TableRows, TableZ);
            dragObjects_.push_back(Part(RoomShape::Box, RoomMaterial::Plaster, {x, TileFace + 0.003f, z},
                                      {0.105f * scale.x, 0.003f, 0.139f * scale.y},
                                      {0.32f, 0.96f, 0.62f, 0.48f}, facing_, 0.66f));
        }
    }
    AddTile(dragObjects_, drag_->tile, location->x, location->z, facing_, true, false, scale, DragLift);
}

std::optional<lobby::Request> RummikubScene::UseControl(std::size_t control)
{
    if (control == PreviousTable && tablePage_ > 0) --tablePage_;
    if (control == NextTable && tablePage_ + 1 < TablePages()) ++tablePage_;
    if ((control == NumberSort || control == ColorSort) && CanSortRack()) {
        rackOrder_ = control == NumberSort ? RackOrder::Number : RackOrder::Color;
        SortRack();
    }
    if (CanEdit()) {
        if (control == CancelEdit) {
            Restore();
            return std::nullopt;
        }
        if (control == DrawTile || control == SubmitTiles) {
            pending_ = true;
            tablePage_ = std::min(tablePage_, TablePages() - 1);
            RefreshObjects();
            if (control == DrawTile) return lobby::C2S_RummikubDraw{state_.revision};
            auto table = draft_;
            std::erase_if(table, [](const auto& row) { return row.empty(); });
            return lobby::C2S_RummikubSubmit{state_.revision, std::move(table)};
        }
    }
    RefreshObjects();
    return std::nullopt;
}

std::optional<lobby::Request> RummikubScene::Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer)
{
    if (fieldOverview_) return std::nullopt;
    if (drag_) {
        if (action == ScenePointer::Move) UpdateDrag(point, renderer);
        if (action == ScenePointer::Leave) {
            dragObjects_.clear();
            drag_->pageStep = 0;
        }
        if (action == ScenePointer::Release || action == ScenePointer::Cancel) {
            if (action == ScenePointer::Release) {
                if (const auto local = LocalPoint(renderer, point, TileFace)) {
                    if (const auto slot = SlotAt(*local); slot && CanDrop(*slot)) MoveTile(drag_->source, *slot);
                }
            }
            drag_.reset();
            dragObjects_.clear();
            RefreshObjects();
        }
        return std::nullopt;
    }

    if (action != ScenePointer::Click || !focus_.FirstPerson() || !focus_.Ready()) return std::nullopt;
    const auto local = LocalPoint(renderer, point, TileFace);
    if (local && local->x * local->x + local->z * local->z <= TableHitRadius * TableHitRadius) {
        if (!focus_.LookingAtTable()) {
            if (const auto look = focus_.LookAtTable()) return *look;
            return std::nullopt;
        }
        if (const auto control = ButtonAt(*local); control && (*control < NumberSort || Participating())) {
            return UseControl(*control);
        }
        if (CanEdit()) {
            if (const auto slot = SlotAt(*local)) {
                if (const auto tile = TileAt(*slot)) {
                    drag_ = Drag{*slot, *tile};
                    RefreshObjects();
                    UpdateDrag(point, renderer);
                }
            }
        }
        return std::nullopt;
    }
    if (const auto seat = renderer.PlayerAt(point)) {
        if (const auto look = focus_.LookAtPlayer(*seat)) return *look;
    }
    return std::nullopt;
}

std::size_t RummikubScene::BuildTurnIndicators(std::span<RoomObject, 4> objects) const
{
    const auto facing = TurnFacing();
    if (!facing) return 0;

    const float seatFacing = *facing;
    const float relative = seatFacing - facing_;
    // Place the badge along the seat's direction, outside the tile lanes and rack.
    const float along = std::cos(relative);
    const float distance = 1.0f / std::max(std::abs(std::sin(relative)) / 0.95f,
                                          std::abs(along) / (along > 0 ? 1.14f : 0.91f));
    const bool mine = state_.turn == self_;
    const XMFLOAT4 ink = mine ? XMFLOAT4{1.0f, 0.66f, 0.17f, 1} : XMFLOAT4{0.26f, 0.92f, 0.81f, 1};
    const float remaining = turnFlash_ / TurnFlashSeconds;
    const float glow = remaining * remaining;

    objects[0] = Part(RoomShape::Cylinder, RoomMaterial::Stone, {0, Top + 0.018f, -distance},
                      {0.16f, 0.035f, 0.16f}, {0.13f, 0.19f, 0.19f, 1}, seatFacing, 0.14f);
    objects[1] = Glyph(Right, distance, Top + 0.037f, 0, 0.116f, 0.125f, ink, seatFacing + XM_PIDIV2);
    objects[1].surface.w = 0.68f + 1.5f * glow;

    if (glow == 0) return 2;
    auto rail = ink;
    rail.w = glow;
    const auto grid = RackLayout(rackDraft_.size());
    objects[2] = Part(RoomShape::Box, RoomMaterial::Plaster, {0, Top + 0.027f, RackFront + grid.Depth() + 0.008f},
                      {1.64f, 0.006f, 0.015f}, rail, facing_, 1.4f);
    objects[3] = Part(RoomShape::Box, RoomMaterial::Plaster, {0, Top + 0.027f, RackFront - 0.008f},
                      {1.64f, 0.006f, 0.015f}, rail, facing_, 1.4f);
    return 4;
}

bool RummikubScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    if (fieldOverview_) {
        std::array<bool, lobby::RummikubTileCount> highlighted{};
        for (const auto& draw : recentDraws_) highlighted[draw.tile] = true;
        return renderer.DrawCanvas(room, [&](ID2D1RenderTarget& canvas, IDWriteFactory& fonts) {
            DrawFieldOverview(canvas, fonts, draft_, rackDraft_, rack_.tiles, highlighted, Participating(), draft_ != state_.table);
        });
    }

    std::array<RoomObject, 4> turnObjects{};
    const auto count = BuildTurnIndicators(turnObjects);
    return DrawWorld(renderer, room, focus_.Camera(), lobby::Game::Rummikub, false,
                     {objects_, std::span(turnObjects).first(count), dragObjects_},
                     focus_.FirstPerson() ? focus_.Seat() : -1, focus_.HeadPoses(), focus_.LookingAtTable());
}

void RummikubScene::DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const
{
    const auto name = [&](lobby::PlayerId id) -> std::wstring {
        if (const auto* state = room.Room()) {
            const auto found = std::find_if(state->seats.begin(), state->seats.end(),
                                            [id](const auto& player) { return player.id == id; });
            if (found != state->seats.end()) return ToWide(found->name);
        }
        return L"플레이어";
    };
    std::wstring titleLine;
    if (CanReturnToLobby()) {
        titleLine = state_.winner == 0 ? L"무승부" : L"승리  " + name(state_.winner);
    } else if (pending_) {
        titleLine = L"호스트 판정 중…";
    } else if (state_.turn == self_) {
        titleLine = rack_.opened ? L"내 차례 · 재배치 가능" : L"내 차례 · 첫 등록 30점";
    } else {
        titleLine = name(state_.turn) + L" 차례";
    }

    auto details = L"더미 " + std::to_wstring(state_.poolCount) + L"장";
    if (!fieldOverview_) {
        details += L"  ·  테이블 " + std::to_wstring(tablePage_ + 1) + L"/" + std::to_wstring(TablePages());
    }
    if (Participating()) {
        details += L"  ·  패 " + std::to_wstring(rackDraft_.size()) + L"장";
        details += rackOrder_ == RackOrder::Number ? L" 숫자순" : L" 색깔순";
    } else {
        details += L"  ·  관전 중";
    }
    std::wstring counts;
    if (const auto* state = room.Room()) {
        for (std::size_t index = 0; index < state->capacity; ++index) {
            const auto id = state->seats[index].id;
            const auto player = std::find_if(state_.players.begin(), state_.players.end(),
                                             [id](const auto& entry) { return id != 0 && entry.id == id; });
            if (player == state_.players.end()) continue;
            if (!counts.empty()) counts += L"  ·  ";
            counts += id == self_ ? L"나" : std::to_wstring(index + 1) + L"번";
            counts += L" " + std::to_wstring(player->rackCount) + L"장";
        }
    }
    room.DrawPanel(dc, area, status, L"루미큐브", titleLine, false, false, details, counts);
    if (Participating()) {
        std::wstring_view actions = L"받침대 아래  12 숫자순 · 색상칩 색깔순";
        if (fieldOverview_) {
            actions = L"타일을 옮기려면 테이블로 돌아가세요.";
        } else if (CanEdit()) {
            actions = state_.poolCount ? L"타일 끌어 놓기  |  + 뽑기  ✓ 제출  × 취소" :
                                         L"타일 끌어 놓기  |  + 패스  ✓ 제출  × 취소";
        }
        const auto oldFont = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
        const auto oldColor = SetTextColor(dc, RGB(212, 189, 158));
        RECT hint{LobbyView::Split(area) + 26, 211, area.right - 26, 240};
        DrawTextW(dc, actions.data(), static_cast<int>(actions.size()), &hint,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        SetTextColor(dc, oldColor);
        SelectObject(dc, oldFont);
    }
}
#endif
