#pragma once

#include "LobbyPackets.h"
#include "../클라이언트/ChessScene.h"
#include "../클라이언트/HalliGalliScene.h"
#include "../클라이언트/OmokScene.h"
#include "../클라이언트/UnoScene.h"
#include "../클라이언트/RummikubScene.h"

#include <functional>
#include <random>
#include <unordered_map>

class ServerLog;

class Lobby final {
public:
    using SendReply = std::function<void(lobby::PlayerId, const lobby::Reply&)>;

    Lobby(ServerLog& log, SendReply sendReply);
    void Handle(lobby::PlayerId id, std::string_view payload, bool local);
    void Disconnect(lobby::PlayerId id);

private:
    struct Room {
        lobby::RoomCode code;
        lobby::Game game;
        lobby::PlayerId host;
        std::array<lobby::Player, lobby::MaxRoomSeats> seats;
        std::uint8_t rules = lobby::AllOmokRestrictions;
        std::uint8_t capacity = lobby::DuelSeats;
        std::variant<std::monostate, omok::Match, chess_game::Match, uno::Match, halli_galli::Match, rummikub::Match> match;

        bool HasMatch() const { return !std::holds_alternative<std::monostate>(match); }
    };

    Room* FindRoom(lobby::PlayerId id);
    void Create(lobby::PlayerId id, lobby::C2S_CreateRoom packet);
    void Join(lobby::PlayerId id, lobby::C2S_JoinRoom packet);
    void Leave(lobby::PlayerId id, bool notifyClient);
    void Chat(lobby::PlayerId id, lobby::C2S_Chat packet);
    void Configure(lobby::PlayerId id, lobby::C2S_ConfigureRoom packet);
    void Start(lobby::PlayerId id);
    void Place(lobby::PlayerId id, lobby::C2S_PlaceStone packet);
    void Move(lobby::PlayerId id, const lobby::C2S_ChessMove& packet);
    void UnoAction(lobby::PlayerId id,
                   const std::variant<lobby::C2S_UnoPlay, lobby::C2S_UnoDraw, lobby::C2S_UnoEffect>& action);
    void PlayHalliGalli(lobby::PlayerId id, const lobby::C2S_HalliGalliAction& packet);
    template<class Packet>
    void PlayRummikub(lobby::PlayerId id, const Packet& packet);
    void Look(lobby::PlayerId id, lobby::C2S_TableLook packet);
    void ReturnToLobby(lobby::PlayerId id);
    Room* HostRoom(lobby::PlayerId id);
    void SendState(const Room& room);
    void SendBoard(const Room& room);
    void SendDefeat(const Room& room, lobby::PlayerId player);

    ServerLog& log_;
    SendReply send_;
    bool roomCreated_ = false;
    std::uint32_t nextHalliGalliMatchId_ = 1;
    std::mt19937 random_{std::random_device{}()};
    std::unordered_map<lobby::RoomCode, Room> rooms_;
};
