#include "UnoScene.h"

#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace uno {
using namespace lobby;

bool CanPlay(UnoCard card, const S2C_UnoState& state)
{
    return card.color == UnoColor::Wild || card.color == state.activeColor ||
           (card.mark <= UnoMark::Seven && card.mark == state.top.mark);
}

Match::Match(const std::array<Player, MaxRoomSeats>& seats, std::mt19937::result_type seed) : random_(seed)
{
    std::size_t participants = 0;
    for (std::size_t seat = 0; seat < seats.size(); ++seat) {
        players_[seat] = seats[seat].id;
        if (players_[seat]) {
            if (std::find(players_.begin(), players_.begin() + seat, players_[seat]) != players_.begin() + seat) {
                throw std::invalid_argument("Duplicate Prism Relay player");
            }
            hands_[seat].reserve(UnoDeckSize);
            ++participants;
        }
    }
    if (participants < DuelSeats) throw std::invalid_argument("Prism Relay needs at least two players");

    deck_.reserve(UnoDeckSize);
    discards_.reserve(UnoDeckSize);
    for (const auto color : {UnoColor::Coral, UnoColor::Gold, UnoColor::Jade, UnoColor::Iris}) {
        for (std::uint8_t number = 0; number <= static_cast<std::uint8_t>(UnoMark::Seven); ++number) {
            deck_.insert(deck_.end(), 2, UnoCard{color, static_cast<UnoMark>(number)});
        }
        deck_.push_back({color, UnoMark::Leap});
        deck_.push_back({color, UnoMark::Reverse});
    }
    deck_.insert(deck_.end(), 4, UnoCard{UnoColor::Wild, UnoMark::Prism});
    std::shuffle(deck_.begin(), deck_.end(), random_);
    for (int round = 0; round < 5; ++round) {
        for (std::size_t seat = 0; seat < players_.size(); ++seat) {
            if (!players_[seat]) continue;
            hands_[seat].push_back(deck_.back());
            deck_.pop_back();
        }
    }
    const auto opening = std::find_if(deck_.rbegin(), deck_.rend(),
        [](UnoCard card) { return card.mark <= UnoMark::Seven; });
    discards_.push_back(*opening); // Even at six seats, the deal cannot exhaust the number cards.
    deck_.erase(std::prev(opening.base()));
    state_.activeColor = discards_.back().color;
    turnSeat_ = static_cast<std::size_t>(std::find_if(players_.begin(), players_.end(),
        [](PlayerId player) { return player != 0; }) - players_.begin());
    state_.turn = players_[turnSeat_];
    Publish();
}

bool Match::Participates(PlayerId player) const
{
    return player != 0 && std::find(players_.begin(), players_.end(), player) != players_.end();
}

std::optional<S2C_UnoHand> Match::HandFor(PlayerId player) const
{
    if (!Participates(player)) return std::nullopt;
    const auto seat = std::find(players_.begin(), players_.end(), player) - players_.begin();
    return S2C_UnoHand{state_.revision, hands_[seat]};
}

std::optional<Error> Match::CheckTurn(PlayerId player, std::uint32_t revision) const
{
    if (!Participates(player)) return Error::SpectatorCannotMove;
    if (!state_.turn) return Error::GameNotPlaying;
    if (player != state_.turn) return Error::WrongTurn;
    if (revision != state_.revision) return Error::StaleUnoTurn;
    return std::nullopt;
}

std::optional<Error> Match::Play(PlayerId player, const C2S_UnoPlay& action)
{
    if (const auto error = CheckTurn(player, action.revision)) return error;
    auto& hand = hands_[turnSeat_];
    if (action.index >= hand.size()) return Error::IllegalUnoAction;
    const auto card = hand[action.index];
    const bool wild = card.color == UnoColor::Wild;
    if (!CanPlay(card, state_) || (wild ? action.color >= UnoColor::Wild : action.color != UnoColor::Wild)) {
        return Error::IllegalUnoAction;
    }

    discards_.push_back(card);
    hand.erase(hand.begin() + action.index);
    state_.activeColor = wild ? action.color : card.color;
    if (hand.empty()) {
        state_.winner = player;
        state_.turn = 0;
    } else {
        if (card.mark == UnoMark::Reverse) state_.reversed = !state_.reversed;
        Advance(card.mark == UnoMark::Leap ? 2 : 1);
    }
    ++state_.revision;
    Publish();
    return std::nullopt;
}

std::optional<Error> Match::Draw(PlayerId player, const C2S_UnoDraw& action)
{
    if (const auto error = CheckTurn(player, action.revision)) return error;
    auto& hand = hands_[turnSeat_];
    if (!state_.canDraw) {
        if (std::any_of(hand.begin(), hand.end(), [&](UnoCard card) { return CanPlay(card, state_); })) {
            return Error::IllegalUnoAction;
        }
        // With only the top discard outside the hands, at least one wild is in play.
    } else {
        if (deck_.empty()) {
            const auto top = discards_.back();
            discards_.pop_back();
            deck_.swap(discards_);
            discards_.push_back(top);
            std::shuffle(deck_.begin(), deck_.end(), random_);
        }
        hand.push_back(deck_.back());
        deck_.pop_back();
    }
    Advance(1);
    ++state_.revision;
    Publish();
    return std::nullopt;
}

void Match::Advance(int steps)
{
    while (steps-- > 0) {
        do {
            turnSeat_ = (turnSeat_ + (state_.reversed ? MaxRoomSeats - 1 : 1)) % MaxRoomSeats;
        } while (!players_[turnSeat_]);
    }
    state_.turn = players_[turnSeat_];
}

void Match::Publish()
{
    state_.top = discards_.back();
    state_.drawCount = static_cast<std::uint8_t>(deck_.size());
    state_.canDraw = !deck_.empty() || discards_.size() > 1;
    for (std::size_t seat = 0; seat < hands_.size(); ++seat) {
        state_.counts[seat] = static_cast<std::uint8_t>(hands_[seat].size());
    }
}
}

#ifndef UNO_MATCH_ONLY
#include "LobbyScene.h"

#include <cmath>

namespace {
using namespace DirectX;
using namespace lobby;

constexpr float Tabletop = 1.007f;
constexpr float InputHeight = 1.023f;
constexpr float HandZ = -0.67f;
constexpr float ControlZ = -0.30f;
constexpr float PileZ = 0.17f;
constexpr float DeckX = -0.25f;
constexpr float DiscardX = 0.25f;
constexpr float HandWidth = 0.151f, HandDepth = 0.223f, HandLift = 0.013f, SelectedLift = 0.026f;
constexpr float PileWidth = 0.248f, PileDepth = 0.350f, DiscardLift = 0.019f;
constexpr float PlayDuration = 0.34f, DrawDuration = 0.37f, DrawStagger = 0.095f;
constexpr float HandSlideDuration = 0.18f;
constexpr float TurnGlowDuration = 0.85f;
constexpr std::size_t CardsPerPage = 7;
constexpr XMFLOAT4 Paper{1, 1, 1, 1};
constexpr XMFLOAT4 GoldEdge{1.0f, 0.66f, 0.24f, 1};
constexpr std::array<XMFLOAT4, 5> Colors{{
    {0.97f, 0.23f, 0.18f, 1}, {0.97f, 0.69f, 0.14f, 1},
    {0.12f, 0.75f, 0.51f, 1}, {0.51f, 0.38f, 0.97f, 1}, Paper
}};
constexpr std::array ColorNames{L"산호", L"황금", L"비취", L"보라"};

XMFLOAT4 Color(UnoColor color)
{
    return Colors[static_cast<std::size_t>(color)];
}

RoomMaterial CardFace(UnoMark mark)
{
    return static_cast<RoomMaterial>(static_cast<std::size_t>(RoomMaterial::UnoZero) +
                                     static_cast<std::size_t>(mark));
}

std::size_t HandPageCount(std::size_t size, std::size_t page)
{
    const auto first = page * CardsPerPage;
    return first < size ? std::min(CardsPerPage, size - first) : 0;
}

float HandX(std::size_t slot, std::size_t count)
{
    return (static_cast<float>(slot) - (static_cast<float>(count) - 1.0f) * 0.5f) * 0.18f;
}

float Ease(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

RoomObject Tile(float x, float z, float width, float depth, float height, float angle,
                RoomMaterial material, XMFLOAT4 tint, float emission = 0.0f, float localAngle = 0.0f)
{
    return MakeRoomObject(RoomShape::Box, material,
        XMMatrixScaling(width, 0.006f, depth) * XMMatrixRotationY(localAngle) * XMMatrixTranslation(x, height, z) *
            XMMatrixRotationY(angle), tint, emission);
}

struct CardPose {
    float x, z, lift, width, depth;
};

RoomObject FlyingCard(CardPose from, CardPose to, float progress, float facing,
                      RoomMaterial material, XMFLOAT4 tint, float roll)
{
    const float t = Ease(progress);
    const float arc = 0.19f * std::sin(XM_PI * t);
    const auto world = XMMatrixScaling(std::lerp(from.width, to.width, t), 0.006f,
                                      std::lerp(from.depth, to.depth, t)) *
        XMMatrixRotationZ(roll) *
        XMMatrixTranslation(std::lerp(from.x, to.x, t), Tabletop + std::lerp(from.lift, to.lift, t) + arc,
                            std::lerp(from.z, to.z, t)) * XMMatrixRotationY(facing);
    return MakeRoomObject(RoomShape::Box, material, world, tint, 0.25f);
}

void PanelLabel(HDC dc, RECT area, std::wstring_view text, COLORREF color, UINT align = DT_LEFT)
{
    SetTextColor(dc, color);
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &area,
              align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}
}

UnoScene::UnoScene(const lobby::S2C_RoomState& room, const RoomCamera& entry)
    : focus_(std::span(room.seats).first(room.capacity), room.self, entry, Tabletop, 1.49f),
      self_(room.self), seats_(room.seats), capacity_(room.capacity),
      facing_(RoomSeatFacing(static_cast<std::size_t>(focus_.Seat()), capacity_))
{
    focus_.LookAtTable();
    constexpr XMFLOAT4 handLight{0.21f, 0.95f, 0.74f, 1.0f};
    handLights_ = {
        Tile(-0.65f, HandZ, 0.024f, 0.27f, Tabletop + 0.008f, facing_, RoomMaterial::Brass, handLight, 0.85f),
        Tile(0.65f, HandZ, 0.024f, 0.27f, Tabletop + 0.008f, facing_, RoomMaterial::Brass, handLight, 0.85f)
    };
}

void UnoScene::Update(float seconds)
{
    focus_.Update(seconds);
    UpdateCardMotion(seconds);
    if (turnGlowRemaining_ > 0.0f && focus_.FirstPerson()) {
        turnGlowRemaining_ = std::max(0.0f, turnGlowRemaining_ - seconds);
        UpdateTurnGlow();
    }
}

bool UnoScene::Animating() const
{
    return focus_.Animating() || turnGlowRemaining_ > 0.0f || PlayInFlight() || drawnCards_;
}

bool UnoScene::PlayInFlight() const
{
    return playedCard_ && playedCard_->elapsed < PlayDuration;
}

void UnoScene::RefreshTurnArrow(lobby::PlayerId turn)
{
    turnArrow_.clear();
    turnGlowRemaining_ = 0.0f;
    if (turn == 0) return;
    const auto seat = std::find_if(seats_.begin(), seats_.end(), [turn](const auto& player) { return player.id == turn; });
    if (seat == seats_.end()) return;

    // Seat-local negative Z points outward from the center of the table.
    const float facing = RoomSeatFacing(static_cast<std::size_t>(seat - seats_.begin()), capacity_);
    const auto bar = [&](float x, float z, float depth, float localAngle) {
        turnArrow_.push_back(Tile(x, z, 0.036f, depth, Tabletop + 0.012f, facing,
                                  RoomMaterial::Brass, GoldEdge, 0.0f, localAngle));
    };
    bar(0.0f, -1.061f, 0.112f, 0.0f);
    bar(-0.043f, -1.105f, 0.116f, -0.82f);
    bar(0.043f, -1.105f, 0.116f, 0.82f);
    if (turn == self_) turnGlowRemaining_ = TurnGlowDuration;
    UpdateTurnGlow();
}

void UnoScene::UpdateTurnGlow()
{
    const float strength = turnGlowRemaining_ / TurnGlowDuration;
    for (auto& bar : turnArrow_) bar.surface.w = 0.67f + 0.60f * strength;
    for (auto& light : handLights_) light.tint.w = 0.86f * strength;
}

bool UnoScene::MyTurn() const
{
    return state_ && state_->turn == self_ && hand_ && hand_->revision == state_->revision && !waiting_;
}

bool UnoScene::CanDrawOrPass() const
{
    return MyTurn() && (state_->canDraw || std::none_of(hand_->cards.begin(), hand_->cards.end(),
        [&](lobby::UnoCard card) { return uno::CanPlay(card, *state_); }));
}

bool UnoScene::ApplyUnoState(const lobby::S2C_UnoState& state)
{
    if (state_ && state.revision <= state_->revision) return true;
    if (state_) {
        // A later discard owns the pile even if the local animation hasn't finished.
        for (std::size_t seat = 0; seat < capacity_; ++seat) {
            if (state.counts[seat] < state_->counts[seat]) {
                playedCard_.reset();
                break;
            }
        }
        const auto seat = static_cast<std::size_t>(focus_.Seat());
        if (state_->turn == self_ && state.counts[seat] < state_->counts[seat] && waiting_ &&
            hand_ && hand_->revision == state_->revision && selected_) {
            const auto index = *selected_;
            playedCard_ = PlayedCard{hand_->cards[index], state_->top, state_->activeColor, index,
                hand_->revision, HandX(index % CardsPerPage, HandPageCount(hand_->cards.size(), page_))};
        }
    }
    state_ = state;
    RefreshTurnArrow(state.turn);
    selected_.reset();
    choice_.reset();
    RefreshTable();
    return true;
}

void UnoScene::ApplyUnoHand(const lobby::S2C_UnoHand& hand)
{
    const auto seat = static_cast<std::size_t>(focus_.Seat());
    if (!state_ || hand.revision != state_->revision || hand.cards.size() != state_->counts[seat]) return;
    if (hand_ && hand.revision == hand_->revision) return;
    if (hand_ && hand.cards.size() > hand_->cards.size()) {
        const auto added = hand.cards.size() - hand_->cards.size();
        if (drawnCards_) {
            drawnCards_->count += added;
        } else {
            drawnCards_ = DrawnCards{hand_->cards.size(), added};
            page_ = hand_->cards.empty() ? 0 : (hand_->cards.size() - 1) / CardsPerPage;
        }
    } else if (hand_ && hand.cards.size() < hand_->cards.size()) {
        drawnCards_.reset();
    }
    hand_ = hand;
    if (!PlayInFlight()) playedCard_.reset();
    const auto lastPage = hand.cards.empty() ? 0 : (hand.cards.size() - 1) / CardsPerPage;
    page_ = std::min(page_, lastPage);
    waiting_ = false;
    RefreshTable();
}

void UnoScene::OnRejection()
{
    if (!waiting_) return;
    waiting_ = false;
    RefreshTable();
}

void UnoScene::UpdateCardMotion(float seconds)
{
    bool refresh = false;
    if (PlayInFlight()) {
        refresh = playedCard_->elapsed < HandSlideDuration;
        playedCard_->elapsed += seconds;
        if (!PlayInFlight()) {
            // Keep the submitted slot hidden if the new private hand is still on its way.
            if (hand_->revision != playedCard_->handRevision) playedCard_.reset();
            refresh = true;
        }
    }
    if (drawnCards_) {
        auto& draw = *drawnCards_;
        refresh |= draw.elapsed < HandSlideDuration;
        draw.elapsed += seconds;
        while (draw.landed < draw.count &&
               draw.elapsed >= DrawDuration + static_cast<float>(draw.landed) * DrawStagger) {
            page_ = (draw.first + draw.landed) / CardsPerPage;
            ++draw.landed;
            refresh = true;
        }
        if (draw.landed == draw.count) drawnCards_.reset();
    }
    if (refresh) RefreshTable();
}

void UnoScene::MakeMovingCards(std::vector<RoomObject>& cards) const
{
    const CardPose discard{DiscardX, PileZ, DiscardLift, PileWidth, PileDepth};
    if (PlayInFlight()) {
        const auto& play = *playedCard_;
        const CardPose from{play.startX, HandZ, SelectedLift, HandWidth, HandDepth};
        const float progress = play.elapsed / PlayDuration;
        cards.push_back(FlyingCard(from, discard, progress, facing_, CardFace(play.card.mark),
                                  Color(play.card.color), 0.12f * std::sin(XM_PI * progress)));
    }
    if (drawnCards_) {
        const auto& draw = *drawnCards_;
        const CardPose from{DeckX, PileZ, HandLift + 0.002f, PileWidth, PileDepth};
        for (std::size_t i = draw.landed; i < draw.count; ++i) {
            const float time = draw.elapsed - static_cast<float>(i) * DrawStagger;
            if (time < 0.0f) break;
            const auto index = draw.first + i;
            const auto card = hand_->cards[index];
            const CardPose to{HandX(index % CardsPerPage, HandPageCount(hand_->cards.size(), index / CardsPerPage)),
                              HandZ, HandLift, HandWidth, HandDepth};
            const float progress = time / DrawDuration;
            constexpr float flipAt = 0.57f;
            const bool showFace = progress >= flipAt;
            const float roll = showFace ? XM_PIDIV2 * (1.0f - Ease((progress - flipAt) / (1.0f - flipAt))) :
                                          -XM_PIDIV2 * Ease(progress / flipAt);
            cards.push_back(FlyingCard(from, to, progress, facing_, showFace ? CardFace(card.mark) : RoomMaterial::UnoBack,
                                      showFace ? Color(card.color) : Paper, roll));
        }
    }
}

void UnoScene::RefreshTable()
{
    objects_.clear();
    hits_.clear();
    if (!state_) return;

    const auto tile = [&](float x, float z, float width, float depth, float lift,
                          RoomMaterial material, XMFLOAT4 tint, float light = 0.0f) {
        objects_.push_back(Tile(x, z, width, depth, Tabletop + lift, facing_, material, tint, light));
    };
    const auto button = [&](Control control, float x, float z, float width, float depth,
                            RoomMaterial material, bool enabled) {
        tile(x, z, width, depth, 0.013f, material,
             enabled ? Paper : XMFLOAT4{0.35f, 0.37f, 0.42f, 1}, enabled ? 0.24f : 0.03f);
        if (enabled) hits_.push_back({control, 0, x, z, width, depth});
    };

    for (std::size_t seat = 0; seat < capacity_; ++seat) {
        const auto player = seats_[seat].id;
        if (player == 0) continue;
        const float angle = RoomSeatFacing(seat, capacity_);
        if (player != self_) {
            const int backs = std::min(3, static_cast<int>(state_->counts[seat]));
            for (int card = 0; card < backs; ++card) {
                objects_.push_back(Tile((static_cast<float>(card) - static_cast<float>(backs - 1) * 0.5f) * 0.048f,
                    -0.92f, 0.115f, 0.168f, Tabletop + 0.012f + static_cast<float>(card) * 0.006f,
                    angle, RoomMaterial::UnoBack, Paper, 0.08f));
            }
        }
        if (player == state_->winner) {
            const float z = player == self_ ? -0.87f : -1.065f;
            objects_.push_back(Tile(0, z, 0.19f, 0.026f, Tabletop + 0.009f, angle,
                                    RoomMaterial::Brass, GoldEdge, 0.8f));
        }
    }

    const auto shownTop = PlayInFlight() ? playedCard_->previousTop : state_->top;
    const auto shownColor = PlayInFlight() ? playedCard_->previousColor : state_->activeColor;
    tile(DiscardX, PileZ, 0.282f, 0.388f, 0.010f, RoomMaterial::Walnut, Paper);
    tile(DiscardX, PileZ, PileWidth, PileDepth, DiscardLift, CardFace(shownTop.mark), Color(shownColor), 0.27f);
    if (state_->canDraw) {
        tile(DeckX, PileZ + 0.014f, 0.252f, 0.357f, 0.006f, RoomMaterial::UnoBack, Paper);
        button(Control::Draw, DeckX, PileZ, PileWidth, PileDepth, RoomMaterial::UnoBack, CanDrawOrPass());
    } else {
        button(Control::Draw, DeckX, PileZ, PileWidth, PileDepth, RoomMaterial::UnoPass, CanDrawOrPass());
    }

    if (!hand_) return;
    const bool currentHand = state_->revision == hand_->revision;
    const auto first = page_ * CardsPerPage;
    const auto count = HandPageCount(hand_->cards.size(), page_);
    const auto visible = drawnCards_ ? drawnCards_->first + drawnCards_->landed : hand_->cards.size();
    for (std::size_t offset = 0; offset < count; ++offset) {
        const auto index = first + offset;
        if (index >= visible) break;
        if (playedCard_ && hand_->revision == playedCard_->handRevision && index == playedCard_->index) continue;
        const auto card = hand_->cards[index];
        float x = HandX(offset, count);
        if (drawnCards_ && index < drawnCards_->first) {
            const auto oldCount = HandPageCount(drawnCards_->first, page_);
            x = std::lerp(HandX(offset, oldCount), x, Ease(drawnCards_->elapsed / HandSlideDuration));
        }
        if (playedCard_ && hand_->revision != playedCard_->handRevision) {
            const auto oldIndex = index + (index >= playedCard_->index ? 1 : 0);
            if (oldIndex / CardsPerPage == page_) {
                const auto oldCount = HandPageCount(hand_->cards.size() + 1, page_);
                x = std::lerp(HandX(oldIndex % CardsPerPage, oldCount), x, Ease(playedCard_->elapsed / HandSlideDuration));
            }
        }
        const bool playable = MyTurn() && uno::CanPlay(card, *state_);
        const bool selected = selected_ == index;
        auto tint = Color(card.color);
        if (state_->turn == self_ && !playable && !waiting_) {
            tint.x *= 0.56f; tint.y *= 0.56f; tint.z *= 0.56f;
        }
        if (playable || selected) {
            tile(x, HandZ, 0.169f, 0.243f, 0.004f, RoomMaterial::Brass,
                 selected ? Paper : GoldEdge, selected ? 0.95f : 0.54f);
        }
        tile(x, HandZ, HandWidth, HandDepth, selected ? SelectedLift : HandLift, CardFace(card.mark), tint, 0.23f);
        if (playable) hits_.push_back({Control::Card, index, x, HandZ, 0.166f, 0.237f});
    }
    if (page_ > 0) {
        button(Control::Previous, -0.74f, HandZ, 0.12f, 0.153f, RoomMaterial::UnoPrevious, currentHand && !waiting_);
    }
    if (first + count < hand_->cards.size()) {
        button(Control::Next, 0.74f, HandZ, 0.12f, 0.153f, RoomMaterial::UnoNext, currentHand && !waiting_);
    }

    const bool choosing = selected_ && hand_->cards[*selected_].color == UnoColor::Wild;
    if (choosing) {
        for (std::size_t index = 0; index < ColorNames.size(); ++index) {
            const auto color = static_cast<UnoColor>(index);
            const float x = -0.42f + static_cast<float>(index) * 0.155f;
            if (choice_ == color) tile(x, ControlZ, 0.142f, 0.151f, 0.006f, RoomMaterial::Brass, Paper, 0.95f);
            tile(x, ControlZ, 0.123f, 0.130f, 0.015f, RoomMaterial::UnoPrism, Color(color), 0.28f);
            if (MyTurn()) hits_.push_back({Control::Color, index, x, ControlZ, 0.142f, 0.151f});
        }
    }
    if (state_->turn == self_) {
        button(Control::Submit, 0.46f, ControlZ, 0.27f, 0.154f, RoomMaterial::UnoSubmit,
               MyTurn() && selected_ && (!choosing || choice_.has_value()));
    }
}

std::optional<lobby::Request> UnoScene::Click(const Hit& hit)
{
    std::optional<lobby::Request> request;
    switch (hit.control) {
    case Control::Draw:
        request = lobby::C2S_UnoDraw{state_->revision};
        break;
    case Control::Submit:
        request = lobby::C2S_UnoPlay{state_->revision, static_cast<std::uint8_t>(*selected_),
                                    choice_.value_or(lobby::UnoColor::Wild)};
        break;
    case Control::Previous:
    case Control::Next:
        page_ = hit.control == Control::Previous ? page_ - 1 : page_ + 1;
        selected_.reset();
        choice_.reset();
        break;
    case Control::Card:
        if (selected_ == hit.index) selected_.reset();
        else selected_ = hit.index;
        choice_.reset();
        break;
    case Control::Color: choice_ = static_cast<lobby::UnoColor>(hit.index); break;
    }
    waiting_ |= request.has_value();
    RefreshTable();
    return request;
}

std::optional<lobby::Request> UnoScene::Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer)
{
    if (action != ScenePointer::Click || !focus_.FirstPerson() || !focus_.Ready()) return std::nullopt;
    if (const auto hit = renderer.PointOnPlane(point, InputHeight)) {
        XMFLOAT3 local;
        XMStoreFloat3(&local, XMVector3TransformCoord(XMLoadFloat3(&*hit), XMMatrixRotationY(-facing_)));
        if (local.x * local.x + local.z * local.z <= 1.175f * 1.175f) {
            if (!focus_.LookingAtTable()) {
                if (const auto player = renderer.PlayerAt(point)) return focus_.LookAtPlayer(*player);
                return focus_.LookAtTable();
            }
            if (PlayInFlight() || drawnCards_) return std::nullopt;
            const auto target = std::find_if(hits_.begin(), hits_.end(), [&](const Hit& control) {
                return std::abs(local.x - control.x) <= control.width * 0.5f &&
                       std::abs(local.z - control.z) <= control.depth * 0.5f;
            });
            return target == hits_.end() ? std::nullopt : Click(*target);
        }
    }
    if (const auto player = renderer.PlayerAt(point)) return focus_.LookAtPlayer(*player);
    return focus_.LookAtTable();
}

bool UnoScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    std::span<const RoomObject> lights;
    if (turnGlowRemaining_ > 0.0f) lights = handLights_;
    std::vector<RoomObject> movingCards;
    MakeMovingCards(movingCards);
    return DrawWorld(renderer, room, focus_.Camera(), lobby::Game::Uno, false, {objects_, movingCards, turnArrow_, lights},
                     focus_.FirstPerson() ? focus_.Seat() : -1, focus_.HeadPoses(), focus_.LookingAtTable());
}

void UnoScene::DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const
{
    if (!state_) return;
    const auto name = [&](lobby::PlayerId id) {
        const auto seat = std::find_if(seats_.begin(), seats_.end(), [id](const auto& player) { return player.id == id; });
        return id == self_ ? std::wstring(L"나") : seat == seats_.end() ? std::wstring{} : ToWide(seat->name);
    };
    const auto headline = state_->winner ? L"승리  " + name(state_->winner) :
        state_->turn == self_ ? L"내 차례" : L"현재 차례  " + name(state_->turn);
    std::wstring_view hint = L"같은 색·숫자 또는 와일드\n도약은 건너뛰기 · 반전은 역순";
    if (state_->winner) hint = L"방장이 ‘대기실로’를 누르면 돌아갑니다.";
    else if (!focus_.LookingAtTable()) hint = L"테이블을 클릭해 카드 보기";
    else if (waiting_) hint = L"호스트 판정 대기 중";
    else if (MyTurn()) {
        if (selected_ && hand_->cards[*selected_].color == lobby::UnoColor::Wild && !choice_) {
            hint = L"와일드 색 선택 → 체크로 제출";
        } else if (!state_->canDraw) {
            hint = CanDrawOrPass() ? L"덱 소진 · 왼쪽 화살표로 차례 넘기기" :
                                     L"덱 소진 · 빛나는 카드 선택 후 제출";
        } else {
            hint = L"빛나는 카드 선택 → 체크로 제출\n왼쪽 더미 → 뽑고 차례 넘기기";
        }
    }
    room.DrawPanel(dc, area, status.empty() ? std::wstring(hint) : status,
                   L"프리즘 릴레이", headline, false, false, L"", L"");

    const LONG left = LobbyView::Split(area) + 26;
    const LONG right = area.right - 26;
    const LONG cell = (right - left) / 3;
    const auto font = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    for (std::size_t seat = 0; seat < capacity_; ++seat) {
        if (!seats_[seat].id) continue;
        const auto player = seats_[seat].id;
        const LONG x = left + static_cast<LONG>(seat % 3) * cell;
        const LONG y = 145 + static_cast<LONG>(seat / 3) * 18;
        const auto textColor = player == state_->turn || player == state_->winner
            ? RGB(244, 199, 126) : RGB(232, 221, 205);
        const auto label = std::to_wstring(seat + 1) + L" " + name(player);
        PanelLabel(dc, {x, y, x + cell - 35, y + 18}, label, textColor);
        PanelLabel(dc, {x + cell - 34, y, x + cell - 4, y + 18},
                   std::to_wstring(state_->counts[seat]) + L"장", textColor, DT_RIGHT);
    }
    auto detail = std::wstring(ColorNames[static_cast<std::size_t>(state_->activeColor)]) +
        (state_->reversed ? L" · 역순" : L" · 정순");
    detail += state_->canDraw && state_->drawCount == 0 ? L" · 덱 재구성" : L" · 덱 " + std::to_wstring(state_->drawCount);
    if (hand_ && hand_->cards.size() > CardsPerPage) {
        detail += L" · 내 패 " + std::to_wstring(page_ + 1) + L"/" +
            std::to_wstring((hand_->cards.size() + CardsPerPage - 1) / CardsPerPage);
    }
    PanelLabel(dc, {left, 183, right, 203}, detail, RGB(198, 185, 168));
    SelectObject(dc, font);
}
#endif
