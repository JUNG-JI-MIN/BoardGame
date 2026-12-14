#include "Lobby.h"
#include "ServerLog.h"

#include <algorithm>
#include <format>
#include <type_traits>
#include <utility>

namespace {
bool IsText(std::string_view text)
{
    if (text.empty() || text.find_first_not_of(' ') == std::string_view::npos) {
        return false;
    }
    if (std::any_of(text.begin(), text.end(), [](unsigned char byte) {
        return byte < 0x20 || byte == 0x7f;
    })) {
        return false;
    }
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                               static_cast<int>(text.size()), nullptr, 0) > 0;
}
}

Lobby::Lobby(ServerLog& log, SendReply sendReply) : log_(log), send_(std::move(sendReply)) {}

void Lobby::Handle(lobby::PlayerId id, std::string_view payload, bool local)
{
    using namespace lobby;
    auto request = DecodeRequest(payload);
    if (!request) {
        send_(id, S2C_Error{Error::InvalidPacket});
        return;
    }
    std::visit([&](auto& packet) {
        using Packet = std::decay_t<decltype(packet)>;
        if constexpr (std::is_same_v<Packet, C2S_CreateRoom>) {
            if (!local || roomCreated_) {
                send_(id, S2C_Error{Error::HostOnly});
            } else {
                Create(id, std::move(packet));
            }
        } else if constexpr (std::is_same_v<Packet, C2S_JoinRoom>) {
            Join(id, std::move(packet));
        } else if constexpr (std::is_same_v<Packet, C2S_LeaveRoom>) {
            Leave(id, true);
        } else if constexpr (std::is_same_v<Packet, C2S_Chat>) {
            Chat(id, std::move(packet));
        } else if constexpr (std::is_same_v<Packet, C2S_Emoji>) {
            const auto* room = FindRoom(id);
            if (!room || !room->HasMatch()) return;
            const Reply reply = S2C_Emoji{id, packet.id};
            for (const auto& seat : room->seats) {
                if (seat.id) send_(seat.id, reply);
            }
        } else if constexpr (std::is_same_v<Packet, C2S_ConfigureRoom>) {
            Configure(id, packet);
        } else if constexpr (std::is_same_v<Packet, C2S_StartGame>) {
            Start(id);
        } else if constexpr (std::is_same_v<Packet, C2S_PlaceStone>) {
            Place(id, packet);
        } else if constexpr (std::is_same_v<Packet, C2S_ReturnToLobby>) {
            ReturnToLobby(id);
        } else if constexpr (std::is_same_v<Packet, C2S_TableLook>) {
            Look(id, packet);
        } else if constexpr (std::is_same_v<Packet, C2S_ChessMove>) {
            Move(id, packet);
        } else if constexpr (std::is_same_v<Packet, C2S_UnoPlay> || std::is_same_v<Packet, C2S_UnoDraw> ||
                             std::is_same_v<Packet, C2S_UnoEffect>) {
            UnoAction(id, packet);
        } else if constexpr (std::is_same_v<Packet, C2S_HalliGalliAction>) {
            PlayHalliGalli(id, packet);
        } else if constexpr (std::is_same_v<Packet, C2S_RummikubDraw> || std::is_same_v<Packet, C2S_RummikubSubmit>) {
            PlayRummikub(id, packet);
        }
    }, *request);
}

void Lobby::Disconnect(lobby::PlayerId id)
{
    Leave(id, false);
}

Lobby::Room* Lobby::FindRoom(lobby::PlayerId id)
{
    for (auto& [code, room] : rooms_) {
        if (std::any_of(room.seats.begin(), room.seats.end(),
                        [id](const auto& seat) { return seat.id == id; })) {
            return &room;
        }
    }
    return nullptr;
}

void Lobby::Create(lobby::PlayerId id, lobby::C2S_CreateRoom packet)
{
    using namespace lobby;
    if (FindRoom(id)) {
        send_(id, S2C_Error{Error::AlreadyInRoom});
        return;
    }
    if (!IsText(packet.name)) {
        send_(id, S2C_Error{Error::InvalidName});
        return;
    }

    std::uniform_int_distribution<RoomCode> codes(MinRoomCode, MaxRoomCode);
    RoomCode code;
    do {
        code = codes(random_);
    } while (rooms_.contains(code));

    const auto& settings = packet.settings;
    Room room{code, settings.game, id, {}, settings.rules, settings.capacity, {}};
    room.seats.front() = {id, std::move(packet.name)};
    const auto position = rooms_.emplace(code, std::move(room)).first;
    roomCreated_ = true;
    log_.Write(std::format("Client #{} created {} room {} (capacity {})", id,
                           settings.game == Game::Uno ? "Uno" :
                               settings.game == Game::HalliGalli ? "Halli Galli" :
                               settings.game == Game::Rummikub ? "Rummikub" :
                               settings.game == Game::Omok ? "Omok" : "Chess", code, settings.capacity));
    SendState(position->second);
}

void Lobby::Join(lobby::PlayerId id, lobby::C2S_JoinRoom packet)
{
    using namespace lobby;
    if (FindRoom(id)) {
        send_(id, S2C_Error{Error::AlreadyInRoom});
        return;
    }
    if (!IsText(packet.name)) {
        send_(id, S2C_Error{Error::InvalidName});
        return;
    }
    const auto position = rooms_.find(packet.code);
    if (position == rooms_.end()) {
        send_(id, S2C_Error{Error::RoomNotFound});
        return;
    }
    Room& room = position->second;
    const auto* rummikubMatch = std::get_if<rummikub::Match>(&room.match);
    if (room.HasMatch() && !rummikubMatch) {
        send_(id, S2C_Error{Error::GameInProgress});
        return;
    }
    const auto end = room.seats.begin() + room.capacity;
    const auto empty = std::find_if(room.seats.begin(), end,
                                    [](const Player& seat) { return seat.id == 0; });
    if (empty == end) {
        send_(id, S2C_Error{Error::RoomFull});
        return;
    }
    *empty = {id, std::move(packet.name)};
    log_.Write(std::format("Client #{} joined room {}", id, room.code));
    SendState(room);
    if (rummikubMatch) send_(id, rummikubMatch->State());
}

void Lobby::Leave(lobby::PlayerId id, bool notifyClient)
{
    using namespace lobby;
    auto* room = FindRoom(id);
    if (!room) {
        if (notifyClient) {
            send_(id, S2C_Error{Error::NotInRoom});
        }
        return;
    }
    if (room->host == id) {
        const RoomCode code = room->code;
        for (const auto& seat : room->seats) {
            if (seat.id != 0 && seat.id != id) {
                send_(seat.id, S2C_RoomClosed{});
            }
        }
        rooms_.erase(code);
        log_.Write(std::format("Host #{} left room {}; room closed", id, code));
        if (notifyClient) {
            send_(id, S2C_LeftRoom{});
        }
        return;
    }

    const auto leaving = std::find_if(room->seats.begin(), room->seats.end(),
                                      [id](const Player& seat) { return seat.id == id; });
    const auto* rummikubMatch = std::get_if<rummikub::Match>(&room->match);
    const bool wasPlaying = rummikubMatch ? rummikubMatch->RackFor(id) != nullptr :
                                          leaving < room->seats.begin() + PlaySeatLimit(room->game);
    *leaving = {};
    if (wasPlaying) {
        room->match.emplace<std::monostate>();
    }
    if (!room->HasMatch()) {
        std::stable_partition(room->seats.begin() + 1, room->seats.end(),
                              [](const Player& seat) { return seat.id != 0; });
    }
    if (notifyClient) {
        send_(id, S2C_LeftRoom{});
    }
    log_.Write(std::format("Client #{} left room {}", id, room->code));
    SendState(*room);
}

void Lobby::Chat(lobby::PlayerId id, lobby::C2S_Chat packet)
{
    using namespace lobby;
    const auto* room = FindRoom(id);
    if (!room) {
        send_(id, S2C_Error{Error::NotInRoom});
        return;
    }
    if (!IsText(packet.text)) {
        send_(id, S2C_Error{Error::InvalidChat});
        return;
    }
    const auto sender = std::find_if(room->seats.begin(), room->seats.end(),
                                     [id](const Player& seat) { return seat.id == id; });
    const Reply reply = S2C_Chat{id, sender->name, std::move(packet.text)};
    for (const auto& seat : room->seats) {
        if (seat.id != 0) {
            send_(seat.id, reply);
        }
    }
}

void Lobby::SendState(const Room& room)
{
    for (const auto& seat : room.seats) {
        if (seat.id != 0) {
            send_(seat.id, lobby::S2C_RoomState{room.code, room.game, room.host, seat.id, room.seats,
                                               room.rules, room.HasMatch(), room.capacity});
        }
    }
}

Lobby::Room* Lobby::HostRoom(lobby::PlayerId id)
{
    auto* room = FindRoom(id);
    if (!room || room->host != id) {
        send_(id, lobby::S2C_Error{room ? lobby::Error::HostOnly : lobby::Error::NotInRoom});
        return nullptr;
    }
    return room;
}

void Lobby::Configure(lobby::PlayerId id, lobby::C2S_ConfigureRoom packet)
{
    auto* room = HostRoom(id);
    if (!room) {
        return;
    }
    if (room->HasMatch()) {
        send_(id, lobby::S2C_Error{lobby::Error::GameInProgress});
        return;
    }
    if (std::count_if(room->seats.begin(), room->seats.end(),
                      [](const auto& seat) { return seat.id != 0; }) > packet.settings.capacity) {
        send_(id, lobby::S2C_Error{lobby::Error::CapacityBelowOccupancy});
        return;
    }
    std::stable_partition(room->seats.begin() + 1, room->seats.end(),
                          [](const lobby::Player& seat) { return seat.id != 0; });
    room->game = packet.settings.game;
    room->capacity = packet.settings.capacity;
    room->rules = packet.settings.rules;
    SendState(*room);
}

void Lobby::Start(lobby::PlayerId id)
{
    using namespace lobby;
    auto* room = HostRoom(id);
    if (!room) {
        return;
    }
    if (room->HasMatch()) {
        send_(id, S2C_Error{Error::GameInProgress});
        return;
    }
    if (!HasEnoughPlayers(room->game, room->seats)) {
        send_(id, S2C_Error{Error::NeedTwoPlayers});
        return;
    }
    if (room->game == Game::Omok) {
        room->match.emplace<omok::Match>(room->rules);
        log_.Write(std::format("Omok started in room {} (restrictions {})", room->code, static_cast<unsigned>(room->rules)));
    } else if (room->game == Game::Uno) {
        room->match.emplace<uno::Match>(room->seats, random_());
        log_.Write(std::format("Uno started in room {}", room->code));
    } else if (room->game == Game::HalliGalli) {
        room->match.emplace<halli_galli::Match>(room->seats, nextHalliGalliMatchId_++, random_());
        log_.Write(std::format("Halli Galli started in room {}", room->code));
    } else if (room->game == Game::Rummikub) {
        const auto seats = std::span(room->seats).first(std::min<std::size_t>(room->capacity, PlaySeatLimit(room->game)));
        room->match.emplace<rummikub::Match>(seats, random_);
        log_.Write(std::format("Rummikub started in room {}", room->code));
    } else {
        room->match.emplace<chess_game::Match>();
        log_.Write(std::format("Chess started in room {}", room->code));
    }
    SendState(*room);
    SendBoard(*room);
}

void Lobby::Place(lobby::PlayerId id, lobby::C2S_PlaceStone packet)
{
    using namespace lobby;
    auto* room = FindRoom(id);
    auto* match = room ? std::get_if<omok::Match>(&room->match) : nullptr;
    if (!match) {
        send_(id, S2C_Error{room ? Error::GameNotPlaying : Error::NotInRoom});
        return;
    }
    if (id != room->host && id != room->seats[1].id) {
        send_(id, S2C_Error{Error::SpectatorCannotMove});
        return;
    }
    const auto stone = room->host == id ? Stone::Black : Stone::White;
    if (const auto error = match->Place(stone, packet.x, packet.z)) {
        send_(id, S2C_Error{*error});
        return;
    }
    SendBoard(*room);
    if (match->State().turn == Stone::Empty) {
        log_.Write(std::format("Omok finished in room {} (winner {})", room->code,
                               static_cast<unsigned>(match->State().winner)));
        if (match->State().winner != Stone::Empty) {
            SendDefeat(*room, match->State().winner == Stone::Black ? room->seats[1].id : room->host);
        }
    }
}

void Lobby::Move(lobby::PlayerId id, const lobby::C2S_ChessMove& packet)
{
    using namespace lobby;
    auto* room = FindRoom(id);
    auto* match = room ? std::get_if<chess_game::Match>(&room->match) : nullptr;
    if (!match) {
        send_(id, S2C_Error{room ? Error::GameNotPlaying : Error::NotInRoom});
        return;
    }
    if (id != room->host && id != room->seats[1].id) {
        send_(id, S2C_Error{Error::SpectatorCannotMove});
        return;
    }
    if (const auto error = match->Play(room->host == id, packet.uci)) {
        send_(id, S2C_Error{*error});
        return;
    }
    SendBoard(*room);
    if (match->State().result != ChessResult::Playing) {
        log_.Write(std::format("Chess finished in room {} (result {})", room->code,
                               static_cast<unsigned>(match->State().result)));
        if (match->State().result == ChessResult::WhiteWins || match->State().result == ChessResult::BlackWins) {
            SendDefeat(*room, match->State().result == ChessResult::WhiteWins ? room->seats[1].id : room->host);
        }
    }
}

void Lobby::UnoAction(lobby::PlayerId id, const std::variant<lobby::C2S_UnoPlay, lobby::C2S_UnoDraw,
                                                           lobby::C2S_UnoEffect>& action)
{
    using namespace lobby;
    auto* room = FindRoom(id);
    auto* match = room ? std::get_if<uno::Match>(&room->match) : nullptr;
    if (!match) {
        send_(id, S2C_Error{room ? Error::GameNotPlaying : Error::NotInRoom});
        return;
    }
    const auto error = std::visit([&](const auto& packet) {
        using Packet = std::decay_t<decltype(packet)>;
        if constexpr (std::is_same_v<Packet, C2S_UnoPlay>) {
            return match->Play(id, packet);
        } else if constexpr (std::is_same_v<Packet, C2S_UnoDraw>) {
            return match->Draw(id, packet);
        } else {
            return match->Effect(id, packet);
        }
    }, action);
    if (error) {
        send_(id, S2C_Error{*error});
        return;
    }
    SendBoard(*room);
    if (match->State().winner) {
        log_.Write(std::format("Uno finished in room {} (winner #{})", room->code, match->State().winner));
    }
}

void Lobby::PlayHalliGalli(lobby::PlayerId id, const lobby::C2S_HalliGalliAction& packet)
{
    using namespace lobby;
    auto* room = FindRoom(id);
    auto* match = room ? std::get_if<halli_galli::Match>(&room->match) : nullptr;
    const auto rejection = match ? match->Play(id, packet) : HalliGalliRejection::NoMatch;
    if (rejection) {
        send_(id, S2C_HalliGalliRejected{packet.matchId, packet.revision, *rejection});
        return;
    }
    SendBoard(*room);
    if (match->Finished()) {
        log_.Write(std::format("Halli Galli finished in room {} (winner #{})", room->code,
                               match->State().seats[match->State().winner].id));
    }
}

template<class Packet>
void Lobby::PlayRummikub(lobby::PlayerId id, const Packet& packet)
{
    using namespace lobby;
    auto* room = FindRoom(id);
    auto* match = room ? std::get_if<rummikub::Match>(&room->match) : nullptr;
    if (!match) {
        send_(id, S2C_Error{room ? Error::GameNotPlaying : Error::NotInRoom});
        return;
    }
    const auto error = [&] {
        if constexpr (std::is_same_v<Packet, C2S_RummikubDraw>) {
            return match->Draw(id, packet.revision);
        } else {
            return match->Submit(id, packet);
        }
    }();
    if (error) {
        send_(id, S2C_Error{*error});
        return;
    }
    SendBoard(*room);
    if (match->State().turn == 0) {
        log_.Write(std::format("Rummikub finished in room {} (winner {})", room->code, match->State().winner));
    }
}

void Lobby::ReturnToLobby(lobby::PlayerId id)
{
    using namespace lobby;
    auto* room = HostRoom(id);
    if (!room) {
        return;
    }
    const bool playing = std::visit([](const auto& match) {
        using Match = std::decay_t<decltype(match)>;
        if constexpr (std::is_same_v<Match, omok::Match>) {
            return match.State().turn != Stone::Empty;
        } else if constexpr (std::is_same_v<Match, chess_game::Match>) {
            return match.State().result == ChessResult::Playing;
        } else if constexpr (std::is_same_v<Match, uno::Match> || std::is_same_v<Match, rummikub::Match>) {
            return match.State().turn != 0;
        } else if constexpr (std::is_same_v<Match, halli_galli::Match>) {
            return !match.Finished();
        } else {
            return false;
        }
    }, room->match);
    if (playing) {
        send_(id, S2C_Error{Error::GameInProgress});
        return;
    }
    room->match.emplace<std::monostate>();
    std::stable_partition(room->seats.begin() + 1, room->seats.end(),
                          [](const Player& seat) { return seat.id != 0; });
    SendState(*room);
}

void Lobby::SendBoard(const Room& room)
{
    std::visit([&](const auto& match) {
        using Match = std::decay_t<decltype(match)>;
        if constexpr (!std::is_same_v<Match, std::monostate>) {
            const lobby::Reply reply = match.State();
            for (const auto& seat : room.seats) {
                if (seat.id != 0) {
                    send_(seat.id, reply);
                    if constexpr (std::is_same_v<Match, uno::Match>) {
                        if (auto hand = match.HandFor(seat.id)) {
                            send_(seat.id, lobby::S2C_UnoHand{std::move(*hand)});
                        }
                    } else if constexpr (std::is_same_v<Match, rummikub::Match>) {
                        if (const auto* rack = match.RackFor(seat.id)) send_(seat.id, *rack);
                    }
                }
            }
        }
    }, room.match);
}

void Lobby::SendDefeat(const Room& room, lobby::PlayerId player)
{
    const lobby::Reply reply = lobby::S2C_PlayerDefeated{player};
    for (const auto& seat : room.seats) {
        if (seat.id != 0) {
            send_(seat.id, reply);
        }
    }
}

void Lobby::Look(lobby::PlayerId id, lobby::C2S_TableLook packet)
{
    const auto* room = FindRoom(id);
    if (!room || !room->HasMatch() || packet.target == id ||
        (packet.target != 0 && std::none_of(room->seats.begin(), room->seats.end(),
            [&](const auto& seat) { return seat.id == packet.target; }))) {
        return;
    }
    const lobby::Reply look = lobby::S2C_PlayerLook{id, packet.target};
    for (const auto& seat : room->seats) {
        if (seat.id != 0 && seat.id != id) {
            send_(seat.id, look);
        }
    }
}
