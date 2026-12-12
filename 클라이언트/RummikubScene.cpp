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

using namespace DirectX;

namespace {
constexpr float Top = 1.03f;
constexpr float TileFace = Top + 0.034f;
constexpr std::size_t Columns = lobby::RummikubMeldLimit + 1;
constexpr std::size_t TableRows = 7;
constexpr std::size_t RackRows = 2;
constexpr std::size_t RackSlots = RackRows * Columns;
constexpr float PitchX = 0.115f;
constexpr float PitchZ = 0.158f;
constexpr float TableZ = 0.66f;
constexpr float RackZ = -0.68f;
constexpr float TurnFlashSeconds = 1.10f;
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
enum Control : std::size_t { PreviousTable, NextTable, DrawTile, SubmitTiles, CancelEdit, PreviousRack, NextRack };
struct Button { float x, z; int glyph; };
constexpr std::array Buttons{
    Button{-0.69f, -0.46f, Left}, Button{-0.49f, -0.46f, Right},
    Button{-0.16f, -0.46f, Plus}, Button{0.11f, -0.46f, Tick}, Button{0.38f, -0.46f, Cross},
    Button{-0.17f, -1.02f, Left}, Button{0.17f, -1.02f, Right}
};

float ColumnX(std::size_t column)
{
    return (static_cast<float>(column) - (Columns - 1) * 0.5f) * PitchX;
}

float RowZ(std::size_t row, float start)
{
    return start - static_cast<float>(row) * PitchZ;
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
             bool selected, bool staged)
{
    const auto face = selected ? Selection : staged ? XMFLOAT4{0.71f, 0.91f, 0.79f, 1} : Ivory;
    objects.push_back(Part(RoomShape::Box, RoomMaterial::Plaster, {x, TileFace - 0.015f, z},
                           {0.103f, 0.030f, 0.136f}, face, facing, 0.12f));
    const float y = TileFace + 0.0007f;
    const int number = Value(tile);
    const auto ink = Inks[Joker(tile) ? Colors : Color(tile)];
    if (Joker(tile) || number < 10) {
        objects.push_back(Glyph(Joker(tile) ? Star : number, x, y, z, 0.069f, 0.086f, ink, facing));
    } else {
        objects.push_back(Glyph(1, x - 0.020f, y, z, 0.036f, 0.078f, ink, facing));
        objects.push_back(Glyph(number % 10, x + 0.020f, y, z, 0.036f, 0.078f, ink, facing));
    }
}

std::size_t Pages(std::size_t items, std::size_t perPage)
{
    return std::max<std::size_t>(1, (items + perPage - 1) / perPage);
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
    : focus_(std::span(room.seats).first(room.capacity), room.self, entry, Top, 1.81f, true),
      self_(room.self), facing_(RoomSeatFacing(static_cast<std::size_t>(focus_.Seat()), room.capacity))
{
}

void RummikubScene::Update(float seconds)
{
    focus_.Update(seconds);
    turnFlash_ = std::max(0.0f, turnFlash_ - seconds);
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

bool RummikubScene::LockedRow(std::size_t row) const
{
    return !rack_.opened && row < state_.table.size();
}

bool RummikubScene::ApplyRummikubState(const lobby::S2C_RummikubState& state)
{
    if (state.revision <= state_.revision) return true;
    if (state.turn != state_.turn) {
        turnFlash_ = state.turn == self_ ? TurnFlashSeconds : 0.0f;
    }
    state_ = state;
    Restore();
    return true;
}

bool RummikubScene::ApplyRummikubRack(const lobby::S2C_RummikubRack& rack)
{
    if (!PrivateRackMatches(state_, self_, rack) || rack_.revision == rack.revision) return false;
    rack_ = rack;
    std::sort(rack_.tiles.begin(), rack_.tiles.end(), [](auto left, auto right) {
        if (Joker(left) || Joker(right)) return std::pair{Joker(left), left} < std::pair{Joker(right), right};
        return std::pair{Color(left), Value(left)} < std::pair{Color(right), Value(right)};
    });
    Restore();
    return true;
}

void RummikubScene::Restore()
{
    draft_ = state_.table;
    rackDraft_ = rack_.revision == state_.revision ? rack_.tiles : std::vector<RummikubTile>{};
    selected_.reset();
    pending_ = false;
    tablePage_ = std::min(tablePage_, TablePages() - 1);
    if (rack_.revision == state_.revision) rackPage_ = std::min(rackPage_, RackPages() - 1);
    RefreshObjects();
}

void RummikubScene::OnRejection()
{
    if (pending_) Restore();
}

std::size_t RummikubScene::TablePages() const
{
    return Pages(draft_.size() + (CanEdit() ? 1 : 0), TableRows);
}

std::size_t RummikubScene::RackPages() const
{
    return Pages(rackDraft_.size() + (CanEdit() ? 1 : 0), RackSlots);
}

void RummikubScene::RefreshObjects()
{
    objects_.clear();
    const auto selected = [&](Zone zone, std::size_t row, std::size_t column) {
        return selected_ && selected_->zone == zone && selected_->row == row && selected_->column == column;
    };
    for (std::size_t visibleRow = 0; visibleRow < TableRows; ++visibleRow) {
        const auto row = tablePage_ * TableRows + visibleRow;
        const float z = RowZ(visibleRow, TableZ);
        objects_.push_back(Part(RoomShape::Box, RoomMaterial::Felt, {0, Top + 0.003f, z},
                               {1.65f, 0.006f, 0.147f}, Tray, facing_));
        if (row > draft_.size()) continue;
        const auto columns = row < draft_.size() ? draft_[row].size() : 0;
        for (std::size_t column = 0; column < columns; ++column) {
            AddTile(objects_, draft_[row][column], ColumnX(column), z, facing_,
                    selected(Zone::Table, row, column), false);
        }
        if (CanEdit() && !LockedRow(row) && columns < lobby::RummikubMeldLimit) {
            const float x = ColumnX(columns);
            objects_.push_back(Part(RoomShape::Box, RoomMaterial::Felt, {x, Top + 0.009f, z},
                                   {0.103f, 0.007f, 0.134f}, {0.35f, 0.57f, 0.46f, 1}, facing_));
            objects_.push_back(Glyph(Plus, x, Top + 0.014f, z, 0.046f, 0.055f, Ivory, facing_));
        }
    }
    if (Participating()) {
        objects_.push_back(Part(RoomShape::Box, RoomMaterial::Walnut, {0, Top + 0.010f, RackZ - PitchZ / 2},
                               {1.67f, 0.020f, 0.317f}, {0.57f, 0.43f, 0.32f, 1}, facing_));
        for (std::size_t slot = 0; slot < RackSlots; ++slot) {
            const auto index = rackPage_ * RackSlots + slot;
            if (index >= rackDraft_.size()) break;
            const auto tile = rackDraft_[index];
            const bool staged = std::find(rack_.tiles.begin(), rack_.tiles.end(), tile) == rack_.tiles.end();
            AddTile(objects_, tile, ColumnX(slot % Columns), RowZ(slot / Columns, RackZ), facing_,
                    selected(Zone::Rack, 0, index), staged);
        }
    }
    const std::array enabled{
        tablePage_ > 0, tablePage_ + 1 < TablePages(), CanEdit(), CanEdit(), CanEdit(),
        rackPage_ > 0, rackPage_ + 1 < RackPages()
    };
    for (std::size_t index = 0; index < Buttons.size(); ++index) {
        if (index >= PreviousRack && !Participating()) break;
        const auto& button = Buttons[index];
        const auto tint = enabled[index] ? XMFLOAT4{0.38f, 0.65f, 0.55f, 1} : Tray;
        objects_.push_back(Part(RoomShape::Box, RoomMaterial::Stone, {button.x, Top + 0.017f, button.z},
                               {0.165f, 0.034f, 0.116f}, tint, facing_));
        objects_.push_back(Glyph(button.glyph, button.x, TileFace + 0.0007f, button.z, 0.075f, 0.068f,
                                enabled[index] ? Ivory : XMFLOAT4{0.47f, 0.49f, 0.43f, 1}, facing_));
    }
}

void RummikubScene::SelectSlot(Slot slot)
{
    if (slot.zone == Zone::Table && (LockedRow(slot.row) || slot.row > draft_.size())) return;
    if (selected_) {
        if (selected_->zone == slot.zone && selected_->row == slot.row && selected_->column == slot.column) {
            selected_.reset();
        } else {
            MoveSelected(slot);
        }
    } else if (slot.zone == Zone::Rack ? slot.column < rackDraft_.size() :
               slot.row < draft_.size() && slot.column < draft_[slot.row].size()) {
        selected_ = slot;
    }
    RefreshObjects();
}

void RummikubScene::MoveSelected(Slot slot)
{
    const auto source = *selected_;
    if (slot.zone == Zone::Table) {
        if (slot.row == draft_.size()) draft_.emplace_back();
        const auto size = draft_[slot.row].size();
        if (size == lobby::RummikubMeldLimit && !(source.zone == Zone::Table && source.row == slot.row)) return;
    }
    auto& from = source.zone == Zone::Rack ? rackDraft_ : draft_[source.row];
    auto& to = slot.zone == Zone::Rack ? rackDraft_ : draft_[slot.row];
    auto insertion = std::min(slot.column, to.size());
    if (&from == &to && source.column < insertion) --insertion;
    const auto tile = from[source.column];
    from.erase(from.begin() + source.column);
    to.insert(to.begin() + insertion, tile);
    selected_.reset();
    std::erase_if(draft_, [](const auto& row) { return row.empty(); });
    tablePage_ = std::min(tablePage_, TablePages() - 1);
    rackPage_ = std::min(rackPage_, RackPages() - 1);
}

std::optional<lobby::Request> RummikubScene::UseControl(std::size_t control)
{
    if (control == PreviousTable && tablePage_ > 0) --tablePage_;
    if (control == NextTable && tablePage_ + 1 < TablePages()) ++tablePage_;
    if (control == PreviousRack && rackPage_ > 0) --rackPage_;
    if (control == NextRack && rackPage_ + 1 < RackPages()) ++rackPage_;
    if (CanEdit()) {
        if (control == CancelEdit) {
            Restore();
            return std::nullopt;
        }
        if (control == DrawTile || control == SubmitTiles) {
            pending_ = true;
            selected_.reset();
            tablePage_ = std::min(tablePage_, TablePages() - 1);
            rackPage_ = std::min(rackPage_, RackPages() - 1);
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
    if (action != ScenePointer::Click || !focus_.FirstPerson() || !focus_.Ready()) return std::nullopt;
    const auto hit = renderer.PointOnPlane(point, TileFace);
    if (hit && hit->x * hit->x + hit->z * hit->z <= 1.20f * 1.20f) {
        if (!focus_.LookingAtTable()) {
            if (const auto look = focus_.LookAtTable()) return *look;
            return std::nullopt;
        }
        XMFLOAT3 local;
        XMStoreFloat3(&local, XMVector3TransformCoord(XMLoadFloat3(&*hit), XMMatrixRotationY(-facing_)));
        for (std::size_t index = 0; index < Buttons.size(); ++index) {
            if (index >= PreviousRack && !Participating()) break;
            const auto& button = Buttons[index];
            if (std::abs(local.x - button.x) <= 0.083f && std::abs(local.z - button.z) <= 0.059f) {
                return UseControl(index);
            }
        }
        if (CanEdit()) {
            const long column = std::lround((local.x - ColumnX(0)) / PitchX);
            if (column >= 0 && column < static_cast<long>(Columns)) {
                const auto tileColumn = static_cast<std::size_t>(column);
                for (std::size_t row = 0; row < TableRows; ++row) {
                    if (std::abs(local.z - RowZ(row, TableZ)) < PitchZ / 2) {
                        SelectSlot({Zone::Table, tablePage_ * TableRows + row, tileColumn});
                        return std::nullopt;
                    }
                }
                for (std::size_t row = 0; row < RackRows; ++row) {
                    if (std::abs(local.z - RowZ(row, RackZ)) < PitchZ / 2) {
                        SelectSlot({Zone::Rack, 0, rackPage_ * RackSlots + row * Columns + tileColumn});
                        return std::nullopt;
                    }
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

std::size_t RummikubScene::BuildTurnIndicators(const lobby::S2C_RoomState& room, std::span<RoomObject, 4> objects) const
{
    if (state_.turn == 0) return 0;
    const auto seats = std::span(room.seats).first(room.capacity);
    const auto active = std::find_if(seats.begin(), seats.end(),
                                     [&](const auto& seat) { return seat.id == state_.turn; });
    if (active == seats.end()) return 0;

    const float seatFacing = RoomSeatFacing(static_cast<std::size_t>(active - seats.begin()), room.capacity);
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
    objects[2] = Part(RoomShape::Box, RoomMaterial::Plaster, {0, Top + 0.027f, RackZ + 0.086f},
                      {1.64f, 0.006f, 0.015f}, rail, facing_, 1.4f);
    objects[3] = Part(RoomShape::Box, RoomMaterial::Plaster, {0, Top + 0.027f, RackZ - PitchZ - 0.086f},
                      {1.64f, 0.006f, 0.015f}, rail, facing_, 1.4f);
    return 4;
}

bool RummikubScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    std::array<RoomObject, 4> turnObjects{};
    const auto* state = room.Room();
    const auto count = state ? BuildTurnIndicators(*state, turnObjects) : 0;
    return DrawWorld(renderer, room, focus_.Camera(), lobby::Game::Rummikub, false,
                     {objects_, std::span(turnObjects).first(count)},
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

    auto details = L"더미 " + std::to_wstring(state_.poolCount) + L"장  ·  테이블 " +
                   std::to_wstring(tablePage_ + 1) + L"/" + std::to_wstring(TablePages());
    if (Participating()) {
        details += L"  ·  받침대 " + std::to_wstring(rackPage_ + 1) + L"/" + std::to_wstring(RackPages());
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
    room.DrawPanel(dc, area, status, L"숫자 공방", titleLine, false, false, details, counts);
    const std::wstring_view actions = state_.poolCount ? L"타일 → 놓을 곳  |  + 뽑기  ✓ 제출  × 취소" :
                                                         L"타일 → 놓을 곳  |  + 패스  ✓ 제출  × 취소";
    if (CanEdit()) {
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
