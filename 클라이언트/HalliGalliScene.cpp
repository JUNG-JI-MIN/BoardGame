#include "HalliGalliScene.h"

#include <algorithm>
#include <cassert>
#include <random>

namespace halli_galli {
using namespace lobby;

Match::Match(const std::array<Player, MaxRoomSeats>& seats, std::uint32_t matchId, std::uint32_t seed)
{
    assert(matchId != 0 && HasEnoughPlayers(Game::HalliGalli, seats));
    state_.matchId = matchId;
    std::mt19937 random(seed);
    constexpr int combinations = HalliGalliFruitCount * HalliGalliMaxAmount;
    static_assert(HalliGalliDeckSize % combinations == 0);
    for (std::uint8_t seat = 0; seat < seats.size(); ++seat) {
        if (!IsPlayingSeat(Game::HalliGalli, seat) || seats[seat].id == 0) continue;
        state_.seats[seat] = {seats[seat].id, HalliGalliDeckSize, 0, {}};
        auto& deck = decks_[seat];
        for (int copy = 0; copy < HalliGalliDeckSize / combinations; ++copy) {
            for (std::uint8_t fruit = 1; fruit <= HalliGalliFruitCount; ++fruit) {
                for (std::uint8_t amount = 1; amount <= HalliGalliMaxAmount; ++amount) {
                    deck.push_back({static_cast<HalliGalliFruit>(fruit), amount});
                }
            }
        }
        std::shuffle(deck.begin(), deck.end(), random);
        if (state_.turn == HalliGalliNoSeat) state_.turn = seat;
    }
}

std::optional<HalliGalliRejection> Match::Play(PlayerId id, const C2S_HalliGalliAction& request)
{
    if (request.matchId != state_.matchId || request.revision != state_.revision) {
        return HalliGalliRejection::Stale;
    }
    if (Finished()) return HalliGalliRejection::NoMatch;
    const auto player = std::find_if(state_.seats.begin(), state_.seats.end(), [id](const auto& seat) {
        return seat.id == id && seat.CanPlay();
    });
    if (player == state_.seats.end()) return HalliGalliRejection::Inactive;
    const auto seat = static_cast<std::uint8_t>(player - state_.seats.begin());
    switch (request.action) {
    case HalliGalliAction::Flip:
        if (seat != state_.turn) return HalliGalliRejection::WrongTurn;
        Flip(seat);
        break;
    case HalliGalliAction::Ring:
        if (!state_.bellOpen) return HalliGalliRejection::BellClosed;
        Ring(seat);
        break;
    default:
        return HalliGalliRejection::Stale;
    }
    state_.actor = seat;
    state_.lastAction = request.action;
    ++state_.revision;
    ResolveTurn();
    return std::nullopt;
}

void Match::StartRound()
{
    ++state_.round;
    revealedThisRound_.fill(false);
}

void Match::Flip(std::uint8_t seat)
{
    auto& player = state_.seats[seat];
    if (revealedThisRound_[seat]) StartRound();
    revealedThisRound_[seat] = true;
    auto& deck = decks_[seat];
    player.face = deck.front();
    deck.pop_front();
    piles_[seat].push_back(player.face);
    --player.remaining;
    ++player.pileSize;
    state_.bellOpen = std::any_of(state_.seats.begin(), state_.seats.end(), [](const auto& other) {
        return other.CanPlay() && other.face.amount != 0;
    });
    state_.turn = static_cast<std::uint8_t>((seat + 1) % state_.seats.size());
}

void Match::Ring(std::uint8_t seat)
{
    std::array<int, static_cast<std::size_t>(HalliGalliFruit::Starfruit) + 1> totals{};
    for (const auto& player : state_.seats) {
        if (player.CanPlay()) totals[static_cast<std::size_t>(player.face.fruit)] += player.face.amount;
    }

    // The first processed ring closes this reveal even when the total was wrong.
    state_.bellOpen = false;
    state_.ringer = seat;
    state_.correctRing = std::find(totals.begin() + 1, totals.end(), HalliGalliTarget) != totals.end();
    auto& deck = decks_[seat];
    if (state_.correctRing) {
        for (std::size_t other = 0; other < state_.seats.size(); ++other) {
            auto& pile = piles_[other];
            deck.insert(deck.end(), pile.begin(), pile.end());
            pile.clear();
            state_.seats[other].face = {};
            state_.seats[other].pileSize = 0;
        }
        state_.seats[seat].remaining = static_cast<std::uint8_t>(deck.size());
        StartRound();
    } else {
        deck.pop_front();
        --state_.seats[seat].remaining;
    }
}

void Match::ResolveTurn()
{
    const auto alive = std::count_if(state_.seats.begin(), state_.seats.end(),
                                     [](const auto& seat) { return seat.CanPlay(); });
    while (!state_.seats[state_.turn].CanPlay()) {
        state_.turn = static_cast<std::uint8_t>((state_.turn + 1) % state_.seats.size());
    }
    if (alive == 1) {
        state_.winner = state_.turn;
        state_.turn = HalliGalliNoSeat;
        state_.bellOpen = false;
    }
}

}

#ifndef HALLI_GALLI_MATCH_ONLY

#include "LobbyScene.h"

#include <cmath>

namespace {
using namespace DirectX;
using namespace lobby;

constexpr float Tabletop = 1.008f;
constexpr float CardWidth = 0.29f;
constexpr float CardLength = 0.36f;
constexpr float CardHeight = 0.012f;
constexpr float CardFaceEmission = 0.065f;
constexpr float FlipTime = 0.24f;
constexpr float RingTime = 0.38f;
constexpr float CollectTime = 0.86f;
constexpr float SlideTime = 0.48f;
constexpr float TurnMarkerTime = 0.32f;

constexpr XMFLOAT4 Ivory{1.0f, 0.98f, 0.92f, 1};
constexpr XMFLOAT4 Gold{1.0f, 0.76f, 0.33f, 1};
constexpr XMFLOAT4 Teal{0.31f, 0.84f, 0.76f, 1};
constexpr XMFLOAT4 Dim{0.46f, 0.47f, 0.49f, 1};

constexpr std::array<std::array<RoomMaterial, HalliGalliMaxAmount>, HalliGalliFruitCount> Faces{{
    {RoomMaterial::HalliWatermelon1, RoomMaterial::HalliWatermelon2, RoomMaterial::HalliWatermelon3,
     RoomMaterial::HalliWatermelon4, RoomMaterial::HalliWatermelon5},
    {RoomMaterial::HalliBanana1, RoomMaterial::HalliBanana2, RoomMaterial::HalliBanana3,
     RoomMaterial::HalliBanana4, RoomMaterial::HalliBanana5},
    {RoomMaterial::HalliGrape1, RoomMaterial::HalliGrape2, RoomMaterial::HalliGrape3,
     RoomMaterial::HalliGrape4, RoomMaterial::HalliGrape5},
    {RoomMaterial::HalliStarfruit1, RoomMaterial::HalliStarfruit2, RoomMaterial::HalliStarfruit3,
     RoomMaterial::HalliStarfruit4, RoomMaterial::HalliStarfruit5},
}};

XMFLOAT3 SeatAt(std::size_t seat, std::size_t capacity, float radius, float y)
{
    return RoomSeatPoint(seat, capacity, y, ChairDistance - radius);
}

XMFLOAT3 DeckAt(std::size_t seat, std::size_t capacity)
{
    return SeatAt(seat, capacity, 1.02f, Tabletop + CardHeight * 0.5f);
}

int DeckLayers(std::uint8_t remaining)
{
    return std::min(3, static_cast<int>(remaining));
}

XMFLOAT3 DeckTopAt(std::size_t seat, std::size_t capacity, std::uint8_t remaining)
{
    auto deck = DeckAt(seat, capacity);
    deck.y += 0.007f + CardHeight * static_cast<float>(std::max(0, DeckLayers(remaining) - 1));
    return deck;
}

XMFLOAT3 PileCardAt(std::size_t seat, std::size_t capacity, int layer)
{
    const float spread = 0.007f * static_cast<float>(layer % 3 - 1);
    const float angle = RoomSeatFacing(seat, capacity);
    auto at = SeatAt(seat, capacity, 0.61f,
                     Tabletop + CardHeight * 0.5f + 0.007f + 0.064f * static_cast<float>(layer) / (static_cast<float>(layer) + 14.0f));
    at.x += spread * std::cos(angle);
    at.z -= spread * std::sin(angle);
    return at;
}

RoomMaterial FaceMaterial(HalliGalliCard card)
{
    if (card.amount == 0) return RoomMaterial::HalliCardBack;
    return Faces[static_cast<std::size_t>(card.fruit) - 1][card.amount - 1];
}

RoomObject Part(RoomShape shape, RoomMaterial material, XMFLOAT3 at, XMFLOAT3 scale,
                XMFLOAT4 tint, float emission = 0, float angle = 0)
{
    return MakeRoomObject(shape, material, XMMatrixScaling(scale.x, scale.y, scale.z) *
                          XMMatrixRotationY(angle) * XMMatrixTranslation(at.x, at.y, at.z), tint, emission);
}

bool OnDisc(const std::optional<XMFLOAT3>& point, float radius)
{
    return point && point->x * point->x + point->z * point->z <= radius * radius;
}

std::wstring SeatName(const Player& seat, int maxCharacters)
{
    auto name = ToWide(seat.name);
    if (name.size() > static_cast<std::size_t>(maxCharacters)) {
        name.resize(static_cast<std::size_t>(maxCharacters - 1));
        if (!name.empty() && name.back() >= 0xD800 && name.back() <= 0xDBFF) name.pop_back();
        name += L"…";
    }
    return name;
}
}

const std::vector<RoomObject>& HalliGalliTable()
{
    static const std::vector<RoomObject> parts{
        Part(RoomShape::Cylinder, RoomMaterial::Stone, {0, 1.022f, 0}, {0.53f, 0.026f, 0.53f},
             {0.24f, 0.39f, 0.35f, 1}),
        Part(RoomShape::Cylinder, RoomMaterial::Brass, {0, 1.045f, 0}, {0.41f, 0.025f, 0.41f}, Gold),
        Part(RoomShape::Sphere, RoomMaterial::Brass, {0, 1.066f, 0}, {0.36f, 0.21f, 0.36f}, Ivory, 0.09f),
        Part(RoomShape::Cylinder, RoomMaterial::Stone, {0, 1.176f, 0}, {0.075f, 0.07f, 0.075f}, Dim),
        Part(RoomShape::Cylinder, RoomMaterial::Brass, {0, 1.208f, 0}, {0.125f, 0.028f, 0.125f}, Gold, 0.13f),
    };
    return parts;
}

HalliGalliScene::HalliGalliScene(const S2C_RoomState& room, const RoomCamera& entry)
    : focus_(std::span(room.seats).first(room.capacity), room.self, entry, Tabletop, 2.02f, true),
      seats_(room.seats), capacity_(room.capacity)
{
    tableObjects_.reserve(MaxRoomSeats * 7);
    labels_.reserve(MaxRoomSeats);
}

void HalliGalliScene::Update(float seconds)
{
    focus_.Update(seconds);
    animationTime_ = std::max(0.0f, animationTime_ - seconds);
    turnMarkerTime_ = std::max(0.0f, turnMarkerTime_ - seconds);
    if (collection_) {
        collection_->time -= seconds;
        if (collection_->time <= 0) collection_.reset();
    }
}

bool HalliGalliScene::ApplyHalliGalliState(const S2C_HalliGalliState& state)
{
    for (std::size_t seat = 0; seat < seats_.size(); ++seat) {
        if (state.seats[seat].id != seats_[seat].id) return false;
    }
    if (state_.matchId != 0 && state.matchId != state_.matchId) return false;
    if (state_.matchId != 0 && state.revision <= state_.revision) return true;
    if (pending_ && state.actor == focus_.Seat() && state.revision == pending_->revision + 1) {
        pending_.reset();
    }

    HalliGalliCard previousFace;
    if (state.actor != HalliGalliNoSeat) {
        if (state.lastAction == HalliGalliAction::Flip) {
            previousFace = state_.seats[state.actor].face;
        } else if (state.correctRing && state_.matchId != 0) {
            collection_ = Collection{state_.seats, state.ringer, CollectTime};
        }
    }
    if (state.turn != state_.turn) turnMarkerTime_ = state.turn == HalliGalliNoSeat ? 0 : TurnMarkerTime;
    state_ = state;
    hover_.reset();
    animationTime_ = state_.actor == HalliGalliNoSeat ? 0 :
        state_.lastAction == HalliGalliAction::Flip ? FlipTime : RingTime;
    RefreshTable(previousFace);
    return true;
}

bool HalliGalliScene::ApplyHalliGalliRejection(const S2C_HalliGalliRejected& rejection)
{
    if (!pending_ || pending_->matchId != rejection.matchId || pending_->revision != rejection.revision) return false;
    OnRejection();
    return true;
}

void HalliGalliScene::RefreshTable(HalliGalliCard previousFace)
{
    tableObjects_.clear();
    labels_.clear();
    animatedCard_.reset();

    for (std::size_t seat = 0; seat < capacity_; ++seat) {
        const auto& player = state_.seats[seat];
        if (player.id == 0) continue;
        const auto angle = RoomSeatFacing(seat, capacity_);
        const bool turn = state_.turn == seat;
        const auto turnColor = seat == static_cast<std::size_t>(focus_.Seat()) ? Gold : Teal;
        const auto deck = DeckAt(seat, capacity_);
        if (player.CanPlay()) {
            const auto slot = SeatAt(seat, capacity_, 0.61f, Tabletop);
            tableObjects_.push_back(Part(RoomShape::Box, RoomMaterial::Felt, slot,
                                        {0.34f, 0.007f, 0.40f}, {0.41f, 0.58f, 0.52f, 1}, 0.0f, angle));
            tableObjects_.push_back(Part(RoomShape::Box, RoomMaterial::Stone, {deck.x, Tabletop, deck.z},
                                        {0.32f, 0.009f, 0.40f}, turn ? turnColor : Dim, turn ? 0.50f : 0.0f, angle));
            for (int layer = 0; layer < DeckLayers(player.remaining); ++layer) {
                auto at = deck;
                at.y += 0.007f + CardHeight * static_cast<float>(layer);
                tableObjects_.push_back(Part(RoomShape::Box, RoomMaterial::HalliCardBack, at,
                                            {CardWidth, CardHeight, CardLength}, Ivory, 0.16f, angle));
            }
        }
        const bool flipping = state_.lastAction == HalliGalliAction::Flip && state_.actor == seat;
        const int settled = player.pileSize - static_cast<int>(flipping);
        const auto tint = player.CanPlay() ? Ivory : Dim;
        if (settled > 1) {
            auto body = PileCardAt(seat, capacity_, settled - 1);
            const float height = body.y - Tabletop;
            body.y = Tabletop + height * 0.5f;
            tableObjects_.push_back(Part(RoomShape::Box, RoomMaterial::Plaster, body,
                                        {CardWidth, height, CardLength}, tint, 0.05f, angle));
        }
        if (settled > 0) {
            const auto at = PileCardAt(seat, capacity_, settled - 1);
            tableObjects_.push_back(Part(RoomShape::Box, FaceMaterial(flipping ? previousFace : player.face), at,
                                        {CardWidth, CardHeight, CardLength}, tint, CardFaceEmission, angle));
        }
        if (flipping) {
            animatedCard_ = Part(RoomShape::Box, FaceMaterial(player.face),
                                 PileCardAt(seat, capacity_, player.pileSize - 1),
                                 {CardWidth, CardHeight, CardLength}, tint, CardFaceEmission, angle);
        }

        const auto name = seat == static_cast<std::size_t>(focus_.Seat()) ? L"나" : SeatName(seats_[seat], 5);
        auto label = std::to_wstring(player.remaining) + L"장 · " + name;
        labels_.push_back({SeatAt(seat, capacity_, 1.29f, Tabletop + 0.025f), std::move(label), 110, turn});
    }
}

bool HalliGalliScene::CanAct() const
{
    const auto self = static_cast<std::size_t>(focus_.Seat());
    return state_.matchId != 0 && !pending_ && !collection_ && !CanReturnToLobby() && state_.seats[self].CanPlay();
}

Request HalliGalliScene::BeginAction(HalliGalliAction action)
{
    pending_ = C2S_HalliGalliAction{state_.matchId, state_.revision, action};
    hover_.reset();
    return *pending_;
}

std::optional<Request> HalliGalliScene::KeyDown(WPARAM key)
{
    if (key != VK_SPACE || !CanRing()) return std::nullopt;
    return BeginAction(HalliGalliAction::Ring);
}

std::array<RoomObject, 3> HalliGalliScene::TurnMarker() const
{
    const auto deck = DeckTopAt(state_.turn, capacity_, state_.seats[state_.turn].remaining);
    const auto& eye = focus_.Camera().eye;
    const float facing = std::atan2(eye.x - deck.x, eye.z - deck.z);
    const bool self = state_.turn == focus_.Seat();
    const auto color = self ? Gold : Teal;
    const float progress = turnMarkerTime_ / TurnMarkerTime;
    const auto anchor = XMMatrixRotationY(facing) *
        XMMatrixTranslation(deck.x, deck.y + 0.055f + 0.09f * progress * progress, deck.z);
    const auto bar = [&](float x, float y, float length, float rotation) {
        return MakeRoomObject(RoomShape::Box, RoomMaterial::Plaster,
            XMMatrixScaling(0.030f, length, 0.025f) * XMMatrixRotationZ(rotation) *
            XMMatrixTranslation(x, y, 0) * anchor, color, 0.86f + progress * 0.46f);
    };
    return {bar(0, 0.111f, 0.150f, 0), bar(-0.041f, 0.044f, 0.126f, XM_PIDIV4),
            bar(0.041f, 0.044f, 0.126f, -XM_PIDIV4)};
}

std::optional<HalliGalliAction> HalliGalliScene::ActionAt(POINT point, const RoomRenderer& renderer) const
{
    const auto self = static_cast<std::size_t>(focus_.Seat());
    if (!focus_.LookingAtTable() || !focus_.Ready() || !CanAct()) return std::nullopt;
    if (state_.bellOpen && (OnDisc(renderer.PointOnPlane(point, 1.15f), 0.20f) ||
                            OnDisc(renderer.PointOnPlane(point, 1.046f), 0.215f))) {
        return HalliGalliAction::Ring;
    }
    if (state_.turn != self) return std::nullopt;
    const auto deck = DeckTopAt(self, capacity_, state_.seats[self].remaining);
    const auto hit = renderer.PointOnPlane(point, deck.y + CardHeight * 0.5f);
    if (!hit) return std::nullopt;
    const float angle = RoomSeatFacing(self, capacity_);
    const float dx = hit->x - deck.x, dz = hit->z - deck.z;
    if (std::abs(dx * std::cos(angle) - dz * std::sin(angle)) <= CardWidth * 0.5f + 0.038f &&
        std::abs(dx * std::sin(angle) + dz * std::cos(angle)) <= CardLength * 0.5f + 0.038f) {
        return HalliGalliAction::Flip;
    }
    return std::nullopt;
}

std::optional<Request> HalliGalliScene::Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer)
{
    if (action == ScenePointer::Leave) {
        hover_.reset();
        return std::nullopt;
    }
    hover_ = ActionAt(point, renderer);
    if (action != ScenePointer::Click) return std::nullopt;
    if (hover_) return BeginAction(*hover_);
    if (const auto seat = renderer.PlayerAt(point)) {
        if (const auto look = focus_.LookAtPlayer(*seat)) return *look;
    }
    if (OnDisc(renderer.PointOnPlane(point, Tabletop), 1.45f)) {
        if (const auto look = focus_.LookAtTable()) return *look;
    }
    return std::nullopt;
}

std::size_t HalliGalliScene::DrawCollection(std::span<RoomObject> cards) const
{
    if (!collection_) return 0;
    const auto winner = collection_->winner;
    const auto deck = DeckTopAt(winner, capacity_, state_.seats[winner].remaining);
    const float deckAngle = RoomSeatFacing(winner, capacity_);
    const float elapsed = CollectTime - collection_->time;
    std::size_t written = 0;
    for (std::size_t seat = 0; seat < capacity_; ++seat) {
        const auto& pile = collection_->from[seat];
        const float sourceAngle = RoomSeatFacing(seat, capacity_);
        const float angleDelta = std::remainder(deckAngle - sourceAngle, XM_2PI);
        for (int depth = 0; depth < pile.pileSize; ++depth) {
            const float delay = 0.026f * static_cast<float>(seat) +
                                0.23f * static_cast<float>(depth) / static_cast<float>(pile.pileSize);
            const float t = std::max(0.0f, (elapsed - delay) / SlideTime);
            if (t >= 1) continue;
            const float eased = t * t * (3 - 2 * t);
            const auto source = PileCardAt(seat, capacity_, pile.pileSize - 1 - depth);
            const XMFLOAT3 at{
                std::lerp(source.x, deck.x, eased),
                std::lerp(source.y, deck.y, eased) + (0.22f + 0.035f * static_cast<float>(seat % 3)) * std::sin(t * XM_PI),
                std::lerp(source.z, deck.z, eased)
            };
            const auto material = depth == 0 && t < 0.78f ? FaceMaterial(pile.face) : RoomMaterial::HalliCardBack;
            const auto tint = pile.CanPlay() || t > 0 ? Ivory : Dim;
            cards[written++] = Part(RoomShape::Box, material, at, {CardWidth, CardHeight, CardLength},
                                    tint, CardFaceEmission, sourceAngle + angleDelta * eased);
        }
    }
    return written;
}

bool HalliGalliScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    std::optional<RoomObject> card = animatedCard_;
    if (card && animationTime_ > 0) {
        const float t = 1 - animationTime_ / FlipTime;
        const auto seat = state_.actor;
        const auto& player = state_.seats[seat];
        const auto deck = DeckTopAt(seat, capacity_, static_cast<std::uint8_t>(player.remaining + 1));
        const auto face = PileCardAt(seat, capacity_, player.pileSize - 1);
        const XMFLOAT3 at{std::lerp(deck.x, face.x, t), std::lerp(deck.y, face.y, t) + 0.13f * std::sin(t * XM_PI),
                          std::lerp(deck.z, face.z, t)};
        const auto material = t < 0.5f ? RoomMaterial::HalliCardBack : card->material;
        const float width = CardWidth * std::max(0.10f, std::abs(std::cos(t * XM_PI)));
        card = Part(RoomShape::Box, material, at, {width, CardHeight, CardLength}, card->tint,
                    CardFaceEmission, RoomSeatFacing(seat, capacity_));
    }

    std::optional<RoomObject> effect;
    if (animationTime_ > 0 && state_.lastAction == HalliGalliAction::Ring) {
        const float t = animationTime_ / RingTime;
        const float diameter = std::lerp(0.92f, 0.48f, t);
        const XMFLOAT4 color = state_.correctRing ? XMFLOAT4{0.43f, 0.96f, 0.72f, 0.6f * t}
                                                 : XMFLOAT4{1.0f, 0.29f, 0.21f, 0.6f * t};
        effect = Part(RoomShape::Cylinder, RoomMaterial::Stone, {0, Tabletop + 0.01f, 0},
                      {diameter, 0.008f, diameter}, color, 0.9f);
    } else if (hover_ == HalliGalliAction::Ring) {
        effect = Part(RoomShape::Cylinder, RoomMaterial::Brass, {0, Tabletop + 0.008f, 0},
                      {0.59f, 0.012f, 0.59f}, Gold, 0.46f);
    } else if (hover_ == HalliGalliAction::Flip) {
        const auto deck = DeckAt(static_cast<std::size_t>(focus_.Seat()), capacity_);
        effect = Part(RoomShape::Box, RoomMaterial::Stone, deck, {0.35f, 0.012f, 0.43f}, Teal, 0.55f,
                      RoomSeatFacing(static_cast<std::size_t>(focus_.Seat()), capacity_));
    }
    const auto arrow = state_.turn < capacity_ ? std::optional{TurnMarker()} : std::nullopt;
    const auto marker = arrow ? std::span<const RoomObject>(*arrow) : std::span<const RoomObject>{};
    const auto keyHint = CanReturnToLobby() ? std::nullopt :
        std::optional{RoomKeyHint{L"🔔", L"SPACE", CanRing()}};

    std::array<RoomObject, HalliGalliMaxCards> moving;
    const auto collected = std::span(moving).first(DrawCollection(moving));
    const auto span = [](const auto& object) {
        return object ? std::span<const RoomObject>(&*object, 1) : std::span<const RoomObject>{};
    };
    return DrawWorld(renderer, room, focus_.Camera(), Game::HalliGalli, false,
                     {HalliGalliTable(), tableObjects_, span(card), collected, span(effect), marker},
                     focus_.FirstPerson() ? focus_.Seat() : -1, focus_.HeadPoses(), true,
                     focus_.LookingAtTable() && focus_.Ready() ? std::span<const RoomWorldLabel>(labels_)
                                                              : std::span<const RoomWorldLabel>{}, keyHint);
}

void HalliGalliScene::DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const
{
    const auto self = static_cast<std::size_t>(focus_.Seat());
    std::wstring title = L"할리갈리";
    std::wstring turn;
    if (CanReturnToLobby()) {
        title += L" · 경기 종료";
        turn = SeatName(seats_[state_.winner], 10) + L" 승리";
    } else {
        turn = std::to_wstring(state_.round) + L"라운드";
    }

    std::wstring result;
    if (state_.ringer != HalliGalliNoSeat) {
        result = SeatName(seats_[state_.ringer], 7) +
                 (state_.correctRing ? L" 정답 · 공개 더미 획득" : L" 오답 · 본인 1장 감소");
    } else {
        result = L"생존자 더미 맨 위의 같은 과일을 합산";
    }

    std::wstring hint;
    if (CanReturnToLobby()) hint = L"방장이 대기실로 돌아갈 수 있습니다";
    else if (!focus_.LookingAtTable()) hint = L"테이블을 클릭해 시점 복귀";
    else if (!state_.seats[self].CanPlay()) hint = L"카드 소진 · 관전 중";
    else if (pending_) hint = L"호스트 판정 대기 중";
    else if (state_.turn == self) hint = state_.bellOpen ? L"내 더미 공개 · SPACE로 종 치기" : L"내 카드 더미를 클릭해 공개";
    else hint = SeatName(seats_[state_.turn], 8) + (state_.bellOpen ? L" 차례 · SPACE로 종 치기" : L" 차례");

    room.DrawPanel(dc, area, status, title, turn, false, false, result, hint);
}

#endif
