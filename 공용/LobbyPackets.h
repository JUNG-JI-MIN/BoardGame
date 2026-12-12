#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace lobby {

using PlayerId = std::uint32_t;
using RoomCode = std::uint32_t;
inline constexpr RoomCode MinRoomCode = 100000;
inline constexpr RoomCode MaxRoomCode = 999999;
inline constexpr std::uint8_t DuelSeats = 2;
inline constexpr std::uint8_t MaxRoomSeats = 6;
inline constexpr std::size_t MaxNameBytes = 48;
inline constexpr std::size_t MaxChatBytes = 240;
inline constexpr int OmokSize = 15;
inline constexpr std::size_t MaxChessFenBytes = 96;
inline constexpr std::uint8_t NoIntersection = 255;

enum OmokRule : std::uint8_t { NoDoubleThree = 1, NoDoubleFour = 2, NoOverline = 4 };
inline constexpr std::uint8_t AllOmokRestrictions = NoDoubleThree | NoDoubleFour | NoOverline;
enum class Stone : std::uint8_t { Empty, Black, White };
using OmokBoard = std::array<Stone, OmokSize * OmokSize>;

enum class Game : std::uint8_t { Omok = 1, Chess = 2 };
struct RoomSettings {
    Game game = Game::Omok;
    std::uint8_t capacity = DuelSeats;
    std::uint8_t rules = AllOmokRestrictions;
};
enum class ChessResult : std::uint8_t {
    Playing, WhiteWins, BlackWins, Stalemate, InsufficientMaterial, Repetition, FiftyMoves
};
enum class PacketType : std::uint8_t {
    CreateRoom = 1, JoinRoom = 2, LeaveRoom = 3, SendChat = 4,
    ConfigureRoom = 5, StartGame = 6, PlaceStone = 7, ReturnToLobby = 8, TableLook = 9, ChessMove = 10,
    RoomState = 101, LeftRoom = 102, Chat = 103, Error = 104, RoomClosed = 105, OmokState = 106,
    PlayerLook = 107, ChessState = 108, PlayerDefeated = 109
};
enum class Error : std::uint8_t {
    InvalidPacket = 1, InvalidName, AlreadyInRoom, RoomNotFound,
    RoomFull, NotInRoom, InvalidChat, HostOnly, NeedTwoPlayers, GameInProgress,
    GameNotPlaying, WrongTurn, Occupied, DoubleThree, DoubleFour, Overline, IllegalChessMove,
    CapacityBelowOccupancy, SpectatorCannotMove
};

struct Player {
    PlayerId id = 0;
    std::string name;
};

struct C2S_CreateRoom { RoomSettings settings; std::string name; };
struct C2S_JoinRoom { RoomCode code; std::string name; };
struct C2S_LeaveRoom {};
struct C2S_Chat { std::string text; };
struct C2S_ConfigureRoom { RoomSettings settings; };
struct C2S_StartGame {};
struct C2S_PlaceStone { std::uint8_t x, z; };
struct C2S_ReturnToLobby {};
struct C2S_TableLook { PlayerId target; }; // Zero means the table.
struct C2S_ChessMove { std::string uci; };
using Request = std::variant<C2S_CreateRoom, C2S_JoinRoom, C2S_LeaveRoom, C2S_Chat,
                             C2S_ConfigureRoom, C2S_StartGame, C2S_PlaceStone, C2S_ReturnToLobby, C2S_TableLook,
                             C2S_ChessMove>;

// A zero player ID marks an empty seat. Seated players retain their seat on updates.
struct S2C_RoomState {
    RoomCode code;
    Game game;
    PlayerId host;
    PlayerId self;
    std::array<Player, MaxRoomSeats> seats;
    std::uint8_t rules = AllOmokRestrictions;
    bool playing = false;
    std::uint8_t capacity = DuelSeats;
};
struct S2C_LeftRoom {};
struct S2C_RoomClosed {};
struct S2C_Chat { PlayerId sender; std::string name; std::string text; };
struct S2C_Error { Error code; };
struct S2C_PlayerLook { PlayerId player, target; };
struct S2C_PlayerDefeated { PlayerId player; };
struct S2C_OmokState {
    OmokBoard board{};
    Stone turn = Stone::Black;
    Stone winner = Stone::Empty;
    std::uint8_t lastX = NoIntersection;
    std::uint8_t lastZ = NoIntersection;
    std::uint8_t moves = 0;
};
struct S2C_ChessState {
    std::string fen;
    std::string lastMove;
    ChessResult result = ChessResult::Playing;
};
using Reply = std::variant<S2C_RoomState, S2C_LeftRoom, S2C_RoomClosed, S2C_Chat, S2C_Error, S2C_OmokState,
                           S2C_PlayerLook, S2C_ChessState, S2C_PlayerDefeated>;

// The TCP layer adds a two-byte big-endian payload length. Each payload starts
// with its packet type. IDs/codes are big-endian and text is length-prefixed UTF-8.
std::string Encode(const Request& request);
std::string Encode(const Reply& reply);
std::optional<Request> DecodeRequest(std::string_view payload);
std::optional<Reply> DecodeReply(std::string_view payload);

}
