#include "UnoScene.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace uno {
using namespace lobby;

bool CanPlay(UnoCard card, const S2C_UnoState& state, std::size_t seat)
{
    if ((state.blockedSeats & (1u << seat)) && !IsUnoNumber(card.mark)) return false;
    return card.color == UnoColor::Wild || card.color == state.activeColor || card.mark == state.top.mark;
}

Match::Match(const std::array<Player, MaxRoomSeats>& seats, std::mt19937::result_type seed, Clock::time_point started)
    : random_(seed), readyAt_(started + std::chrono::milliseconds(UnoRouletteMilliseconds))
{
    std::size_t participants = 0;
    for (std::size_t seat = 0; seat < seats.size(); ++seat) {
        players_[seat] = seats[seat].id;
        if (players_[seat]) {
            if (std::find(players_.begin(), players_.begin() + seat, players_[seat]) != players_.begin() + seat) {
                throw std::invalid_argument("Duplicate Uno player");
            }
            hands_[seat].reserve(UnoDeckSize);
            ++participants;
        }
    }
    if (participants < DuelSeats) throw std::invalid_argument("Uno needs at least two players");

    deck_.reserve(UnoDeckSize);
    discards_.reserve(UnoDeckSize);
    for (const auto color : {UnoColor::Red, UnoColor::Yellow, UnoColor::Green, UnoColor::Blue}) {
        deck_.push_back({color, UnoMark::Zero});
        for (std::uint8_t number = 1; number <= static_cast<std::uint8_t>(UnoMark::Nine); ++number) {
            deck_.insert(deck_.end(), 2, UnoCard{color, static_cast<UnoMark>(number)});
        }
        for (const auto mark : {UnoMark::Skip, UnoMark::Reverse, UnoMark::DrawTwo}) {
            deck_.insert(deck_.end(), 2, UnoCard{color, mark});
        }
    }
    for (const auto mark : {UnoMark::Wild, UnoMark::WildDrawFour, UnoMark::Customizable}) {
        deck_.insert(deck_.end(), 4, UnoCard{UnoColor::Wild, mark});
    }
    state_.rule = static_cast<UnoRule>(std::uniform_int_distribution<int>(0, static_cast<int>(UnoRule::Count) - 1)(random_));
    std::shuffle(deck_.begin(), deck_.end(), random_);
    for (int round = 0; round < UnoInitialHand; ++round) {
        for (std::size_t seat = 0; seat < players_.size(); ++seat) {
            if (!players_[seat]) continue;
            hands_[seat].push_back(deck_.back());
            deck_.pop_back();
        }
    }
    const auto opening = std::find_if(deck_.rbegin(), deck_.rend(),
        [](UnoCard card) { return IsUnoNumber(card.mark); });
    discards_.push_back(*opening); // Even at six seats, the deal cannot exhaust the number cards.
    deck_.erase(std::prev(opening.base()));
    state_.activeColor = discards_.back().color;
    turnSeat_ = static_cast<std::size_t>(std::find_if(players_.begin(), players_.end(),
        [](PlayerId player) { return player != 0; }) - players_.begin());
    state_.turn = players_[turnSeat_];
    Publish();
}

std::size_t Match::SeatOf(PlayerId player) const
{
    if (!player) return players_.size();
    return static_cast<std::size_t>(std::find(players_.begin(), players_.end(), player) - players_.begin());
}

bool Match::Participates(PlayerId player) const
{
    return SeatOf(player) < players_.size();
}

std::optional<S2C_UnoHand> Match::HandFor(PlayerId player) const
{
    const auto seat = SeatOf(player);
    if (seat == players_.size()) return std::nullopt;
    return S2C_UnoHand{state_.revision, hands_[seat]};
}

std::optional<Error> Match::CheckAction(PlayerId player, PlayerId expected, std::uint32_t revision) const
{
    if (!Participates(player)) return Error::SpectatorCannotMove;
    if (!state_.turn) return Error::GameNotPlaying;
    if (player != expected) return Error::WrongTurn;
    if (revision != state_.revision) return Error::StaleUnoTurn;
    if (Clock::now() < readyAt_) return Error::IllegalUnoAction;
    return std::nullopt;
}

std::optional<Error> Match::Play(PlayerId player, const C2S_UnoPlay& action)
{
    if (const auto error = CheckAction(player, state_.turn, action.revision)) return error;
    if (state_.phase != UnoPhase::Turn) return Error::IllegalUnoAction;
    auto& hand = hands_[turnSeat_];
    if (action.index >= hand.size()) return Error::IllegalUnoAction;
    const auto card = hand[action.index];
    const bool wild = card.color == UnoColor::Wild;
    if (!CanPlay(card, state_, turnSeat_) || (wild ? action.color >= UnoColor::Wild : action.color != UnoColor::Wild)) {
        return Error::IllegalUnoAction;
    }

    discards_.push_back(card);
    hand.erase(hand.begin() + action.index);
    state_.activeColor = wild ? action.color : card.color;
    state_.discardRevision = state_.revision + 1;
    switch (card.mark) {
    case UnoMark::Customizable: StartCustom(); break;
    case UnoMark::DrawTwo:
    case UnoMark::WildDrawFour:
        DrawTo(NextSeat(turnSeat_), card.mark == UnoMark::DrawTwo ? 2 : 4);
        FinishTurn(2);
        break;
    case UnoMark::Skip: FinishTurn(2); break;
    case UnoMark::Reverse:
        state_.reversed = !state_.reversed;
        FinishTurn();
        break;
    default: FinishTurn(); break;
    }
    Commit();
    return std::nullopt;
}

std::optional<Error> Match::Draw(PlayerId player, const C2S_UnoDraw& action)
{
    if (const auto error = CheckAction(player, state_.turn, action.revision)) return error;
    if (state_.phase != UnoPhase::Turn) return Error::IllegalUnoAction;
    const auto& hand = hands_[turnSeat_];
    if (!state_.canDraw && std::any_of(hand.begin(), hand.end(),
        [&](UnoCard card) { return CanPlay(card, state_, turnSeat_); })) return Error::IllegalUnoAction;
    DrawTo(turnSeat_, 1);
    FinishTurn();
    Commit();
    return std::nullopt;
}

std::size_t Match::DrawableCount() const
{
    return deck_.size() + discards_.size() - 1;
}

void Match::DrawTo(std::size_t seat, std::size_t count)
{
    count = std::min(count, DrawableCount());
    auto& hand = hands_[seat];
    for (std::size_t picked = 0; picked < count; ++picked) {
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
}

std::size_t Match::NextSeat(std::size_t seat) const
{
    do {
        seat = (seat + (state_.reversed ? MaxRoomSeats - 1 : 1)) % MaxRoomSeats;
    } while (!players_[seat]);
    return seat;
}

void Match::StartCustom()
{
    auto& hand = hands_[turnSeat_];
    switch (state_.rule) {
    case UnoRule::GroupDraw:
        for (int round = 0; round < 2; ++round) {
            for (auto seat = NextSeat(turnSeat_); seat != turnSeat_; seat = NextSeat(seat)) DrawTo(seat, 1);
        }
        break;
    case UnoRule::RecycleTwo:
        if (!hand.empty()) {
            state_.phase = UnoPhase::Recycle;
            state_.required = static_cast<std::uint8_t>(std::min<std::size_t>(2, hand.size()));
            return;
        }
        break;
    case UnoRule::PassTwo: {
        const auto next = NextSeat(turnSeat_);
        const auto count = std::min({std::size_t{2}, hand.size(), hands_[next].size()});
        if (count) {
            const auto pick = [&](std::size_t size) {
                std::array<std::uint8_t, 2> result{};
                std::uniform_int_distribution<unsigned> all(0, static_cast<unsigned>(size - 1));
                result[0] = static_cast<std::uint8_t>(all(random_));
                if (count == 2) {
                    const auto second = std::uniform_int_distribution<unsigned>(0, static_cast<unsigned>(size - 2))(random_);
                    result[1] = static_cast<std::uint8_t>(second + (second >= result[0] ? 1 : 0));
                }
                return result;
            };
            const auto first = pick(hand.size());
            const auto second = pick(hands_[next].size());
            Exchange(next, std::span(first).first(count), std::span(second).first(count));
        }
        break;
    }
    case UnoRule::ReserveColor:
        state_.phase = UnoPhase::ReserveColor;
        return;
    case UnoRule::HandAttack:
    case UnoRule::Trade:
        if (hand.empty()) break;
        [[fallthrough]];
    case UnoRule::Detect:
    case UnoRule::BlockSpecial:
        state_.phase = UnoPhase::Target;
        return;
    case UnoRule::Count: break;
    }
    FinishTurn();
}

void Match::ChooseTarget(std::size_t seat)
{
    switch (state_.rule) {
    case UnoRule::HandAttack: DrawTo(seat, hands_[turnSeat_].size()); break;
    case UnoRule::Trade:
        state_.tradeTarget = players_[seat];
        state_.required = static_cast<std::uint8_t>(std::min({UnoTradeLimit, hands_[turnSeat_].size(), hands_[seat].size()}));
        state_.phase = UnoPhase::TradeCount;
        return;
    case UnoRule::Detect: state_.detected = players_[seat]; break;
    case UnoRule::BlockSpecial: state_.blockedSeats |= static_cast<std::uint8_t>(1u << seat); break;
    default: break;
    }
    FinishTurn();
}

std::optional<Error> Match::Effect(PlayerId player, const C2S_UnoEffect& action)
{
    const auto expected = state_.phase == UnoPhase::TradeReply ? state_.tradeTarget : state_.turn;
    if (const auto error = CheckAction(player, expected, action.revision)) return error;
    const auto seat = SeatOf(player);
    const auto chosen = std::span(action.indices).first(std::min<std::size_t>(action.count, UnoTradeLimit));
    const auto validSelection = [&] {
        auto indices = action.indices;
        auto end = indices.begin() + chosen.size();
        std::sort(indices.begin(), end);
        return action.count == state_.required && !chosen.empty() && indices[chosen.size() - 1] < hands_[seat].size() &&
               std::adjacent_find(indices.begin(), end) == end;
    };
    switch (state_.phase) {
    case UnoPhase::Target: {
        const auto target = SeatOf(action.target);
        if (target >= players_.size() || target == seat) return Error::IllegalUnoAction;
        ChooseTarget(target);
        break;
    }
    case UnoPhase::Recycle: {
        if (!validSelection()) return Error::IllegalUnoAction;
        auto& hand = hands_[seat];
        auto indices = action.indices;
        std::sort(indices.begin(), indices.begin() + chosen.size(), std::greater<>{});
        for (std::size_t index = 0; index < chosen.size(); ++index) {
            deck_.push_back(hand[indices[index]]);
            hand.erase(hand.begin() + indices[index]);
        }
        std::shuffle(deck_.begin(), deck_.end(), random_);
        DrawTo(seat, chosen.size());
        FinishTurn();
        break;
    }
    case UnoPhase::TradeCount:
        if (action.count == 0 || action.count > state_.required) return Error::IllegalUnoAction;
        state_.required = action.count;
        state_.phase = UnoPhase::TradeOffer;
        break;
    case UnoPhase::TradeOffer:
        if (!validSelection()) return Error::IllegalUnoAction;
        offer_ = action.indices;
        state_.phase = UnoPhase::TradeReply;
        break;
    case UnoPhase::TradeReply:
        if (!validSelection()) return Error::IllegalUnoAction;
        Exchange(seat, std::span(offer_).first(chosen.size()), chosen);
        FinishTurn();
        break;
    case UnoPhase::ReserveColor:
        if (action.color >= UnoColor::Wild) return Error::IllegalUnoAction;
        state_.reservedColors[turnSeat_] = action.color;
        FinishTurn();
        break;
    case UnoPhase::Turn: return Error::IllegalUnoAction;
    }
    Commit();
    return std::nullopt;
}

void Match::Exchange(std::size_t seat, std::span<const std::uint8_t> first, std::span<const std::uint8_t> second)
{
    for (std::size_t index = 0; index < first.size(); ++index) {
        std::swap(hands_[turnSeat_][first[index]], hands_[seat][second[index]]);
    }
    state_.exchangeFrom = players_[turnSeat_];
    state_.exchangeTo = players_[seat];
    state_.exchangeCount = static_cast<std::uint8_t>(first.size());
    exchangeRevision_ = state_.revision + 1;
}

void Match::FinishTurn(int steps)
{
    state_.phase = UnoPhase::Turn;
    state_.tradeTarget = 0;
    state_.required = 0;
    state_.blockedSeats &= static_cast<std::uint8_t>(~(1u << turnSeat_));
    if (state_.detected == state_.turn) state_.detected = 0;
    if (hands_[turnSeat_].empty()) {
        state_.winner = state_.turn;
        state_.turn = 0;
        return;
    }
    while (steps-- > 0) turnSeat_ = NextSeat(turnSeat_);
    state_.turn = players_[turnSeat_];
    auto& reserved = state_.reservedColors[turnSeat_];
    if (reserved < UnoColor::Wild) {
        state_.activeColor = reserved;
        reserved = UnoColor::Wild;
    }
}

void Match::Commit()
{
    ++state_.revision;
    Publish();
}

void Match::Publish()
{
    state_.top = discards_.back();
    state_.drawCount = static_cast<std::uint8_t>(deck_.size());
    state_.canDraw = DrawableCount() != 0;
    for (std::size_t seat = 0; seat < hands_.size(); ++seat) {
        state_.counts[seat] = static_cast<std::uint8_t>(hands_[seat].size());
    }
    state_.specialSlots.fill(0);
    if (state_.detected) {
        const auto& hand = hands_[SeatOf(state_.detected)];
        for (std::size_t index = 0; index < hand.size(); ++index) {
            if (!IsUnoNumber(hand[index].mark)) {
                state_.specialSlots[index / 8] |= static_cast<std::uint8_t>(1u << (index % 8));
            }
        }
    }
    if (exchangeRevision_ != state_.revision) {
        state_.exchangeFrom = state_.exchangeTo = 0;
        state_.exchangeCount = 0;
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
constexpr float HandCenterZ = -0.665f;
constexpr float HandAreaWidth = 1.30f, HandAreaDepth = 0.53f;
constexpr float ControlZ = -0.30f;
constexpr float PileZ = 0.17f;
constexpr float DeckX = -0.25f;
constexpr float DiscardX = 0.25f;
constexpr float HandWidth = 0.151f, HandDepth = 0.223f, HandLift = 0.013f, SelectedLift = 0.026f;
constexpr float PileWidth = 0.248f, PileDepth = 0.350f, DiscardLift = 0.019f;
constexpr float PlayDuration = 0.34f, DrawDuration = 0.37f, DrawStagger = 0.095f;
constexpr float HandSlideDuration = 0.18f;
constexpr float TurnGlowDuration = 0.85f;
constexpr float WildFaceEmission = 0.06f;
constexpr float RouletteDuration = static_cast<float>(UnoRouletteMilliseconds) / 1000.0f;
constexpr float RouletteReveal = 0.67f;
constexpr float ExchangeStagger = 0.10f, ExchangeDelay = 0.24f;
constexpr float DetectionZ = 0.66f;
constexpr std::size_t HandColumns = 10;
constexpr std::size_t DetectionCardsPerPage = 7;
constexpr XMFLOAT4 Paper{1, 1, 1, 1};
constexpr XMFLOAT4 GoldEdge{1.0f, 0.66f, 0.24f, 1};
constexpr std::array<XMFLOAT4, 5> Colors{{
    {1.0f, 0.07f, 0.065f, 1}, {1.0f, 0.83f, 0.065f, 1},
    {0.10f, 0.84f, 0.17f, 1}, {0.08f, 0.36f, 1.0f, 1}, Paper
}};
constexpr std::array ColorNames{L"빨강", L"노랑", L"초록", L"파랑"};
constexpr std::array RuleNames{L"전체 공격", L"지목 공격", L"카드 교체", L"카드 교환",
    L"카드 돌리기", L"탐지", L"색 예약", L"특수 봉인"};
constexpr std::array RuleHints{L"나를 뺀 전원이 2장씩 뽑습니다", L"남은 내 손패 수만큼 상대에게 먹입니다",
    L"내 카드 2장을 덱에 섞고 2장을 뽑습니다", L"서로 고른 카드 최대 4장을 교환합니다",
    L"다음 사람과 무작위 카드 2장을 교환합니다", L"상대 손패의 특수 카드 위치가 빛납니다",
    L"다음 내 차례의 색을 예약합니다", L"지목한 상대의 다음 차례에 특수 카드를 금지합니다"};
static_assert(RuleNames.size() == static_cast<std::size_t>(UnoRule::Count));
static_assert(RuleHints.size() == RuleNames.size());

PlayerId EffectPlayer(const S2C_UnoState& state)
{
    return state.phase == UnoPhase::TradeReply ? state.tradeTarget : state.turn;
}

bool SelectingCards(UnoPhase phase)
{
    return phase == UnoPhase::Recycle || phase == UnoPhase::TradeOffer || phase == UnoPhase::TradeReply;
}

bool DetectedSpecial(const S2C_UnoState& state, std::size_t slot)
{
    return (state.specialSlots[slot / 8] & (1u << (slot % 8))) != 0;
}

XMFLOAT4 Color(UnoColor color)
{
    return Colors[static_cast<std::size_t>(color)];
}

RoomMaterial CardFace(UnoMark mark)
{
    constexpr std::array faces{RoomMaterial::UnoZero, RoomMaterial::UnoOne, RoomMaterial::UnoTwo,
        RoomMaterial::UnoThree, RoomMaterial::UnoFour, RoomMaterial::UnoFive, RoomMaterial::UnoSix,
        RoomMaterial::UnoSeven, RoomMaterial::UnoEight, RoomMaterial::UnoNine, RoomMaterial::UnoLeap,
        RoomMaterial::UnoReverse, RoomMaterial::UnoDrawTwo, RoomMaterial::UnoPrism,
        RoomMaterial::UnoDrawFour, RoomMaterial::UnoCustom};
    static_assert(faces.size() == static_cast<std::size_t>(UnoMark::Customizable) + 1);
    return faces[static_cast<std::size_t>(mark)];
}

float CenteredX(std::size_t slot, std::size_t count, float pitch = 0.18f)
{
    return (static_cast<float>(slot) - (static_cast<float>(count) - 1.0f) * 0.5f) * pitch;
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

CardPose Interpolate(CardPose from, CardPose to, float t)
{
    return {std::lerp(from.x, to.x, t), std::lerp(from.z, to.z, t), std::lerp(from.lift, to.lift, t),
            std::lerp(from.width, to.width, t), std::lerp(from.depth, to.depth, t)};
}

class HandLayout {
public:
    explicit HandLayout(std::size_t size) : size_(size)
    {
        rows_ = std::max<std::size_t>(1, (size + HandColumns - 1) / HandColumns);
        const float columns = static_cast<float>(std::clamp<std::size_t>(size, 1, HandColumns));
        const float rows = static_cast<float>(rows_);
        gapX_ = columns < 9.0f ? 0.029f : 0.018f;
        gapZ_ = std::min(0.015f, HandAreaDepth / (rows * 8.0f));
        const float widthLimit = (HandAreaWidth - (columns - 1.0f) * gapX_) / columns;
        const float depthLimit = (HandAreaDepth - (rows - 1.0f) * gapZ_) / rows;
        const float scale = std::min({1.0f, widthLimit / HandWidth, depthLimit / HandDepth});
        width_ = scale * HandWidth;
        depth_ = scale * HandDepth;
    }

    CardPose At(std::size_t index) const
    {
        const auto row = index / HandColumns;
        const auto columns = std::min(HandColumns, size_ - row * HandColumns);
        const float z = HandCenterZ - CenteredX(row, rows_, depth_ + gapZ_);
        return {CenteredX(index % HandColumns, columns, width_ + gapX_), z, HandLift, width_, depth_};
    }

private:
    std::size_t size_, rows_;
    float width_, depth_, gapX_, gapZ_;
};

RoomObject FlyingCard(CardPose from, CardPose to, float progress, float facing,
                      RoomMaterial material, XMFLOAT4 tint, float roll, float emission = 0.25f)
{
    const float t = Ease(progress);
    const auto pose = Interpolate(from, to, t);
    const float arc = 0.19f * std::sin(XM_PI * t);
    const auto world = XMMatrixScaling(pose.width, 0.006f, pose.depth) *
        XMMatrixRotationZ(roll) *
        XMMatrixTranslation(pose.x, Tabletop + pose.lift + arc, pose.z) * XMMatrixRotationY(facing);
    return MakeRoomObject(RoomShape::Box, material, world, tint, emission);
}

void PanelLabel(HDC dc, RECT area, std::wstring_view text, COLORREF color, UINT align = DT_LEFT)
{
    SetTextColor(dc, color);
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &area,
              align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}
}

UnoScene::UnoScene(const lobby::S2C_RoomState& room, const RoomCamera& entry)
    : TableGameScene(room, entry, Tabletop, 1.49f),
      self_(room.self), seats_(room.seats), capacity_(room.capacity),
      facing_(RoomSeatFacing(static_cast<std::size_t>(focus_.Seat()), capacity_))
{
    focus_.LookAtTable();
    constexpr XMFLOAT4 handLight{0.21f, 0.95f, 0.74f, 1.0f};
    handLights_ = {
        Tile(-0.695f, HandCenterZ, 0.020f, HandAreaDepth, Tabletop + 0.008f,
             facing_, RoomMaterial::Brass, handLight, 0.85f),
        Tile(0.695f, HandCenterZ, 0.020f, HandAreaDepth, Tabletop + 0.008f,
             facing_, RoomMaterial::Brass, handLight, 0.85f)
    };
}

void UnoScene::Update(float seconds)
{
    TableGameScene::Update(seconds);
    if (rouletteRemaining_ > 0.0f) {
        rouletteRemaining_ = std::max(0.0f, rouletteRemaining_ - seconds);
        if (rouletteRemaining_ == 0.0f) {
            panelRefresh_ = true;
            RefreshTable();
        }
        return;
    }
    UpdateCardMotion(seconds);
    if (turnGlowRemaining_ > 0.0f && focus_.FirstPerson()) {
        turnGlowRemaining_ = std::max(0.0f, turnGlowRemaining_ - seconds);
        UpdateTurnGlow();
    }
}

bool UnoScene::Animating() const
{
    return TableGameScene::Animating() || turnGlowRemaining_ > 0.0f || rouletteRemaining_ > 0.0f ||
           PlayInFlight() || drawnCards_ || exchange_;
}

bool UnoScene::TakePanelRefresh()
{
    return std::exchange(panelRefresh_, false);
}

bool UnoScene::PlayInFlight() const
{
    return playedCard_ && playedCard_->elapsed < PlayDuration;
}

std::size_t UnoScene::BuildTurnIndicators(std::span<RoomObject, 3> arrow) const
{
    const auto facing = TurnFacing();
    if (!facing) return 0;

    const float emission = 0.67f + 0.60f * turnGlowRemaining_ / TurnGlowDuration;
    const auto color = EffectPlayer(*state_) == self_ ? GoldEdge : XMFLOAT4{0.26f, 0.92f, 0.81f, 1};
    const auto bar = [&](float x, float z, float depth, float angle) {
        return Tile(x, z, 0.036f, depth, Tabletop + 0.012f, *facing,
                    RoomMaterial::Brass, color, emission, angle);
    };
    arrow[0] = bar(0.0f, -1.061f, 0.112f, 0.0f);
    arrow[1] = bar(-0.043f, -1.105f, 0.116f, -0.82f);
    arrow[2] = bar(0.043f, -1.105f, 0.116f, 0.82f);
    return arrow.size();
}

void UnoScene::UpdateTurnGlow()
{
    const float strength = turnGlowRemaining_ / TurnGlowDuration;
    for (auto& light : handLights_) light.tint.w = 0.86f * strength;
}

bool UnoScene::MyTurn() const
{
    return state_ && state_->phase == lobby::UnoPhase::Turn && MyEffect();
}

bool UnoScene::MyEffect() const
{
    return state_ && EffectPlayer(*state_) == self_ && hand_ && hand_->revision == state_->revision &&
           !waiting_ && rouletteRemaining_ == 0.0f;
}

std::size_t UnoScene::SeatOf(lobby::PlayerId player) const
{
    const auto end = seats_.begin() + capacity_;
    if (!player) return capacity_;
    return static_cast<std::size_t>(std::find_if(seats_.begin(), end, [player](const auto& seat) {
        return seat.id == player;
    }) - seats_.begin());
}

bool UnoScene::CanDrawOrPass() const
{
    return MyTurn() && (state_->canDraw || std::none_of(hand_->cards.begin(), hand_->cards.end(),
        [&](lobby::UnoCard card) { return uno::CanPlay(card, *state_, static_cast<std::size_t>(focus_.Seat())); }));
}

bool UnoScene::ApplyUnoState(const lobby::S2C_UnoState& state)
{
    if (state_ && state.revision <= state_->revision) return true;
    if (!state_ && state.revision == 0) rouletteRemaining_ = RouletteDuration;
    if (state_ && state.discardRevision != state_->discardRevision) {
        // Only a new discard can replace the card under a local flight.
        playedCard_.reset();
        if (state_->turn == self_ && waiting_ && hand_ && hand_->revision == state_->revision && selected_) {
            const auto index = *selected_;
            playedCard_ = PlayedCard{hand_->cards[index], state_->top, state_->activeColor, index,
                hand_->revision, hand_->cards.size()};
        }
    }
    if (state_ && state_->phase == lobby::UnoPhase::Recycle && state_->turn == self_ &&
        state.phase == lobby::UnoPhase::Turn) {
        pendingRefill_ = state_->required;
    }
    if (state.exchangeCount && SeatOf(state.exchangeFrom) < capacity_ && SeatOf(state.exchangeTo) < capacity_) {
        exchange_ = ExchangeMotion{state.exchangeFrom, state.exchangeTo, state.exchangeCount};
    }
    if (!state_ || state_->detected != state.detected) detectionPage_ = 0;
    const auto actor = EffectPlayer(state);
    if (!state_ || EffectPlayer(*state_) != actor) {
        turnGlowRemaining_ = actor == self_ ? TurnGlowDuration : 0.0f;
        UpdateTurnGlow();
    }
    state_ = state;
    SetTurnPlayer(actor);
    selected_.reset();
    choice_.reset();
    effectCards_.clear();
    RefreshTable();
    return true;
}

void UnoScene::ApplyUnoHand(const lobby::S2C_UnoHand& hand)
{
    const auto seat = static_cast<std::size_t>(focus_.Seat());
    if (!state_ || hand.revision != state_->revision || hand.cards.size() != state_->counts[seat]) return;
    if (hand_ && hand.revision == hand_->revision) return;
    if (exchange_ && (self_ == exchange_->from || self_ == exchange_->to) && hand_ &&
        hand.cards.size() == hand_->cards.size()) {
        exchangeHand_ = hand;
        waiting_ = false;
        RefreshTable();
        return;
    }
    const auto oldSize = hand_ ? hand_->cards.size() : 0;
    const auto refilled = std::min(std::exchange(pendingRefill_, 0), hand.cards.size());
    const auto added = refilled ? refilled : hand.cards.size() - std::min(oldSize, hand.cards.size());
    if (added) {
        if (drawnCards_) {
            drawnCards_->count += added;
        } else {
            const auto first = hand.cards.size() - added;
            const float spacing = std::min(DrawStagger, 1.7f / static_cast<float>(added));
            drawnCards_ = DrawnCards{first, added, spacing};
        }
    } else if (hand.cards.size() < oldSize) {
        drawnCards_.reset();
    }
    hand_ = hand;
    if (!PlayInFlight()) playedCard_.reset();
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
               draw.elapsed >= DrawDuration + static_cast<float>(draw.landed) * draw.spacing) {
            ++draw.landed;
            refresh = true;
        }
        if (draw.landed == draw.count) drawnCards_.reset();
    }
    if (exchange_) {
        exchange_->elapsed += seconds;
        const float duration = ExchangeDelay + DrawDuration + (2.0f * exchange_->count - 1.0f) * ExchangeStagger;
        if (exchange_->elapsed >= duration) {
            exchange_.reset();
            if (const auto hand = std::exchange(exchangeHand_, std::nullopt)) ApplyUnoHand(*hand);
            refresh = true;
        }
    }
    if (refresh) RefreshTable();
}

void UnoScene::MakeMovingCards(std::vector<RoomObject>& cards) const
{
    const CardPose discard{DiscardX, PileZ, DiscardLift, PileWidth, PileDepth};
    if (PlayInFlight()) {
        const auto& play = *playedCard_;
        auto from = HandLayout(play.handSize).At(play.index);
        from.lift = SelectedLift;
        const float progress = play.elapsed / PlayDuration;
        cards.push_back(FlyingCard(from, discard, progress, facing_, CardFace(play.card.mark),
                                  Color(play.card.color), 0.12f * std::sin(XM_PI * progress),
                                  IsUnoWild(play.card.mark) ? WildFaceEmission : 0.25f));
    }
    if (drawnCards_) {
        const auto& draw = *drawnCards_;
        const CardPose from{DeckX, PileZ, HandLift + 0.002f, PileWidth, PileDepth};
        const HandLayout layout(hand_->cards.size());
        for (std::size_t i = draw.landed; i < draw.count; ++i) {
            const float time = draw.elapsed - static_cast<float>(i) * draw.spacing;
            if (time < 0.0f) break;
            const auto index = draw.first + i;
            const auto card = hand_->cards[index];
            const auto to = layout.At(index);
            const float progress = time / DrawDuration;
            constexpr float flipAt = 0.57f;
            const bool showFace = progress >= flipAt;
            const float roll = showFace ? XM_PIDIV2 * (1.0f - Ease((progress - flipAt) / (1.0f - flipAt))) :
                                          -XM_PIDIV2 * Ease(progress / flipAt);
            cards.push_back(FlyingCard(from, to, progress, facing_, showFace ? CardFace(card.mark) : RoomMaterial::UnoBack,
                                      showFace ? Color(card.color) : Paper, roll,
                                      showFace && IsUnoWild(card.mark) ? WildFaceEmission : 0.25f));
        }
    }
    if (exchange_) {
        const auto pose = [&](lobby::PlayerId player, float offset) {
            const auto seat = SeatOf(player);
            const auto angle = RoomSeatFacing(seat, capacity_) - facing_;
            const auto z = player == self_ ? HandCenterZ : -0.92f;
            const auto point = XMVector3TransformCoord(XMVectorSet(offset, 0, z, 0), XMMatrixRotationY(angle));
            return CardPose{XMVectorGetX(point), XMVectorGetZ(point), 0.025f, 0.125f, 0.183f};
        };
        for (unsigned i = 0; i < 2u * exchange_->count; ++i) {
            const float time = exchange_->elapsed - ExchangeDelay - static_cast<float>(i) * ExchangeStagger;
            if (time < 0.0f) break;
            if (time >= DrawDuration) continue;
            const bool outgoing = i % 2 == 0;
            const float offset = outgoing ? -0.08f : 0.08f;
            cards.push_back(FlyingCard(pose(outgoing ? exchange_->from : exchange_->to, offset),
                pose(outgoing ? exchange_->to : exchange_->from, -offset), time / DrawDuration,
                facing_, RoomMaterial::UnoBack, Paper, 0.0f));
        }
    }
}

void UnoScene::MakeRoulette(std::vector<RoomObject>& cards) const
{
    const auto count = RuleNames.size();
    const auto result = static_cast<std::size_t>(state_->rule);
    const auto steps = 4 * count + (count - result) % count;
    const float t = std::clamp((RouletteDuration - rouletteRemaining_) / (RouletteDuration - RouletteReveal), 0.0f, 1.0f);
    const float rotation = static_cast<float>(steps) * (1.0f - std::pow(1.0f - t, 3.0f));
    const auto selected = (count - static_cast<std::size_t>(std::lround(rotation)) % count) % count;
    const auto disc = [&](float width, float y, RoomMaterial material, XMFLOAT4 tint) {
        cards.push_back(MakeRoomObject(RoomShape::Cylinder, material,
            XMMatrixScaling(width, 0.024f, width) * XMMatrixTranslation(0, y, 0.06f) * XMMatrixRotationY(facing_),
            tint, 0.24f));
    };
    disc(1.43f, Tabletop + 0.021f, RoomMaterial::Brass, GoldEdge);
    disc(1.36f, Tabletop + 0.05f, RoomMaterial::Walnut, {0.46f, 0.53f, 0.63f, 1});
    for (std::size_t index = 0; index < count; ++index) {
        const float angle = (static_cast<float>(index) + rotation) * XM_2PI / static_cast<float>(count);
        cards.push_back(Tile(0.53f * std::sin(angle), 0.06f - 0.53f * std::cos(angle),
            0.147f, 0.196f, Tabletop + 0.073f, facing_, CardFace(static_cast<UnoMark>(index + 1)),
            index == selected ? GoldEdge : Paper, index == selected ? 0.54f : 0.14f, angle));
    }
    cards.push_back(Tile(0, -0.623f, 0.19f, 0.025f, Tabletop + 0.065f, facing_, RoomMaterial::Brass, GoldEdge, 0.82f));
    const auto material = static_cast<RoomMaterial>(static_cast<std::size_t>(RoomMaterial::UnoRuleGroup) + selected);
    cards.push_back(Tile(0, 0.06f, 0.68f, 0.315f, Tabletop + 0.081f, facing_, material, Paper, 0.045f));
}

void UnoScene::MakeDetectionRow()
{
    const auto seat = SeatOf(state_->detected);
    if (seat == capacity_) return;
    const auto size = static_cast<std::size_t>(state_->counts[seat]);
    detectionPage_ = std::min(detectionPage_, size ? (size - 1) / DetectionCardsPerPage : 0);
    const auto first = detectionPage_ * DetectionCardsPerPage;
    const auto count = std::min(DetectionCardsPerPage, size - first);
    for (std::size_t slot = 0; slot < count; ++slot) {
        const auto index = first + slot;
        const float x = CenteredX(slot, count);
        if (DetectedSpecial(*state_, index)) {
            objects_.push_back(Tile(x, DetectionZ, 0.135f, 0.2f, Tabletop + 0.006f,
                                    facing_, RoomMaterial::Brass, GoldEdge, 1.0f));
        }
        objects_.push_back(Tile(x, DetectionZ, 0.114f, 0.172f, Tabletop + 0.013f,
                                facing_, RoomMaterial::UnoBack, Paper, 0.15f));
    }
    const auto arrow = [&](Control control, float x, RoomMaterial material) {
        objects_.push_back(Tile(x, DetectionZ, 0.12f, 0.153f, Tabletop + 0.013f, facing_, material, Paper, 0.24f));
        hits_.push_back({control, 0, x, DetectionZ, 0.12f, 0.153f});
    };
    if (detectionPage_ > 0) arrow(Control::InspectPrevious, -0.74f, RoomMaterial::UnoPrevious);
    if (first + count < size) arrow(Control::InspectNext, 0.74f, RoomMaterial::UnoNext);
}

void UnoScene::MakeEffectControls()
{
    if (!MyEffect()) return;
    const auto add = [&](Control control, std::size_t index, float x, RoomMaterial material,
                         XMFLOAT4 tint = Paper, bool enabled = true) {
        objects_.push_back(Tile(x, ControlZ, 0.133f, 0.155f, Tabletop + 0.015f, facing_, material, tint,
                                enabled ? 0.27f : 0.06f));
        if (enabled) hits_.push_back({control, index, x, ControlZ, 0.133f, 0.155f});
    };
    switch (state_->phase) {
    case lobby::UnoPhase::Target: {
        std::array<std::size_t, lobby::MaxRoomSeats> options{};
        std::size_t count = 0;
        for (std::size_t seat = 0; seat < capacity_; ++seat) {
            if (seats_[seat].id && seats_[seat].id != self_) options[count++] = seat;
        }
        for (std::size_t slot = 0; slot < count; ++slot) {
            const auto seat = options[slot];
            add(Control::Target, seat, CenteredX(slot, count), CardFace(static_cast<lobby::UnoMark>(seat + 1)));
        }
        break;
    }
    case lobby::UnoPhase::TradeCount:
        for (std::size_t index = 0; index < state_->required; ++index) {
            add(Control::TradeCount, index + 1, CenteredX(index, state_->required),
                CardFace(static_cast<lobby::UnoMark>(index + 1)));
        }
        break;
    case lobby::UnoPhase::Recycle:
    case lobby::UnoPhase::TradeOffer:
    case lobby::UnoPhase::TradeReply:
        add(Control::EffectSubmit, 0, 0.46f, RoomMaterial::UnoSubmit,
            effectCards_.size() == state_->required ? Paper : XMFLOAT4{0.35f, 0.37f, 0.42f, 1},
            effectCards_.size() == state_->required);
        break;
    case lobby::UnoPhase::ReserveColor:
    case lobby::UnoPhase::Turn:
        break; // Shared color swatches below the piles.
    }
}

void UnoScene::RefreshTable()
{
    objects_.clear();
    hits_.clear();
    if (!state_ || rouletteRemaining_ > 0.0f) return;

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
                const auto x = (static_cast<float>(card) - static_cast<float>(backs - 1) * 0.5f) * 0.048f;
                const auto height = Tabletop + 0.012f + static_cast<float>(card) * 0.006f;
                if (player == state_->detected && DetectedSpecial(*state_, static_cast<std::size_t>(card))) {
                    objects_.push_back(Tile(x, -0.92f, 0.128f, 0.181f, height - 0.004f,
                                            angle, RoomMaterial::Brass, GoldEdge, 0.95f));
                }
                objects_.push_back(Tile(x, -0.92f, 0.115f, 0.168f, height, angle, RoomMaterial::UnoBack, Paper, 0.08f));
            }
        }
        if (player == state_->winner) {
            const float z = player == self_ ? -0.99f : -1.065f;
            objects_.push_back(Tile(0, z, 0.19f, 0.026f, Tabletop + 0.009f, angle,
                                    RoomMaterial::Brass, GoldEdge, 0.8f));
        }
    }

    const auto shownTop = PlayInFlight() ? playedCard_->previousTop : state_->top;
    const auto shownColor = PlayInFlight() ? playedCard_->previousColor : state_->activeColor;
    tile(DiscardX, PileZ, 0.282f, 0.388f, 0.010f, RoomMaterial::Walnut, Paper);
    tile(DiscardX, PileZ, PileWidth, PileDepth, DiscardLift, CardFace(shownTop.mark),
         Color(shownTop.color), IsUnoWild(shownTop.mark) ? WildFaceEmission : 0.27f);
    tile(0, PileZ, 0.085f, 0.122f, 0.012f, RoomMaterial::Plaster, Color(shownColor), 0.28f);
    if (state_->canDraw) {
        tile(DeckX, PileZ + 0.014f, 0.252f, 0.357f, 0.006f, RoomMaterial::UnoBack, Paper);
        button(Control::Draw, DeckX, PileZ, PileWidth, PileDepth, RoomMaterial::UnoBack, CanDrawOrPass());
    } else {
        button(Control::Draw, DeckX, PileZ, PileWidth, PileDepth, RoomMaterial::UnoPass, CanDrawOrPass());
    }

    MakeDetectionRow();
    if (!hand_) return;
    const HandLayout layout(hand_->cards.size());
    const auto visible = drawnCards_ ? drawnCards_->first + drawnCards_->landed : hand_->cards.size();
    const bool picking = MyEffect() && SelectingCards(state_->phase);
    const bool closingGap = playedCard_ && hand_->revision != playedCard_->handRevision;
    const HandLayout previous(drawnCards_ ? drawnCards_->first : closingGap ? playedCard_->handSize : 0);
    const float slide = Ease((drawnCards_ ? drawnCards_->elapsed : closingGap ? playedCard_->elapsed : 0.0f) /
                            HandSlideDuration);
    for (std::size_t index = 0; index < visible; ++index) {
        if (playedCard_ && hand_->revision == playedCard_->handRevision && index == playedCard_->index) continue;
        const auto card = hand_->cards[index];
        auto pose = layout.At(index);
        if (drawnCards_ && index < drawnCards_->first) {
            pose = Interpolate(previous.At(index), pose, slide);
        } else if (!drawnCards_ && closingGap) {
            const auto oldIndex = index + (index >= playedCard_->index ? 1 : 0);
            if (oldIndex < playedCard_->handSize) {
                pose = Interpolate(previous.At(oldIndex), pose, slide);
            }
        }
        const bool playable = MyTurn() && uno::CanPlay(card, *state_, static_cast<std::size_t>(focus_.Seat()));
        const bool selected = selected_ == index ||
            std::find(effectCards_.begin(), effectCards_.end(), index) != effectCards_.end();
        auto tint = Color(card.color);
        if (MyTurn() && !playable) {
            tint.x *= 0.56f; tint.y *= 0.56f; tint.z *= 0.56f;
        }
        if (playable || picking || selected) {
            tile(pose.x, pose.z, pose.width + std::min(0.012f, pose.width * 0.14f),
                 pose.depth + std::min(0.008f, pose.depth * 0.10f), 0.004f, RoomMaterial::Brass,
                 selected ? Paper : GoldEdge, selected ? 0.95f : 0.54f);
        }
        tile(pose.x, pose.z, pose.width, pose.depth, selected ? SelectedLift : HandLift, CardFace(card.mark), tint,
             IsUnoWild(card.mark) ? WildFaceEmission : 0.23f);
        if (playable || picking) {
            hits_.push_back({picking ? Control::EffectCard : Control::Card, index,
                pose.x, pose.z, pose.width, pose.depth, selected});
        }
    }

    const bool choosing = selected_ && hand_->cards[*selected_].color == UnoColor::Wild;
    const bool reserving = MyEffect() && state_->phase == lobby::UnoPhase::ReserveColor;
    if (choosing || reserving) {
        for (std::size_t index = 0; index < ColorNames.size(); ++index) {
            const auto color = static_cast<UnoColor>(index);
            const float x = -0.42f + static_cast<float>(index) * 0.155f;
            if (choice_ == color) tile(x, ControlZ, 0.142f, 0.151f, 0.006f, RoomMaterial::Brass, Paper, 0.95f);
            tile(x, ControlZ, 0.123f, 0.130f, 0.015f, RoomMaterial::Plaster, Color(color), 0.28f);
            if (MyTurn() || reserving) hits_.push_back({Control::Color, index, x, ControlZ, 0.142f, 0.151f});
        }
    }
    if (state_->phase == lobby::UnoPhase::Turn && state_->turn == self_) {
        button(Control::Submit, 0.46f, ControlZ, 0.27f, 0.154f, RoomMaterial::UnoSubmit,
               MyTurn() && selected_ && (!choosing || choice_.has_value()));
    } else if (reserving) {
        button(Control::EffectSubmit, 0.46f, ControlZ, 0.27f, 0.154f, RoomMaterial::UnoSubmit, choice_.has_value());
    }
    MakeEffectControls();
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
    case Control::Card:
        if (selected_ == hit.index) selected_.reset();
        else selected_ = hit.index;
        choice_.reset();
        break;
    case Control::Color: choice_ = static_cast<lobby::UnoColor>(hit.index); break;
    case Control::Target:
        request = lobby::C2S_UnoEffect{state_->revision, seats_[hit.index].id};
        break;
    case Control::TradeCount: {
        lobby::C2S_UnoEffect effect{state_->revision};
        effect.count = static_cast<std::uint8_t>(hit.index);
        request = effect;
        break;
    }
    case Control::EffectCard: {
        const auto index = static_cast<std::uint8_t>(hit.index);
        const auto selected = std::find(effectCards_.begin(), effectCards_.end(), index);
        if (selected != effectCards_.end()) effectCards_.erase(selected);
        else if (effectCards_.size() < state_->required) effectCards_.push_back(index);
        break;
    }
    case Control::EffectSubmit: {
        lobby::C2S_UnoEffect effect{state_->revision};
        effect.color = choice_.value_or(lobby::UnoColor::Wild);
        effect.count = static_cast<std::uint8_t>(effectCards_.size());
        std::copy(effectCards_.begin(), effectCards_.end(), effect.indices.begin());
        request = effect;
        break;
    }
    case Control::InspectPrevious: --detectionPage_; break;
    case Control::InspectNext: ++detectionPage_; break;
    }
    waiting_ |= request.has_value();
    RefreshTable();
    return request;
}

std::optional<lobby::Request> UnoScene::Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer)
{
    if (action != ScenePointer::Click || !focus_.FirstPerson() || !focus_.Ready() || rouletteRemaining_ > 0.0f) {
        return std::nullopt;
    }
    if (const auto hit = renderer.PointOnPlane(point, InputHeight)) {
        XMFLOAT3 local;
        XMStoreFloat3(&local, XMVector3TransformCoord(XMLoadFloat3(&*hit), XMMatrixRotationY(-facing_)));
        if (local.x * local.x + local.z * local.z <= 1.175f * 1.175f) {
            if (!focus_.LookingAtTable()) {
                if (const auto player = renderer.PlayerAt(point)) return focus_.LookAtPlayer(*player);
                return focus_.LookAtTable();
            }
            if (PlayInFlight() || drawnCards_ || exchange_) return std::nullopt;
            const auto findHit = [&](const XMFLOAT3& at, bool raised) {
                return std::find_if(hits_.begin(), hits_.end(), [&](const Hit& control) {
                    return control.raised == raised && std::abs(at.x - control.x) <= control.width * 0.5f &&
                           std::abs(at.z - control.z) <= control.depth * 0.5f;
                });
            };
            if (selected_ || !effectCards_.empty()) {
                if (const auto raised = renderer.PointOnPlane(point, InputHeight + SelectedLift - HandLift)) {
                    XMFLOAT3 at;
                    XMStoreFloat3(&at, XMVector3TransformCoord(XMLoadFloat3(&*raised), XMMatrixRotationY(-facing_)));
                    const auto target = findHit(at, true);
                    if (target != hits_.end()) return Click(*target);
                }
            }
            const auto target = findHit(local, false);
            return target == hits_.end() ? std::nullopt : Click(*target);
        }
    }
    if (const auto player = renderer.PlayerAt(point)) return focus_.LookAtPlayer(*player);
    return focus_.LookAtTable();
}

bool UnoScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    const auto hiddenSeat = focus_.FirstPerson() ? focus_.Seat() : -1;
    auto camera = focus_.Camera();
    if (focus_.LookingAtTable()) camera.minimumHorizontalFov = 56.0f;
    if (rouletteRemaining_ > 0.0f) {
        std::vector<RoomObject> roulette;
        MakeRoulette(roulette);
        return DrawWorld(renderer, room, camera, lobby::Game::Uno, false, {roulette},
                         hiddenSeat, focus_.HeadPoses());
    }
    std::span<const RoomObject> lights;
    if (turnGlowRemaining_ > 0.0f) lights = handLights_;
    std::vector<RoomObject> movingCards;
    MakeMovingCards(movingCards);
    std::array<RoomObject, 3> arrow;
    const auto turn = std::span(arrow).first(BuildTurnIndicators(arrow));
    return DrawWorld(renderer, room, camera, lobby::Game::Uno, false, {objects_, movingCards, turn, lights},
                     hiddenSeat, focus_.HeadPoses(), focus_.LookingAtTable());
}

void UnoScene::DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const
{
    if (!state_) return;
    const auto name = [&](lobby::PlayerId id) {
        const auto seat = std::find_if(seats_.begin(), seats_.end(), [id](const auto& player) { return player.id == id; });
        return id == self_ ? std::wstring(L"나") : seat == seats_.end() ? std::wstring{} : ToWide(seat->name);
    };
    const auto actor = EffectPlayer(*state_);
    const auto rule = static_cast<std::size_t>(state_->rule);
    const auto headline = rouletteRemaining_ > 0.0f ? std::wstring(L"커스텀 규칙 룰렛") :
        state_->winner ? L"승리  " + name(state_->winner) :
        actor == self_ ? L"내 차례" : L"현재 차례  " + name(actor);
    std::wstring hint = RuleHints[rule];
    if (rouletteRemaining_ > 0.0f) hint = L"테이블 중앙에서 이번 경기의 규칙을 정합니다.";
    else if (state_->winner) hint = L"방장이 ‘대기실로’를 누르면 돌아갑니다.";
    else if (!focus_.LookingAtTable()) hint = L"테이블을 클릭해 카드 보기";
    else if (waiting_) hint = L"호스트 판정 대기 중";
    else if (state_->phase != lobby::UnoPhase::Turn) {
        if (actor != self_) {
            hint = name(actor) + L" 님이 " + RuleNames[rule] + L" 선택 중";
        } else {
            switch (state_->phase) {
            case lobby::UnoPhase::Target: hint = L"테이블에서 대상의 자리 번호를 누르세요."; break;
            case lobby::UnoPhase::TradeCount: hint = L"교환할 장수를 누르세요."; break;
            case lobby::UnoPhase::Recycle:
            case lobby::UnoPhase::TradeOffer:
            case lobby::UnoPhase::TradeReply:
                hint = L"손패 " + std::to_wstring(state_->required) + L"장 선택 → 체크";
                break;
            case lobby::UnoPhase::ReserveColor: hint = L"다음 내 차례에 적용할 색 선택 → 체크"; break;
            case lobby::UnoPhase::Turn: break;
            }
        }
    } else if (state_->blockedSeats & (1u << static_cast<std::size_t>(focus_.Seat())) && MyTurn()) {
        hint = L"특수 봉인 · 이번 차례에는 숫자만 낼 수 있습니다.";
    } else if (MyTurn()) {
        const auto mark = selected_ ? hand_->cards[*selected_].mark : lobby::UnoMark::Zero;
        if (mark == lobby::UnoMark::Customizable) {
            hint = std::wstring(L"커스텀 · 색 선택 → 체크\n") + RuleHints[rule];
        } else if (mark == lobby::UnoMark::WildDrawFour) {
            hint = L"와일드 +4 · 색 선택 → 체크\n다음 사람에게 4장";
        } else if (mark == lobby::UnoMark::Wild) {
            hint = L"일반 와일드 · 색 선택 → 체크";
        } else if (!state_->canDraw) {
            hint = CanDrawOrPass() ? L"덱 소진 · 왼쪽 화살표로 차례 넘기기" :
                                     L"덱 소진 · 빛나는 카드 선택 후 제출";
        } else {
            hint = L"빛나는 카드 선택 → 체크로 제출\n왼쪽 더미 → 뽑고 차례 넘기기";
        }
    }
    room.DrawPanel(dc, area, status.empty() ? hint : status,
                   L"우노", headline, false, false, L"", L"");

    const LONG left = LobbyView::Split(area) + 26;
    const LONG right = area.right - 26;
    const LONG cell = (right - left) / 3;
    const auto font = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    for (std::size_t seat = 0; seat < capacity_; ++seat) {
        if (!seats_[seat].id) continue;
        const auto player = seats_[seat].id;
        const LONG x = left + static_cast<LONG>(seat % 3) * cell;
        const LONG y = 145 + static_cast<LONG>(seat / 3) * 18;
        const auto textColor = player == actor || player == state_->winner
            ? RGB(244, 199, 126) : RGB(232, 221, 205);
        const auto label = std::to_wstring(seat + 1) + L" " + name(player);
        PanelLabel(dc, {x, y, x + cell - 35, y + 18}, label, textColor);
        PanelLabel(dc, {x + cell - 34, y, x + cell - 4, y + 18},
                   std::to_wstring(state_->counts[seat]) + L"장", textColor, DT_RIGHT);
    }
    auto detail = std::wstring(ColorNames[static_cast<std::size_t>(state_->activeColor)]) +
        (state_->reversed ? L" · 역순" : L" · 정순");
    detail += state_->canDraw && state_->drawCount == 0 ? L" · 덱 재구성" : L" · 덱 " + std::to_wstring(state_->drawCount);
    PanelLabel(dc, {left, 183, right, 203}, detail, RGB(198, 185, 168));
    if (rouletteRemaining_ == 0.0f && !state_->winner) {
        auto ruleLabel = std::wstring(L"커스텀  ") + RuleNames[rule];
        if (state_->detected) {
            ruleLabel += L" · " + name(state_->detected);
            const auto seat = SeatOf(state_->detected);
            if (seat < capacity_ && state_->counts[seat] > DetectionCardsPerPage) {
                ruleLabel += L" " + std::to_wstring(detectionPage_ + 1) + L"/" +
                    std::to_wstring((state_->counts[seat] + DetectionCardsPerPage - 1) / DetectionCardsPerPage);
            }
        }
        const auto savedColor = state_->reservedColors[static_cast<std::size_t>(focus_.Seat())];
        if (savedColor < lobby::UnoColor::Wild) {
            ruleLabel += L" · " + std::wstring(ColorNames[static_cast<std::size_t>(savedColor)]);
        }
        PanelLabel(dc, {left, 203, right, 225}, ruleLabel, RGB(147, 224, 199));
    }
    SelectObject(dc, font);
}
#endif
