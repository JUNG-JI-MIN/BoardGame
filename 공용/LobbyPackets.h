#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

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

enum class Game : std::uint8_t { Omok = 1, Chess = 2, Uno = 3 };
constexpr std::size_t PlaySeatLimit(Game game)
{
    return game == Game::Uno ? MaxRoomSeats : DuelSeats;
}
struct RoomSettings {
    Game game = Game::Omok;
    std::uint8_t capacity = DuelSeats;
    std::uint8_t rules = AllOmokRestrictions;
};
enum class ChessResult : std::uint8_t {
    Playing, WhiteWins, BlackWins, Stalemate, InsufficientMaterial, Repetition, FiftyMoves
};
enum class UnoColor : std::uint8_t { Red, Yellow, Green, Blue, Wild };
enum class UnoMark : std::uint8_t {
    Zero, One, Two, Three, Four, Five, Six, Seven, Eight, Nine, Skip, Reverse, DrawTwo, Wild, WildDrawFour, Customizable
};
enum class UnoRule : std::uint8_t { GroupDraw, HandAttack, RecycleTwo, Trade, PassTwo, Detect, ReserveColor, BlockSpecial, Count };
enum class UnoPhase : std::uint8_t { Turn, Target, Recycle, TradeCount, TradeOffer, TradeReply, ReserveColor };
constexpr bool IsUnoNumber(UnoMark mark) { return mark <= UnoMark::Nine; }
constexpr bool IsUnoWild(UnoMark mark) { return mark >= UnoMark::Wild; }
struct UnoCard {
    UnoColor color;
    UnoMark mark;
    bool operator==(const UnoCard&) const = default;
};
inline constexpr std::uint8_t UnoDeckSize = 112;
inline constexpr std::uint8_t UnoInitialHand = 7;
inline constexpr unsigned UnoRouletteMilliseconds = 2700;
inline constexpr std::size_t UnoTradeLimit = 4;
inline constexpr std::size_t UnoDetectionBytes = (UnoDeckSize + 7) / 8;
enum class PacketType : std::uint8_t {
    CreateRoom = 1, JoinRoom = 2, LeaveRoom = 3, SendChat = 4,
    ConfigureRoom = 5, StartGame = 6, PlaceStone = 7, ReturnToLobby = 8, TableLook = 9, ChessMove = 10,
    RoomState = 101, LeftRoom = 102, Chat = 103, Error = 104, RoomClosed = 105, OmokState = 106,
    PlayerLook = 107, ChessState = 108, PlayerDefeated = 109,
    UnoPlay = 20, UnoDraw = 21, UnoEffect = 22,
    UnoState = 120, UnoHand = 121
};
enum class Error : std::uint8_t {
    InvalidPacket = 1, InvalidName, AlreadyInRoom, RoomNotFound,
    RoomFull, NotInRoom, InvalidChat, HostOnly, NeedTwoPlayers, GameInProgress,
    GameNotPlaying, WrongTurn, Occupied, DoubleThree, DoubleFour, Overline, IllegalChessMove,
    CapacityBelowOccupancy, SpectatorCannotMove, IllegalUnoAction, StaleUnoTurn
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
// The index belongs to the private hand at this revision. Wild means no color choice.
struct C2S_UnoPlay { std::uint32_t revision; std::uint8_t index; UnoColor color; };
struct C2S_UnoDraw { std::uint32_t revision; };
struct C2S_UnoEffect {
    std::uint32_t revision;
    PlayerId target = 0;
    UnoColor color = UnoColor::Wild;
    std::uint8_t count = 0;
    std::array<std::uint8_t, UnoTradeLimit> indices{};
};
using Request = std::variant<C2S_CreateRoom, C2S_JoinRoom, C2S_LeaveRoom, C2S_Chat,
                             C2S_ConfigureRoom, C2S_StartGame, C2S_PlaceStone, C2S_ReturnToLobby, C2S_TableLook,
                             C2S_ChessMove, C2S_UnoPlay, C2S_UnoDraw, C2S_UnoEffect>;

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
struct S2C_UnoState {
    std::uint32_t revision = 0;
    UnoCard top{UnoColor::Red, UnoMark::Zero};
    UnoColor activeColor = UnoColor::Red;
    PlayerId turn = 0;
    PlayerId winner = 0;
    std::array<std::uint8_t, MaxRoomSeats> counts{};
    std::uint8_t drawCount = 0;
    bool canDraw = false;
    bool reversed = false;
    UnoRule rule = UnoRule::GroupDraw;
    UnoPhase phase = UnoPhase::Turn;
    PlayerId tradeTarget = 0;
    std::uint8_t required = 0;
    std::uint8_t blockedSeats = 0;
    std::array<UnoColor, MaxRoomSeats> reservedColors{
        UnoColor::Wild, UnoColor::Wild, UnoColor::Wild, UnoColor::Wild, UnoColor::Wild, UnoColor::Wild};
    PlayerId detected = 0;
    std::array<std::uint8_t, UnoDetectionBytes> specialSlots{};
    std::uint32_t discardRevision = 0;
    PlayerId exchangeFrom = 0;
    PlayerId exchangeTo = 0;
    std::uint8_t exchangeCount = 0;
};
struct S2C_UnoHand {
    std::uint32_t revision = 0;
    std::vector<UnoCard> cards;
};
using Reply = std::variant<S2C_RoomState, S2C_LeftRoom, S2C_RoomClosed, S2C_Chat, S2C_Error, S2C_OmokState,
                           S2C_PlayerLook, S2C_ChessState, S2C_PlayerDefeated, S2C_UnoState, S2C_UnoHand>;

// The TCP layer adds a two-byte big-endian payload length. Each payload starts
// with its packet type. IDs/codes are big-endian and text is length-prefixed UTF-8.
std::string Encode(const Request& request);
std::string Encode(const Reply& reply);
std::optional<Request> DecodeRequest(std::string_view payload);
std::optional<Reply> DecodeReply(std::string_view payload);

}
