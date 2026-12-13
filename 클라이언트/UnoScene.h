#pragma once

#include "LobbyPackets.h"

#include <chrono>
#include <random>
#include <span>

namespace uno {
bool CanPlay(lobby::UnoCard card, const lobby::S2C_UnoState& state, std::size_t seat);

class Match final {
public:
    using Clock = std::chrono::steady_clock;
    Match(const std::array<lobby::Player, lobby::MaxRoomSeats>& seats, std::mt19937::result_type seed,
          Clock::time_point started = Clock::now());

    const lobby::S2C_UnoState& State() const { return state_; }
    bool Participates(lobby::PlayerId player) const;
    std::optional<lobby::S2C_UnoHand> HandFor(lobby::PlayerId player) const;
    std::optional<lobby::Error> Play(lobby::PlayerId player, const lobby::C2S_UnoPlay& action);
    std::optional<lobby::Error> Draw(lobby::PlayerId player, const lobby::C2S_UnoDraw& action);
    std::optional<lobby::Error> Effect(lobby::PlayerId player, const lobby::C2S_UnoEffect& action);

private:
    std::size_t SeatOf(lobby::PlayerId player) const;
    std::size_t NextSeat(std::size_t seat) const;
    std::size_t DrawableCount() const;
    std::optional<lobby::Error> CheckAction(lobby::PlayerId player, lobby::PlayerId expected,
                                            std::uint32_t revision) const;
    void DrawTo(std::size_t seat, std::size_t count);
    void StartCustom();
    void ChooseTarget(std::size_t seat);
    void Exchange(std::size_t seat, std::span<const std::uint8_t> first, std::span<const std::uint8_t> second);
    void FinishTurn(int steps = 1);
    void Commit();
    void Publish();

    std::mt19937 random_;
    Clock::time_point readyAt_;
    std::array<lobby::PlayerId, lobby::MaxRoomSeats> players_{};
    std::array<std::vector<lobby::UnoCard>, lobby::MaxRoomSeats> hands_;
    std::vector<lobby::UnoCard> deck_;
    std::vector<lobby::UnoCard> discards_;
    lobby::S2C_UnoState state_;
    std::size_t turnSeat_ = 0;
    std::array<std::uint8_t, lobby::UnoTradeLimit> offer_{};
    std::uint32_t exchangeRevision_ = 0;
};
}

#ifndef UNO_MATCH_ONLY
#include "Scene.h"

class UnoScene final : public Scene {
public:
    UnoScene(const lobby::S2C_RoomState& room, const RoomCamera& entry);

    void Update(float seconds) override;
    bool Animating() const override;
    bool TakePanelRefresh() override;
    bool Draw(RoomRenderer& renderer, const LobbyView& room) const override;
    void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const override;
    bool CanReturnToLobby() const override { return state_ && state_->turn == 0; }
    bool ApplyUnoState(const lobby::S2C_UnoState& state) override;
    void ApplyUnoHand(const lobby::S2C_UnoHand& hand) override;
    void ApplyTableLook(const lobby::S2C_PlayerLook& look) override { focus_.Apply(look); }
    std::optional<lobby::Request> Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer) override;
    void OnRejection() override;

private:
    enum class Control {
        Draw, Submit, Card, Color,
        Target, TradeCount, EffectCard, EffectSubmit, InspectPrevious, InspectNext
    };
    struct Hit {
        Control control;
        std::size_t index;
        float x, z, width, depth;
        bool raised = false;
    };
    struct PlayedCard {
        lobby::UnoCard card;
        lobby::UnoCard previousTop;
        lobby::UnoColor previousColor;
        std::size_t index;
        std::uint32_t handRevision;
        std::size_t handSize;
        float elapsed = 0.0f;
    };
    struct DrawnCards {
        std::size_t first;
        std::size_t count;
        float spacing;
        std::size_t landed = 0;
        float elapsed = 0.0f;
    };
    struct ExchangeMotion {
        lobby::PlayerId from, to;
        std::uint8_t count;
        float elapsed = 0.0f;
    };

    bool MyTurn() const;
    bool MyEffect() const;
    bool CanDrawOrPass() const;
    bool PlayInFlight() const;
    std::size_t SeatOf(lobby::PlayerId player) const;
    void RefreshTurnArrow(lobby::PlayerId turn);
    void UpdateTurnGlow();
    void UpdateCardMotion(float seconds);
    void MakeMovingCards(std::vector<RoomObject>& cards) const;
    void MakeRoulette(std::vector<RoomObject>& cards) const;
    void MakeDetectionRow();
    void MakeEffectControls();
    void RefreshTable();
    std::optional<lobby::Request> Click(const Hit& hit);

    TableFocus focus_;
    lobby::PlayerId self_;
    std::array<lobby::Player, lobby::MaxRoomSeats> seats_;
    std::size_t capacity_;
    float facing_;
    std::optional<lobby::S2C_UnoState> state_;
    std::optional<lobby::S2C_UnoHand> hand_;
    std::optional<std::size_t> selected_;
    std::optional<lobby::UnoColor> choice_;
    std::vector<std::uint8_t> effectCards_;
    std::size_t detectionPage_ = 0;
    std::size_t pendingRefill_ = 0;
    bool waiting_ = false;
    bool panelRefresh_ = false;
    float rouletteRemaining_ = 0.0f;
    std::optional<PlayedCard> playedCard_;
    std::optional<DrawnCards> drawnCards_;
    std::optional<ExchangeMotion> exchange_;
    std::optional<lobby::S2C_UnoHand> exchangeHand_;
    float turnGlowRemaining_ = 0.0f;
    std::vector<RoomObject> turnArrow_;
    std::array<RoomObject, 2> handLights_;
    std::vector<RoomObject> objects_;
    std::vector<Hit> hits_;
};
#endif
