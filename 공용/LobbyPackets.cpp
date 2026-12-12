#include "LobbyPackets.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace lobby {
namespace {

using Type = PacketType;

bool SupportedGame(Game game) { return game == Game::Omok || game == Game::Chess || game == Game::Rummikub; }

bool ValidSettings(const RoomSettings& settings)
{
    return SupportedGame(settings.game) && settings.capacity >= DuelSeats && settings.capacity <= MaxRoomSeats &&
           (settings.rules & ~AllOmokRestrictions) == 0;
}

bool IsChessMove(std::string_view move)
{
    if (move.size() != 4 && move.size() != 5) {
        return false;
    }
    const auto square = [](char file, char rank) {
        return file >= 'a' && file <= 'h' && rank >= '1' && rank <= '8';
    };
    return square(move[0], move[1]) && square(move[2], move[3]) &&
           (move.size() == 4 || std::string_view("qrbn").find(move[4]) != std::string_view::npos);
}

class Writer {
public:
    void Byte(std::uint8_t value) { bytes.push_back(static_cast<char>(value)); }
    void TypeByte(Type value) { Byte(static_cast<std::uint8_t>(value)); }
    void Number(std::uint32_t value)
    {
        for (int shift = 24; shift >= 0; shift -= 8) {
            Byte(static_cast<std::uint8_t>(value >> shift));
        }
    }
    void Text(std::string_view value)
    {
        if (value.size() > (std::numeric_limits<std::uint8_t>::max)()) {
            throw std::length_error("Lobby packet text exceeds the wire format");
        }
        Byte(static_cast<std::uint8_t>(value.size()));
        bytes.append(value);
    }
    std::string bytes;
};

class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}

    std::uint8_t Byte()
    {
        if (bytes_.empty()) {
            valid_ = false;
            return 0;
        }
        const auto value = static_cast<std::uint8_t>(bytes_.front());
        bytes_.remove_prefix(1);
        return value;
    }
    std::uint32_t Number()
    {
        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index) {
            value = (value << 8) | Byte();
        }
        return value;
    }
    std::string Text(std::size_t maxBytes)
    {
        const std::size_t length = Byte();
        if (length > maxBytes || length > bytes_.size()) {
            valid_ = false;
            return {};
        }
        std::string value(bytes_.substr(0, length));
        bytes_.remove_prefix(length);
        return value;
    }
    bool Done() const { return valid_ && bytes_.empty(); }

private:
    std::string_view bytes_;
    bool valid_ = true;
};

void WriteRummikubLayout(Writer& writer, const RummikubLayout& layout)
{
    if (layout.size() > RummikubTileCount) {
        throw std::length_error("Too many Rummikub rows");
    }
    writer.Byte(static_cast<std::uint8_t>(layout.size()));
    for (const auto& meld : layout) {
        if (meld.size() > RummikubMeldLimit) {
            throw std::length_error("Too many tiles in a Rummikub row");
        }
        writer.Byte(static_cast<std::uint8_t>(meld.size()));
        for (const auto tile : meld) writer.Byte(tile);
    }
}

bool ReadRummikubLayout(Reader& reader, RummikubLayout& layout, bool confirmed)
{
    const std::size_t rows = reader.Byte();
    if (rows > (confirmed ? RummikubTileCount / 3 : RummikubTileCount)) return false;
    std::size_t tiles = 0;
    std::array<bool, RummikubTileCount> seen{};
    for (std::size_t row = 0; row < rows; ++row) {
        const std::size_t size = reader.Byte();
        tiles += size;
        if (size < (confirmed ? 3u : 1u) || size > RummikubMeldLimit || tiles > RummikubTileCount) return false;
        auto& meld = layout.emplace_back();
        for (std::size_t index = 0; index < size; ++index) {
            const auto tile = reader.Byte();
            if (tile >= RummikubTileCount || (confirmed && seen[tile])) return false;
            seen[tile] = true;
            meld.push_back(tile);
        }
    }
    return true;
}

}

std::string Encode(const Request& request)
{
    Writer writer;
    std::visit([&](const auto& packet) {
        using Packet = std::decay_t<decltype(packet)>;
        if constexpr (std::is_same_v<Packet, C2S_CreateRoom>) {
            writer.TypeByte(Type::CreateRoom);
            writer.Byte(static_cast<std::uint8_t>(packet.settings.game));
            writer.Byte(packet.settings.capacity);
            writer.Byte(packet.settings.rules);
            writer.Text(packet.name);
        } else if constexpr (std::is_same_v<Packet, C2S_JoinRoom>) {
            writer.TypeByte(Type::JoinRoom);
            writer.Number(packet.code);
            writer.Text(packet.name);
        } else if constexpr (std::is_same_v<Packet, C2S_LeaveRoom>) {
            writer.TypeByte(Type::LeaveRoom);
        } else if constexpr (std::is_same_v<Packet, C2S_Chat>) {
            writer.TypeByte(Type::SendChat);
            writer.Text(packet.text);
        } else if constexpr (std::is_same_v<Packet, C2S_ConfigureRoom>) {
            writer.TypeByte(Type::ConfigureRoom);
            writer.Byte(static_cast<std::uint8_t>(packet.settings.game));
            writer.Byte(packet.settings.capacity);
            writer.Byte(packet.settings.rules);
        } else if constexpr (std::is_same_v<Packet, C2S_StartGame>) {
            writer.TypeByte(Type::StartGame);
        } else if constexpr (std::is_same_v<Packet, C2S_PlaceStone>) {
            writer.TypeByte(Type::PlaceStone);
            writer.Byte(packet.x);
            writer.Byte(packet.z);
        } else if constexpr (std::is_same_v<Packet, C2S_ReturnToLobby>) {
            writer.TypeByte(Type::ReturnToLobby);
        } else if constexpr (std::is_same_v<Packet, C2S_TableLook>) {
            writer.TypeByte(Type::TableLook);
            writer.Number(packet.target);
        } else if constexpr (std::is_same_v<Packet, C2S_ChessMove>) {
            writer.TypeByte(Type::ChessMove);
            writer.Text(packet.uci);
        } else if constexpr (std::is_same_v<Packet, C2S_RummikubDraw>) {
            writer.TypeByte(Type::RummikubDraw);
            writer.Number(packet.revision);
        } else if constexpr (std::is_same_v<Packet, C2S_RummikubSubmit>) {
            writer.TypeByte(Type::RummikubSubmit);
            writer.Number(packet.revision);
            WriteRummikubLayout(writer, packet.table);
        }
    }, request);
    return std::move(writer.bytes);
}

std::string Encode(const Reply& reply)
{
    Writer writer;
    std::visit([&](const auto& packet) {
        using Packet = std::decay_t<decltype(packet)>;
        if constexpr (std::is_same_v<Packet, S2C_RoomState>) {
            writer.TypeByte(Type::RoomState);
            writer.Number(packet.code);
            writer.Byte(static_cast<std::uint8_t>(packet.game));
            writer.Number(packet.host);
            writer.Number(packet.self);
            writer.Byte(packet.rules);
            writer.Byte(packet.playing ? 1 : 0);
            writer.Byte(packet.capacity);
            for (std::size_t index = 0; index < packet.capacity; ++index) {
                const auto& seat = packet.seats.at(index);
                writer.Number(seat.id);
                writer.Text(seat.name);
            }
        } else if constexpr (std::is_same_v<Packet, S2C_LeftRoom>) {
            writer.TypeByte(Type::LeftRoom);
        } else if constexpr (std::is_same_v<Packet, S2C_RoomClosed>) {
            writer.TypeByte(Type::RoomClosed);
        } else if constexpr (std::is_same_v<Packet, S2C_Chat>) {
            writer.TypeByte(Type::Chat);
            writer.Number(packet.sender);
            writer.Text(packet.name);
            writer.Text(packet.text);
        } else if constexpr (std::is_same_v<Packet, S2C_Error>) {
            writer.TypeByte(Type::Error);
            writer.Byte(static_cast<std::uint8_t>(packet.code));
        } else if constexpr (std::is_same_v<Packet, S2C_PlayerLook>) {
            writer.TypeByte(Type::PlayerLook);
            writer.Number(packet.player);
            writer.Number(packet.target);
        } else if constexpr (std::is_same_v<Packet, S2C_PlayerDefeated>) {
            writer.TypeByte(Type::PlayerDefeated);
            writer.Number(packet.player);
        } else if constexpr (std::is_same_v<Packet, S2C_OmokState>) {
            writer.TypeByte(Type::OmokState);
            writer.Byte(static_cast<std::uint8_t>(packet.turn));
            writer.Byte(static_cast<std::uint8_t>(packet.winner));
            writer.Byte(packet.lastX);
            writer.Byte(packet.lastZ);
            writer.Byte(packet.moves);
            for (const auto stone : packet.board) {
                writer.Byte(static_cast<std::uint8_t>(stone));
            }
        } else if constexpr (std::is_same_v<Packet, S2C_ChessState>) {
            writer.TypeByte(Type::ChessState);
            writer.Text(packet.fen);
            writer.Text(packet.lastMove);
            writer.Byte(static_cast<std::uint8_t>(packet.result));
        } else if constexpr (std::is_same_v<Packet, S2C_RummikubState>) {
            writer.TypeByte(Type::RummikubState);
            writer.Number(packet.revision);
            writer.Number(packet.turn);
            writer.Number(packet.winner);
            writer.Byte(packet.poolCount);
            for (const auto& player : packet.players) {
                writer.Number(player.id);
                writer.Byte(player.rackCount);
            }
            WriteRummikubLayout(writer, packet.table);
        } else if constexpr (std::is_same_v<Packet, S2C_RummikubRack>) {
            if (packet.tiles.size() > RummikubTileCount) throw std::length_error("Too many rack tiles");
            writer.TypeByte(Type::RummikubRack);
            writer.Number(packet.revision);
            writer.Byte(packet.opened ? 1 : 0);
            writer.Byte(static_cast<std::uint8_t>(packet.tiles.size()));
            for (const auto tile : packet.tiles) writer.Byte(tile);
        }
    }, reply);
    return std::move(writer.bytes);
}

std::optional<Request> DecodeRequest(std::string_view payload)
{
    Reader reader(payload);
    Request request;
    switch (static_cast<Type>(reader.Byte())) {
    case Type::CreateRoom: {
        const RoomSettings settings{static_cast<Game>(reader.Byte()), reader.Byte(), reader.Byte()};
        if (!ValidSettings(settings)) {
            return std::nullopt;
        }
        request = C2S_CreateRoom{settings, reader.Text(MaxNameBytes)};
        break;
    }
    case Type::JoinRoom:
        request = C2S_JoinRoom{reader.Number(), reader.Text(MaxNameBytes)};
        break;
    case Type::LeaveRoom: request = C2S_LeaveRoom{}; break;
    case Type::SendChat: request = C2S_Chat{reader.Text(MaxChatBytes)}; break;
    case Type::ConfigureRoom: {
        const RoomSettings settings{static_cast<Game>(reader.Byte()), reader.Byte(), reader.Byte()};
        if (!ValidSettings(settings)) {
            return std::nullopt;
        }
        request = C2S_ConfigureRoom{settings};
        break;
    }
    case Type::StartGame: request = C2S_StartGame{}; break;
    case Type::PlaceStone: request = C2S_PlaceStone{reader.Byte(), reader.Byte()}; break;
    case Type::ReturnToLobby: request = C2S_ReturnToLobby{}; break;
    case Type::TableLook: request = C2S_TableLook{reader.Number()}; break;
    case Type::ChessMove: {
        auto move = reader.Text(5);
        if (!IsChessMove(move)) {
            return std::nullopt;
        }
        request = C2S_ChessMove{std::move(move)};
        break;
    }
    case Type::RummikubDraw: request = C2S_RummikubDraw{reader.Number()}; break;
    case Type::RummikubSubmit: {
        C2S_RummikubSubmit submit{reader.Number(), {}};
        if (!ReadRummikubLayout(reader, submit.table, false)) return std::nullopt;
        request = std::move(submit);
        break;
    }
    default: return std::nullopt;
    }
    if (!reader.Done()) {
        return std::nullopt;
    }
    return request;
}

std::optional<Reply> DecodeReply(std::string_view payload)
{
    Reader reader(payload);
    Reply reply;
    switch (static_cast<Type>(reader.Byte())) {
    case Type::RoomState: {
        S2C_RoomState state{reader.Number(), static_cast<Game>(reader.Byte()),
                            reader.Number(), reader.Number(), {}};
        state.rules = reader.Byte();
        const auto playing = reader.Byte();
        state.capacity = reader.Byte();
        if (!ValidSettings({state.game, state.capacity, state.rules}) || playing > 1) {
            return std::nullopt;
        }
        state.playing = playing != 0;
        for (std::size_t index = 0; index < state.capacity; ++index) {
            auto& seat = state.seats[index];
            seat = {reader.Number(), reader.Text(MaxNameBytes)};
            if ((seat.id == 0) != seat.name.empty() ||
                (seat.id != 0 && std::any_of(state.seats.begin(), state.seats.begin() + index,
                                           [&](const Player& previous) { return previous.id == seat.id; }))) {
                return std::nullopt;
            }
        }
        const auto hasPlayer = [&](PlayerId id) {
            return id != 0 && std::any_of(state.seats.begin(), state.seats.end(),
                [id](const Player& seat) { return seat.id == id; });
        };
        if (state.code < MinRoomCode || state.code > MaxRoomCode || state.seats.front().id != state.host ||
            !hasPlayer(state.host) || !hasPlayer(state.self) || (state.playing && !HasMinimumPlayers(state.game, state.seats))) {
            return std::nullopt;
        }
        reply = std::move(state);
        break;
    }
    case Type::LeftRoom: reply = S2C_LeftRoom{}; break;
    case Type::RoomClosed: reply = S2C_RoomClosed{}; break;
    case Type::PlayerDefeated: {
        const auto player = reader.Number();
        if (player == 0) {
            return std::nullopt;
        }
        reply = S2C_PlayerDefeated{player};
        break;
    }
    case Type::PlayerLook: {
        const S2C_PlayerLook look{reader.Number(), reader.Number()};
        if (look.player == 0 || look.player == look.target) {
            return std::nullopt;
        }
        reply = look;
        break;
    }
    case Type::Chat: {
        S2C_Chat chat{reader.Number(), reader.Text(MaxNameBytes), reader.Text(MaxChatBytes)};
        if (chat.sender == 0 || chat.name.empty() || chat.text.empty()) {
            return std::nullopt;
        }
        reply = std::move(chat);
        break;
    }
    case Type::Error: {
        const auto code = static_cast<Error>(reader.Byte());
        if (code < Error::InvalidPacket || code > Error::RummikubStale) {
            return std::nullopt;
        }
        reply = S2C_Error{code};
        break;
    }
    case Type::OmokState: {
        S2C_OmokState state;
        state.turn = static_cast<Stone>(reader.Byte());
        state.winner = static_cast<Stone>(reader.Byte());
        state.lastX = reader.Byte();
        state.lastZ = reader.Byte();
        state.moves = reader.Byte();
        if (state.turn > Stone::White || state.winner > Stone::White ||
            (state.winner != Stone::Empty && state.turn != Stone::Empty)) {
            return std::nullopt;
        }
        for (auto& stone : state.board) {
            stone = static_cast<Stone>(reader.Byte());
            if (stone > Stone::White) {
                return std::nullopt;
            }
        }
        if (std::count_if(state.board.begin(), state.board.end(), [](Stone stone) { return stone != Stone::Empty; }) != state.moves) {
            return std::nullopt;
        }
        if (state.moves == 0 ? (state.lastX != NoIntersection || state.lastZ != NoIntersection)
                            : (state.lastX >= OmokSize || state.lastZ >= OmokSize ||
                               state.board[state.lastZ * OmokSize + state.lastX] == Stone::Empty)) {
            return std::nullopt;
        }
        reply = std::move(state);
        break;
    }
    case Type::ChessState: {
        S2C_ChessState state{reader.Text(MaxChessFenBytes), reader.Text(5), static_cast<ChessResult>(reader.Byte())};
        if (state.fen.empty() || state.result > ChessResult::FiftyMoves ||
            (!state.lastMove.empty() && !IsChessMove(state.lastMove))) {
            return std::nullopt;
        }
        reply = std::move(state);
        break;
    }
    case Type::RummikubState: {
        S2C_RummikubState state;
        state.revision = reader.Number();
        state.turn = reader.Number();
        state.winner = reader.Number();
        state.poolCount = reader.Byte();
        std::size_t total = state.poolCount;
        std::size_t players = 0;
        for (auto& player : state.players) {
            player = {reader.Number(), reader.Byte()};
            if (player.id == 0) {
                if (player.rackCount != 0) return std::nullopt;
                continue;
            }
            if (std::count_if(state.players.begin(), state.players.end(), [&](const auto& seat) {
                    return seat.id == player.id;
                }) != 1) return std::nullopt;
            ++players;
            total += player.rackCount;
        }
        const auto includes = [&](PlayerId id) {
            return id == 0 || std::any_of(state.players.begin(), state.players.end(),
                                          [id](const auto& player) { return player.id == id; });
        };
        if (state.revision == 0 || players < DuelSeats || (state.turn != 0 && state.winner != 0) ||
            !includes(state.turn) || !includes(state.winner) ||
            !ReadRummikubLayout(reader, state.table, true)) return std::nullopt;
        for (const auto& meld : state.table) total += meld.size();
        if (total != RummikubTileCount) return std::nullopt;
        reply = std::move(state);
        break;
    }
    case Type::RummikubRack: {
        S2C_RummikubRack rack;
        rack.revision = reader.Number();
        const auto opened = reader.Byte();
        const std::size_t count = reader.Byte();
        if (rack.revision == 0 || opened > 1 || count > RummikubTileCount) return std::nullopt;
        rack.opened = opened != 0;
        std::array<bool, RummikubTileCount> seen{};
        for (std::size_t index = 0; index < count; ++index) {
            const auto tile = reader.Byte();
            if (tile >= RummikubTileCount || seen[tile]) return std::nullopt;
            seen[tile] = true;
            rack.tiles.push_back(tile);
        }
        reply = std::move(rack);
        break;
    }
    default: return std::nullopt;
    }
    if (!reader.Done()) {
        return std::nullopt;
    }
    return reply;
}

}
