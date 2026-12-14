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
inline constexpr std::uint8_t EmojiCount = 16;
inline constexpr int OmokSize = 15;
inline constexpr std::size_t MaxChessFenBytes = 96;
inline constexpr std::uint8_t NoIntersection = 255;

enum OmokRule : std::uint8_t { NoDoubleThree = 1, NoDoubleFour = 2, NoOverline = 4 };
inline constexpr std::uint8_t AllOmokRestrictions = NoDoubleThree | NoDoubleFour | NoOverline;
enum class Stone : std::uint8_t { Empty, Black, White };
using OmokBoard = std::array<Stone, OmokSize * OmokSize>;

enum class Game : std::uint8_t { Omok = 1, Chess = 2, Uno = 3, HalliGalli = 4, Rummikub = 5 };
inline constexpr std::uint8_t RummikubSeats = 4;
constexpr std::size_t PlaySeatLimit(Game game)
{
    if (game == Game::Rummikub) return RummikubSeats;
    return game == Game::Uno || game == Game::HalliGalli ? MaxRoomSeats : DuelSeats;
}

constexpr bool IsPlayingSeat(Game game, std::size_t seat)
{
    return seat < PlaySeatLimit(game);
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
    ConfigureRoom = 5, StartGame = 6, PlaceStone = 7, ReturnToLobby = 8, TableLook = 9, ChessMove = 10, SendEmoji = 11,
    HalliGalliAction = 30,
    RummikubDraw = 40, RummikubSubmit = 41,
    RoomState = 101, LeftRoom = 102, Chat = 103, Error = 104, RoomClosed = 105, OmokState = 106,
    PlayerLook = 107, ChessState = 108, PlayerDefeated = 109, Emoji = 110,
    UnoPlay = 20, UnoDraw = 21, UnoEffect = 22,
    UnoState = 120, UnoHand = 121,
    HalliGalliState = 130, HalliGalliRejected = 131,
    RummikubState = 140, RummikubRack = 141
};
enum class Error : std::uint8_t {
    InvalidPacket = 1, InvalidName, AlreadyInRoom, RoomNotFound,
    RoomFull, NotInRoom, InvalidChat, HostOnly, NeedTwoPlayers, GameInProgress,
    GameNotPlaying, WrongTurn, Occupied, DoubleThree, DoubleFour, Overline, IllegalChessMove,
    CapacityBelowOccupancy, SpectatorCannotMove, IllegalUnoAction, StaleUnoTurn,
    RummikubLayout, RummikubOpening, RummikubOwnTile, RummikubStale
};

struct Player {
    PlayerId id = 0;
    std::string name;
};

inline bool HasEnoughPlayers(Game game, const std::array<Player, MaxRoomSeats>& seats)
{
    std::size_t players = 0;
    for (std::size_t seat = 0; seat < PlaySeatLimit(game); ++seat) {
        if (seats[seat].id != 0 && ++players == DuelSeats) return true;
    }
    return false;
}

struct C2S_CreateRoom { RoomSettings settings; std::string name; };
struct C2S_JoinRoom { RoomCode code; std::string name; };
struct C2S_LeaveRoom {};
struct C2S_Emoji { std::uint8_t id; };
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
enum class HalliGalliAction : std::uint8_t { Flip, Ring };
struct C2S_HalliGalliAction {
    std::uint32_t matchId, revision;
    HalliGalliAction action;
};

using RummikubTile = std::uint8_t;
using RummikubLayout = std::vector<std::vector<RummikubTile>>;
inline constexpr std::size_t RummikubTileCount = 106;
inline constexpr std::size_t RummikubMeldLimit = 13;

struct C2S_RummikubDraw { std::uint32_t revision; };
struct C2S_RummikubSubmit { std::uint32_t revision; RummikubLayout table; };
using Request = std::variant<C2S_CreateRoom, C2S_JoinRoom, C2S_LeaveRoom, C2S_Chat, C2S_Emoji,
                             C2S_ConfigureRoom, C2S_StartGame, C2S_PlaceStone, C2S_ReturnToLobby, C2S_TableLook,
                             C2S_ChessMove, C2S_UnoPlay, C2S_UnoDraw, C2S_UnoEffect, C2S_HalliGalliAction,
                             C2S_RummikubDraw, C2S_RummikubSubmit>;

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
struct S2C_Emoji { PlayerId sender; std::uint8_t id; };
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

inline constexpr std::uint8_t HalliGalliNoSeat = 255;
inline constexpr std::uint8_t HalliGalliDeckSize = 40;
inline constexpr int HalliGalliMaxCards = HalliGalliDeckSize * MaxRoomSeats;
inline constexpr std::uint8_t HalliGalliMaxAmount = 5;
static_assert(HalliGalliMaxCards <= UINT8_MAX);
inline constexpr std::uint8_t HalliGalliTarget = 5;
enum class HalliGalliFruit : std::uint8_t { None, Watermelon, Banana, Grape, Starfruit };
inline constexpr auto HalliGalliFruitCount = static_cast<std::uint8_t>(HalliGalliFruit::Starfruit);
struct HalliGalliCard {
    HalliGalliFruit fruit = HalliGalliFruit::None;
    std::uint8_t amount = 0;
};
struct HalliGalliPlayer {
    PlayerId id = 0;
    std::uint8_t remaining = 0, pileSize = 0;
    HalliGalliCard face;

    bool CanPlay() const { return id != 0 && remaining != 0; }
};
struct S2C_HalliGalliState {
    std::uint32_t matchId = 0, revision = 0, round = 1;
    std::array<HalliGalliPlayer, MaxRoomSeats> seats{};
    std::uint8_t turn = HalliGalliNoSeat, winner = HalliGalliNoSeat;
    std::uint8_t actor = HalliGalliNoSeat, ringer = HalliGalliNoSeat;
    HalliGalliAction lastAction = HalliGalliAction::Flip;
    bool bellOpen = false, correctRing = false;
};
enum class HalliGalliRejection : std::uint8_t { NoMatch, Inactive, WrongTurn, Stale, BellClosed };
struct S2C_HalliGalliRejected {
    std::uint32_t matchId, revision;
    HalliGalliRejection reason;
};

struct RummikubPlayer {
    PlayerId id = 0;
    std::uint8_t rackCount = 0;
};
struct S2C_RummikubState {
    std::uint32_t revision = 0;
    std::array<RummikubPlayer, RummikubSeats> players{};
    PlayerId turn = 0;
    PlayerId winner = 0;
    std::uint8_t poolCount = 0;
    RummikubLayout table;
};
struct S2C_RummikubRack {
    std::uint32_t revision = 0;
    bool opened = false;
    std::vector<RummikubTile> tiles;
};
using Reply = std::variant<S2C_RoomState, S2C_LeftRoom, S2C_RoomClosed, S2C_Chat, S2C_Emoji, S2C_Error, S2C_OmokState,
                           S2C_PlayerLook, S2C_ChessState, S2C_PlayerDefeated, S2C_UnoState, S2C_UnoHand, S2C_HalliGalliState, S2C_HalliGalliRejected, S2C_RummikubState, S2C_RummikubRack>;

// The TCP layer adds a two-byte big-endian payload length. Each payload starts
// with its packet type. IDs/codes are big-endian and text is length-prefixed UTF-8.
std::string Encode(const Request& request);
std::string Encode(const Reply& reply);
std::optional<Request> DecodeRequest(std::string_view payload);
std::optional<Reply> DecodeReply(std::string_view payload);

}
