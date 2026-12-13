#include "ChessScene.h"
#include "LobbyScene.h"
#include "RoomResources.h"

// Disservin/chess-library, e6ef6b7a54a38534864f4cdafe8354162cd3e23e (MIT).
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4244)
#endif
#include "../third_party/chess-library/chess.hpp"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

using namespace DirectX;

namespace {
using lobby::ChessResult;
constexpr int Files = 8;
constexpr float Tile = 0.198f;
constexpr float HalfBoard = Files * Tile / 2;
constexpr float Surface = 1.081f;

bool WhiteToMove(const chess::Board& board) { return board.sideToMove() == chess::Color::WHITE; }

lobby::ChessResult Result(const chess::Board& board)
{
    switch (board.isGameOver().first) {
    case chess::GameResultReason::CHECKMATE:
        return WhiteToMove(board) ? ChessResult::BlackWins : ChessResult::WhiteWins;
    case chess::GameResultReason::STALEMATE: return ChessResult::Stalemate;
    case chess::GameResultReason::INSUFFICIENT_MATERIAL: return ChessResult::InsufficientMaterial;
    case chess::GameResultReason::THREEFOLD_REPETITION: return ChessResult::Repetition;
    case chess::GameResultReason::FIFTY_MOVE_RULE: return ChessResult::FiftyMoves;
    default: return ChessResult::Playing;
    }
}

int SquareOf(std::string_view text) { return (text[1] - '1') * Files + text[0] - 'a'; }

XMFLOAT3 SquareCenter(int square)
{
    return {(static_cast<float>(square % Files) + 0.5f) * Tile - HalfBoard, Surface,
            (static_cast<float>(square / Files) + 0.5f) * Tile - HalfBoard};
}

RoomObject Shape(RoomShape shape, RoomMaterial material, XMFLOAT3 at, XMFLOAT3 scale,
                 XMFLOAT4 color = {1, 1, 1, 1}, float emission = 0)
{
    return MakeRoomObject(shape, material, XMMatrixScaling(scale.x, scale.y, scale.z) *
        XMMatrixTranslation(at.x, at.y, at.z), color, emission);
}

void AddPiece(std::vector<RoomObject>& objects, int square, chess::Piece piece)
{
    const auto base = SquareCenter(square);
    const bool white = piece.color() == chess::Color::WHITE;
    constexpr float scale = 0.192f;
    const auto world = XMMatrixScaling(scale, scale, scale) * XMMatrixRotationY(white ? 0.0f : XM_PI) *
                       XMMatrixTranslation(base.x, base.y, base.z);
    const XMFLOAT4 ivory{1.0f, 0.91f, 0.74f, 1};
    const XMFLOAT4 ebony{0.14f, 0.13f, 0.15f, 1};
    auto object = MakeRoomObject(RoomShape::Asset, RoomMaterial::Stone, world, white ? ivory : ebony, 0.025f);
    object.mesh.resource = IDR_CHESS_MESHES;
    // The exported order mirrors PieceType: pawn, knight, bishop, rook, queen, king.
    object.mesh.index = static_cast<std::uint16_t>(static_cast<int>(piece.type()));
    objects.push_back(object);
}
}

struct chess_game::Match::Position {
    chess::Board board;
    lobby::S2C_ChessState wire{board.getFen(), {}, ChessResult::Playing};
};

chess_game::Match::Match() : position_(std::make_unique<Position>()) {}
chess_game::Match::~Match() = default;
chess_game::Match::Match(Match&&) noexcept = default;
chess_game::Match& chess_game::Match::operator=(Match&&) noexcept = default;
const lobby::S2C_ChessState& chess_game::Match::State() const { return position_->wire; }

std::optional<lobby::Error> chess_game::Match::Play(bool white, std::string_view uci)
{
    auto& [board, wire] = *position_;
    if (wire.result != ChessResult::Playing) {
        return lobby::Error::GameNotPlaying;
    }
    if (WhiteToMove(board) != white) {
        return lobby::Error::WrongTurn;
    }

    chess::Movelist moves;
    chess::movegen::legalmoves(moves, board);
    const auto move = std::find_if(moves.begin(), moves.end(), [&](const auto& candidate) {
        return chess::uci::moveToUci(candidate) == uci;
    });
    if (move == moves.end()) {
        return lobby::Error::IllegalChessMove;
    }
    board.makeMove<true>(*move);
    wire = {board.getFen(), std::string(uci), Result(board)};
    return std::nullopt;
}

struct ChessScene::Position {
    struct Destination {
        std::string uci;
        int square;
        bool capture;
    };

    chess::Board board;
    lobby::S2C_ChessState wire;
    std::vector<Destination> moves;
    std::vector<std::string> promotions;
    std::optional<int> selected;
    bool pending = false;
};

static std::vector<RoomObject> MakeChessBoard()
{
    std::vector<RoomObject> objects;
    objects.push_back(Shape(RoomShape::Box, RoomMaterial::Walnut, {0, Surface - 0.050f, 0},
                                  {1.74f, 0.095f, 1.74f}));
    for (int square = 0; square < Files * Files; ++square) {
        auto center = SquareCenter(square);
        center.y -= 0.004f;
        const bool light = ((square / Files + square % Files) % 2) != 0;
        const XMFLOAT4 tint = light ? XMFLOAT4{1.30f, 1.27f, 1.17f, 1} : XMFLOAT4{0.48f, 0.50f, 0.45f, 1};
        objects.push_back(Shape(RoomShape::Box, light ? RoomMaterial::Oak : RoomMaterial::Walnut,
            center, {Tile, 0.008f, Tile}, tint, light ? 0.15f : 0.09f));
    }
    return objects;
}

const std::vector<RoomObject>& ChessBoardGeometry()
{
    static const auto board = MakeChessBoard();
    return board;
}

const std::vector<RoomObject>& ChessStartingPieces()
{
    static const auto pieces = [] {
        std::vector<RoomObject> objects;
        const chess::Board initial;
        for (int square = 0; square < Files * Files; ++square) {
            const auto piece = initial.at(chess::Square(square));
            if (piece != chess::Piece::NONE) {
                AddPiece(objects, square, piece);
            }
        }
        return objects;
    }();
    return pieces;
}

ChessScene::ChessScene(const lobby::S2C_RoomState& room, const RoomCamera& entry)
    : TableGameScene(room, entry, Surface, 1.49f),
      white_(room.self == room.host), spectator_(room.self != room.host && room.self != room.seats[1].id),
      position_(std::make_unique<Position>())
{
    MakePieces();
}

ChessScene::~ChessScene() = default;

bool ChessScene::CanReturnToLobby() const { return position_->wire.result != ChessResult::Playing; }
bool ChessScene::NeedsPromotion() const { return !position_->promotions.empty(); }

void ChessScene::OnRejection()
{
    position_->pending = false;
    position_->promotions.clear();
}

bool ChessScene::ApplyChessState(const lobby::S2C_ChessState& state)
{
    chess::Board board;
    if (!board.setFen(state.fen)) {
        return false;
    }
    position_->board = std::move(board);
    position_->wire = state;
    SetTurnSeat(state.result == ChessResult::Playing
        ? std::optional<std::size_t>{WhiteToMove(position_->board) ? 0u : 1u} : std::nullopt);
    position_->selected.reset();
    position_->moves.clear();
    OnRejection();
    MakePieces();
    RefreshMarkers();
    return true;
}

void ChessScene::MakePieces()
{
    pieces_.clear();
    for (int square = 0; square < Files * Files; ++square) {
        const auto piece = position_->board.at(chess::Square(square));
        if (piece != chess::Piece::NONE) {
            AddPiece(pieces_, square, piece);
        }
    }
}

void ChessScene::SelectPiece(int square)
{
    using chess::uci;
    auto& position = *position_;
    position.selected = square;
    position.moves.clear();
    chess::Movelist legal;
    chess::movegen::legalmoves(legal, position.board);
    for (const auto& move : legal) {
        if (move.from() == chess::Square(square)) {
            auto notation = uci::moveToUci(move);
            const int destination = SquareOf(std::string_view(notation).substr(2, 2));
            position.moves.push_back({std::move(notation), destination, position.board.isCapture(move)});
        }
    }
    RefreshMarkers();
}

std::optional<lobby::Request> ChessScene::SelectSquare(int square)
{
    auto& position = *position_;
    if (spectator_ || position.pending || NeedsPromotion() || CanReturnToLobby() || WhiteToMove(position.board) != white_) {
        return std::nullopt;
    }
    const auto piece = position.board.at(chess::Square(square));
    const auto myColor = white_ ? chess::Color::WHITE : chess::Color::BLACK;
    if (piece != chess::Piece::NONE && piece.color() == myColor) {
        SelectPiece(square);
        return std::nullopt;
    }

    for (const auto& move : position.moves) {
        if (move.square == square) {
            if (move.uci.size() == 5) {
                position.promotions.push_back(move.uci);
            } else {
                position.pending = true;
                return lobby::C2S_ChessMove{move.uci};
            }
        }
    }
    return std::nullopt;
}

std::optional<lobby::Request> ChessScene::Promote(char piece)
{
    auto& position = *position_;
    const auto choice = std::find_if(position.promotions.begin(), position.promotions.end(), [piece](const auto& move) {
        return move.back() == piece;
    });
    if (choice == position.promotions.end()) {
        return std::nullopt;
    }
    lobby::Request request = lobby::C2S_ChessMove{*choice};
    position.promotions.clear();
    position.pending = true;
    return request;
}

std::optional<lobby::Request> ChessScene::Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer)
{
    if (action != ScenePointer::Click || !focus_.FirstPerson()) {
        return std::nullopt;
    }
    const auto hit = renderer.PointOnPlane(point, Surface);
    const bool board = hit && hit->x >= -HalfBoard && hit->x < HalfBoard &&
                               hit->z >= -HalfBoard && hit->z < HalfBoard;
    if (focus_.LookingAtTable() && board) {
        if (focus_.Ready()) {
            const auto file = std::clamp(static_cast<int>((hit->x + HalfBoard) / Tile), 0, Files - 1);
            const auto rank = std::clamp(static_cast<int>((hit->z + HalfBoard) / Tile), 0, Files - 1);
            return SelectSquare(rank * Files + file);
        }
        return std::nullopt;
    }
    if (const auto seat = renderer.PlayerAt(point)) {
        if (const auto focus = focus_.LookAtPlayer(*seat)) {
            return *focus;
        }
    } else if (board) {
        if (const auto focus = focus_.LookAtTable()) {
            return *focus;
        }
    }
    return std::nullopt;
}

void ChessScene::RefreshMarkers()
{
    markers_.clear();
    const auto highlight = [&](int square, XMFLOAT4 tint) {
        auto center = SquareCenter(square);
        center.y += 0.002f;
        markers_.push_back(Shape(RoomShape::Box, RoomMaterial::Stone, center,
                                {Tile - 0.008f, 0.003f, Tile - 0.008f}, tint, 0.18f));
    };
    if (!position_->wire.lastMove.empty()) {
        const std::string_view move = position_->wire.lastMove;
        highlight(SquareOf(move.substr(0, 2)), {0.71f, 0.53f, 0.22f, 0.29f});
        highlight(SquareOf(move.substr(2, 2)), {0.83f, 0.63f, 0.29f, 0.35f});
    }
    if (position_->selected) {
        highlight(*position_->selected, {0.23f, 0.66f, 0.50f, 0.56f});
        enum class Marker { None, Move, Capture };
        std::array<Marker, Files * Files> targets{};
        for (const auto& move : position_->moves) {
            targets[move.square] = move.capture ? Marker::Capture : Marker::Move;
        }
        for (int square = 0; square < static_cast<int>(targets.size()); ++square) {
            if (targets[square] == Marker::Capture) {
                highlight(square, {0.88f, 0.38f, 0.26f, 0.51f});
            } else if (targets[square] == Marker::Move) {
                auto center = SquareCenter(square);
                center.y += 0.006f;
                markers_.push_back(Shape(RoomShape::Cylinder, RoomMaterial::Stone, center,
                    {0.060f, 0.009f, 0.060f}, {0.26f, 0.72f, 0.54f, 0.88f}, 0.16f));
            }
        }
    }
}

bool ChessScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    std::array<RoomObject, 3> arrow;
    const auto turn = std::span(arrow).first(BuildTurnArrow(1.06f, Surface + 0.018f, arrow));
    return DrawWorld(renderer, room, focus_.Camera(), lobby::Game::Chess, false, {pieces_, markers_, turn},
                     focus_.FirstPerson() ? focus_.Seat() : -1, focus_.HeadPoses(), focus_.LookingAtTable());
}

void ChessScene::DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const
{
    const auto result = position_->wire.result;
    std::wstring turn;
    if (result == ChessResult::Playing) {
        const bool side = WhiteToMove(position_->board);
        turn = side ? L"현재 차례  백" : L"현재 차례  흑";
        if (position_->board.inCheck()) {
            turn += L"  ·  체크";
        } else if (!spectator_) {
            turn += side == white_ ? L"  ·  내 차례" : L"  ·  상대 차례";
        }
    } else {
        switch (result) {
        case ChessResult::WhiteWins: turn = L"체크메이트  ·  백 승리"; break;
        case ChessResult::BlackWins: turn = L"체크메이트  ·  흑 승리"; break;
        case ChessResult::Stalemate: turn = L"무승부  ·  스테일메이트"; break;
        case ChessResult::InsufficientMaterial: turn = L"무승부  ·  기물 부족"; break;
        case ChessResult::Repetition: turn = L"무승부  ·  동일 포지션 3회"; break;
        case ChessResult::FiftyMoves: turn = L"무승부  ·  50수 규칙"; break;
        default: break;
        }
    }
    std::wstring detail = spectator_ ? L"관전 중" : white_ ? L"내 말  백" : L"내 말  흑";
    if (!position_->wire.lastMove.empty()) {
        detail += L"  ·  최근 수 " + ToWide(position_->wire.lastMove);
    }
    std::wstring_view hint = L"말을 선택한 뒤 이동할 칸을 클릭";
    if (NeedsPromotion()) {
        hint = L"승격할 기물을 선택하세요";
    } else if (position_->selected && position_->moves.empty()) {
        hint = L"선택한 기물은 지금 움직일 수 없습니다";
    }
    room.DrawPanel(dc, area, status, L"체스", turn, false, false, detail, hint);
}
