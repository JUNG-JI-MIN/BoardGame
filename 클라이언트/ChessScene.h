#pragma once

#include "Scene.h"

const std::vector<RoomObject>& ChessBoardGeometry();
const std::vector<RoomObject>& ChessStartingPieces();

namespace chess_game {
class Match final {
public:
    Match();
    ~Match();
    Match(Match&&) noexcept;
    Match& operator=(Match&&) noexcept;

    const lobby::S2C_ChessState& State() const;
    std::optional<lobby::Error> Play(bool white, std::string_view uci);

private:
    struct Position;
    std::unique_ptr<Position> position_;
};
}

class ChessScene final : public Scene {
public:
    ChessScene(const lobby::S2C_RoomState& room, const RoomCamera& entry);
    ~ChessScene() override;

    void Update(float seconds) override;
    bool Animating() const override { return focus_.Animating(); }
    bool Draw(RoomRenderer& renderer, const LobbyView& room) const override;
    void DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const override;
    bool CanReturnToLobby() const override;
    bool ApplyChessState(const lobby::S2C_ChessState& state) override;
    void ApplyTableLook(const lobby::S2C_PlayerLook& look) override { focus_.Apply(look); }
    void ApplyDefeat(lobby::PlayerId player) override { focus_.LookAtDefeated(player); }
    std::optional<lobby::Request> Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer) override;
    bool NeedsPromotion() const override;
    std::optional<lobby::Request> Promote(char piece) override;
    void OnRejection() override;

private:
    struct Position;
    std::optional<lobby::Request> SelectSquare(int square);
    void SelectPiece(int square);
    void MakePieces();
    void RefreshMarkers();

    TableFocus focus_;
    bool white_;
    bool spectator_;
    std::unique_ptr<Position> position_;
    std::vector<RoomObject> pieces_;
    std::vector<RoomObject> markers_;
};
