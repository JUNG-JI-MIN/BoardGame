#include "OmokScene.h"
#include "LobbyScene.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace DirectX;
using lobby::OmokSize;
using lobby::Stone;

namespace {
struct Cell {
    int x, z;
    Cell Along(Cell axis, int length) const { return {x + axis.x * length, z + axis.z * length}; }
    int Index() const { return z * OmokSize + x; }
    bool Inside() const { return x >= 0 && x < OmokSize && z >= 0 && z < OmokSize; }
};

constexpr Cell Axes[]{{1, 0}, {0, 1}, {1, 1}, {1, -1}};
constexpr float Grid = 0.107f;
constexpr int Center = OmokSize / 2;
constexpr float Surface = 1.076f;
constexpr float PlaceTime = 0.22f;

bool Is(const lobby::OmokBoard& board, Cell cell, Stone stone)
{
    return cell.Inside() && board[cell.Index()] == stone;
}

int Run(const lobby::OmokBoard& board, Cell cell, Cell axis, Stone stone)
{
    int count = 1;
    for (int direction : {-1, 1}) {
        for (int step = direction; Is(board, cell.Along(axis, step), stone); step += direction) {
            ++count;
        }
    }
    return count;
}

struct Runs { bool five = false; bool overline = false; };

Runs Measure(const lobby::OmokBoard& board, Cell cell, Stone stone)
{
    Runs result;
    for (const auto axis : Axes) {
        const int length = Run(board, cell, axis, stone);
        result.five |= length == 5;
        result.overline |= length > 5;
    }
    return result;
}

int FourCount(const lobby::OmokBoard& board, Cell placed)
{
    int count = 0;
    for (const auto axis : Axes) {
        // The two ends of the same straight four share the same four-stone mask.
        std::array<unsigned, 5> found{};
        int unique = 0;
        for (int start = -4; start <= 0; ++start) {
            if (Is(board, placed.Along(axis, start - 1), Stone::Black) ||
                Is(board, placed.Along(axis, start + 5), Stone::Black)) {
                continue;
            }
            unsigned mask = 0;
            int empty = 0;
            bool blocked = false;
            for (int offset = start; offset < start + 5; ++offset) {
                const auto cell = placed.Along(axis, offset);
                if (Is(board, cell, Stone::Black)) {
                    mask |= 1u << (offset + 4);
                } else if (Is(board, cell, Stone::Empty)) {
                    ++empty;
                } else {
                    blocked = true;
                }
            }
            if (!blocked && empty == 1 &&
                std::find(found.begin(), found.begin() + unique, mask) == found.begin() + unique) {
                found[unique++] = mask;
                if (++count == 2) {
                    return count;
                }
            }
        }
    }
    return count;
}

std::optional<lobby::Error> BlackFoul(lobby::OmokBoard& board, Cell placed, std::uint8_t rules);

int OpenThreeCount(lobby::OmokBoard& board, Cell placed, std::uint8_t rules)
{
    int count = 0;
    for (const auto axis : Axes) {
        std::array<unsigned, 4> found{};
        int unique = 0;
        for (int start = -3; start <= 0; ++start) {
            if (!Is(board, placed.Along(axis, start - 1), Stone::Empty) ||
                !Is(board, placed.Along(axis, start + 4), Stone::Empty) ||
                Is(board, placed.Along(axis, start - 2), Stone::Black) ||
                Is(board, placed.Along(axis, start + 5), Stone::Black)) {
                continue;
            }
            unsigned mask = 0;
            int empty = 0;
            Cell extension{};
            for (int offset = start; offset < start + 4; ++offset) {
                const auto cell = placed.Along(axis, offset);
                if (Is(board, cell, Stone::Black)) {
                    mask |= 1u << (offset + 3);
                } else if (Is(board, cell, Stone::Empty)) {
                    extension = cell;
                    ++empty;
                } else {
                    empty += 2;
                }
            }
            if (empty != 1 ||
                std::find(found.begin(), found.begin() + unique, mask) != found.begin() + unique) {
                continue;
            }
            board[extension.Index()] = Stone::Black;
            const auto run = Measure(board, extension, Stone::Black);
            const bool winsByOverline = run.overline && (rules & lobby::NoOverline) == 0;
            const bool legal = !run.five && !winsByOverline && !BlackFoul(board, extension, rules);
            board[extension.Index()] = Stone::Empty;
            if (legal) {
                found[unique++] = mask;
                if (++count == 2) {
                    return count;
                }
            }
        }
    }
    return count;
}

std::optional<lobby::Error> BlackFoul(lobby::OmokBoard& board, Cell placed, std::uint8_t rules)
{
    const auto run = Measure(board, placed, Stone::Black);
    if (run.five || (run.overline && (rules & lobby::NoOverline) == 0)) {
        return std::nullopt;
    }
    if (run.overline && (rules & lobby::NoOverline)) {
        return lobby::Error::Overline;
    }
    if ((rules & lobby::NoDoubleFour) && FourCount(board, placed) >= 2) {
        return lobby::Error::DoubleFour;
    }
    if ((rules & lobby::NoDoubleThree) && OpenThreeCount(board, placed, rules) >= 2) {
        return lobby::Error::DoubleThree;
    }
    return std::nullopt;
}

XMFLOAT3 Lerp(const XMFLOAT3& from, const XMFLOAT3& to, float amount)
{
    XMFLOAT3 result;
    XMStoreFloat3(&result, XMVectorLerp(XMLoadFloat3(&from), XMLoadFloat3(&to), amount));
    return result;
}

float Ease(float amount)
{
    amount = std::clamp(amount, 0.0f, 1.0f);
    return amount * amount * (3 - 2 * amount);
}

XMFLOAT3 Position(Cell cell)
{
    return {(cell.x - Center) * Grid, Surface + 0.018f, (cell.z - Center) * Grid};
}

RoomObject BoardPart(RoomShape shape, RoomMaterial material, XMFLOAT3 at, XMFLOAT3 scale,
                  XMFLOAT4 tint = {1, 1, 1, 1}, float emission = 0)
{
    return MakeRoomObject(shape, material, XMMatrixScaling(scale.x, scale.y, scale.z) *
        XMMatrixTranslation(at.x, at.y, at.z), tint, emission);
}

RoomObject StoneObject(XMFLOAT3 at, Stone color, float alpha = 1)
{
    constexpr XMFLOAT4 black{0.047f, 0.051f, 0.058f, 1};
    constexpr XMFLOAT4 white{0.95f, 0.93f, 0.83f, 1};
    auto tint = color == Stone::Black ? black : white;
    tint.w = alpha;
    return BoardPart(RoomShape::Sphere, RoomMaterial::Stone, at, {0.097f, 0.034f, 0.097f}, tint);
}
}

std::optional<lobby::Error> omok::Match::Place(Stone player, int x, int z)
{
    const Cell cell{x, z};
    if (state_.turn == Stone::Empty) {
        return lobby::Error::GameNotPlaying;
    }
    if (state_.turn != player) {
        return lobby::Error::WrongTurn;
    }
    if (!cell.Inside()) {
        return lobby::Error::InvalidPacket;
    }
    if (state_.board[cell.Index()] != Stone::Empty) {
        return lobby::Error::Occupied;
    }

    state_.board[cell.Index()] = player;
    if (player == Stone::Black) {
        if (const auto foul = BlackFoul(state_.board, cell, rules_)) {
            state_.board[cell.Index()] = Stone::Empty;
            return foul;
        }
    }
    const auto run = Measure(state_.board, cell, player);
    const bool wins = run.five || (run.overline && (player == Stone::White || !(rules_ & lobby::NoOverline)));
    ++state_.moves;
    state_.lastX = static_cast<std::uint8_t>(x);
    state_.lastZ = static_cast<std::uint8_t>(z);
    state_.winner = wins ? player : Stone::Empty;
    state_.turn = wins || state_.moves == state_.board.size() ? Stone::Empty
        : (player == Stone::Black ? Stone::White : Stone::Black);
    return std::nullopt;
}

static std::vector<RoomObject> MakeOmokBoard()
{
    std::vector<RoomObject> objects;
    objects.push_back(BoardPart(RoomShape::Box, RoomMaterial::Oak, {0, 1.041f, 0}, {1.69f, 0.070f, 1.69f},
                                   {1.35f, 1.18f, 0.92f, 1}, 0.09f));
    for (int line = 0; line < OmokSize; ++line) {
        constexpr XMFLOAT4 ink{0.075f, 0.050f, 0.036f, 1};
        const float axis = (line - Center) * Grid;
        const float length = (OmokSize - 1) * Grid + 0.005f;
        objects.push_back(BoardPart(RoomShape::Box, RoomMaterial::Stone, {axis, Surface + 0.001f, 0},
                                       {0.0045f, 0.0025f, length}, ink));
        objects.push_back(BoardPart(RoomShape::Box, RoomMaterial::Stone, {0, Surface + 0.001f, axis},
                                       {length, 0.0025f, 0.0045f}, ink));
    }
    for (const Cell star : {Cell{3, 3}, {11, 3}, {Center, Center}, {3, 11}, {11, 11}}) {
        auto at = Position(star);
        at.y = Surface + 0.002f;
        objects.push_back(BoardPart(RoomShape::Cylinder, RoomMaterial::Stone, at, {0.019f, 0.004f, 0.019f},
                                       {0.076f, 0.045f, 0.026f, 1}));
    }
    return objects;
}

const std::vector<RoomObject>& OmokBoardPreview()
{
    static const auto board = MakeOmokBoard();
    return board;
}

OmokScene::OmokScene(const lobby::S2C_RoomState& room, const RoomCamera& entryCamera)
    : TableGameScene(room, entryCamera, Surface),
      color_(room.self == room.host ? Stone::Black : Stone::White),
      spectator_(room.self != room.host && room.self != room.seats[1].id)
{
}

void OmokScene::Update(float seconds)
{
    if (animatedCell_ >= 0) {
        placement_ += seconds;
        if (placement_ >= PlaceTime) {
            animatedCell_ = -1;
            RefreshStones();
        }
    }
    TableGameScene::Update(seconds);
}

XMFLOAT3 OmokScene::HeldStone() const
{
    const auto& camera = focus_.Camera();
    const auto eye = XMLoadFloat3(&camera.eye);
    const auto forward = XMVector3Normalize(XMLoadFloat3(&camera.target) - eye);
    const auto right = XMVector3Normalize(XMVector3Cross(XMVectorSet(0, 1, 0, 0), forward));
    const auto up = XMVector3Cross(forward, right);
    const float leaning = std::clamp((camera.fov - 56) / 20, 0.0f, 1.0f);
    XMFLOAT3 result;
    XMStoreFloat3(&result, eye + forward * 0.48f + right * (0.20f + 0.12f * leaning) -
                           up * (0.17f + 0.12f * leaning));
    return result;
}

std::optional<POINT> OmokScene::Intersection(const RoomRenderer& renderer) const
{
    if (spectator_ || !pointer_ || !focus_.Ready() || !focus_.LookingAtTable() ||
        state_.turn != color_ || pending_ || animatedCell_ >= 0) {
        return std::nullopt;
    }
    const auto at = renderer.PointOnPlane(*pointer_, Surface);
    if (!at || std::abs(at->x) > 0.5f * OmokSize * Grid || std::abs(at->z) > 0.5f * OmokSize * Grid) {
        return std::nullopt;
    }
    const Cell cell{static_cast<int>(std::lround(at->x / Grid)) + Center,
                    static_cast<int>(std::lround(at->z / Grid)) + Center};
    if (!cell.Inside() || state_.board[cell.Index()] != Stone::Empty) {
        return std::nullopt;
    }
    return POINT{cell.x, cell.z};
}

std::optional<lobby::Request> OmokScene::Pointer(ScenePointer action, POINT point, const RoomRenderer& renderer)
{
    switch (action) {
    case ScenePointer::Release:
    case ScenePointer::Cancel: break;
    case ScenePointer::Leave: pointer_.reset(); break;
    case ScenePointer::Move: pointer_ = point; break;
    case ScenePointer::Click: {
        pointer_ = point;
        if (!focus_.FirstPerson()) {
            break;
        }
        const auto hit = renderer.PointOnPlane(point, Surface);
        const bool hitsBoard = hit && std::abs(hit->x) <= 0.845f && std::abs(hit->z) <= 0.845f;
        if (focus_.LookingAtTable() && hitsBoard) {
            if (const auto cell = Intersection(renderer)) {
                pending_ = static_cast<int>(cell->y * OmokSize + cell->x);
                return lobby::C2S_PlaceStone{static_cast<std::uint8_t>(cell->x), static_cast<std::uint8_t>(cell->y)};
            }
            break;
        }
        if (const auto player = renderer.PlayerAt(point)) {
            if (const auto look = focus_.LookAtPlayer(*player)) {
                return *look;
            }
            break;
        }
        if (hitsBoard) {
            if (const auto look = focus_.LookAtTable()) {
                return *look;
            }
        }
        break;
    }
    }
    return std::nullopt;
}

bool OmokScene::ApplyOmokState(const lobby::S2C_OmokState& state)
{
    if (pending_ && state.moves > state_.moves) {
        if (state.board[*pending_] == color_) {
            animatedCell_ = *pending_;
            handStart_ = HeldStone();
            placement_ = 0;
        }
        pending_.reset();
    }
    const bool boardChanged = state.board != state_.board;
    state_ = state;
    SetTurnSeat(state.turn == Stone::Empty
        ? std::nullopt : std::optional<std::size_t>{state.turn == Stone::Black ? 0u : 1u});
    if (boardChanged || animatedCell_ >= 0) {
        RefreshStones();
    }
    return true;
}

void OmokScene::RefreshStones()
{
    stones_.clear();
    stones_.reserve(state_.moves);
    for (int index = 0; index < static_cast<int>(state_.board.size()); ++index) {
        if (state_.board[index] != Stone::Empty && index != animatedCell_) {
            stones_.push_back(StoneObject(Position({index % OmokSize, index / OmokSize}), state_.board[index]));
        }
    }
}

bool OmokScene::Draw(RoomRenderer& renderer, const LobbyView& room) const
{
    const auto& camera = focus_.Camera();
    std::array<RoomObject, 3> moving;
    std::size_t count = 0;
    if (const auto preview = Intersection(renderer)) {
        moving[count++] = StoneObject(Position({static_cast<int>(preview->x), static_cast<int>(preview->y)}),
                                      color_, 0.47f);
    }
    if (!spectator_ && focus_.FirstPerson() && (state_.turn != Stone::Empty || animatedCell_ >= 0)) {
        auto hand = HeldStone();
        if (animatedCell_ >= 0) {
            const auto target = Position({animatedCell_ % OmokSize, animatedCell_ / OmokSize});
            hand = Lerp(handStart_, target, Ease(placement_ / PlaceTime));
            hand.y += 0.055f * std::sin(XM_PI * (placement_ / PlaceTime));
        }
        moving[count++] = StoneObject(hand, color_);
        const auto forward = XMVector3Normalize(XMLoadFloat3(&camera.target) - XMLoadFloat3(&camera.eye));
        const auto right = XMVector3Normalize(XMVector3Cross(XMVectorSet(0, 1, 0, 0), forward));
        const auto up = XMVector3Cross(forward, right);
        const auto handCenter = XMLoadFloat3(&hand) - forward * 0.066f + up * 0.017f;
        const XMMATRIX basis(right, up, forward, XMVectorSetW(handCenter, 1));
        auto handObject = MakeRoomObject(RoomShape::Box, RoomMaterial::Stone,
            XMMatrixScaling(0.102f, 0.07f, 0.20f) * basis, {0.77f, 0.46f, 0.30f, 1});
        handObject.toon = true;
        moving[count++] = handObject;
    }
    std::array<RoomObject, 3> arrow;
    const auto turn = std::span(arrow).first(BuildTurnArrow(1.06f, Surface + 0.018f, arrow));
    return DrawWorld(renderer, room, camera, lobby::Game::Omok, false, {stones_, std::span{moving}.first(count), turn},
                     focus_.FirstPerson() ? focus_.Seat() : -1, focus_.HeadPoses(), focus_.LookingAtTable());
}

void OmokScene::DrawPanel(HDC dc, RECT area, const LobbyView& room, const std::wstring& status) const
{
    std::wstring text;
    if (state_.turn == Stone::Empty) {
        text = state_.winner == Stone::Empty ? L"무승부" : spectator_ ?
               (state_.winner == Stone::Black ? L"흑 승리" : L"백 승리") :
               (state_.winner == color_ ? L"승리" : L"패배");
    } else {
        text = state_.turn == Stone::Black ? L"현재 차례  흑" : L"현재 차례  백";
        if (!spectator_) {
            text += color_ == state_.turn ? L"  ·  내 차례" : L"  ·  상대 차례";
        }
    }
    room.DrawPanel(dc, area, status, L"오목", text, false, false,
                   spectator_ ? L"관전 중" : color_ == Stone::Black ? L"내 돌  흑" : L"내 돌  백");
}
