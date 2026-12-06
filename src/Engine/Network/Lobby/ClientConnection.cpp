//
// Created by PinkySmile on 20/08/2022.
//

#include <algorithm>
#include <cstring>
#include "ClientConnection.hpp"
#include "version.h"
#include "Network/Exceptions.hpp"
#include "Network/Transport/TCPTransport.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"

namespace Lobby {
	Connection::Remote &ClientConnection::_remote()
	{
		assert_exp(this->_remotes.size() == 1);
		return *this->_remotes.begin()->second;
	}

	void ClientConnection::connect(sf::IpAddress address, unsigned short port, const std::string &name, const HSLColor &color)
	{
		if (!this->_remotes.empty())
			throw NetworkException("Already connected");
		this->_name = name;
		this->_color = color;
		this->_joinSent = false;
		this->_joined = false;
		this->_spectating = false;
		this->_myId = 0;
		this->_players.clear();
		this->_order.clear();
		this->_startedGame.reset();
		this->_udpAnnouncements.clear();
		this->_forwards.clear();

		auto transport = std::make_shared<TCPTransport>(address, port);
		auto &remote = *this->_remotes.emplace(0, std::make_unique<Remote>(*this, transport, 0)).first->second;

		this->_send<ProtoCommon::PacketHello>(remote, REAL_VERSION_STR, sf::IpAddress::Any, 0);
		remote.connectPhase = CONNECTION_STATE_CONNECTING;
	}

	void ClientConnection::setAdvertisedChecksums(std::unordered_map<std::string, uint32_t> factions, std::unordered_map<std::string, uint32_t> maps)
	{
		this->_advertised = LobbyAssetChecksums{std::move(factions), std::move(maps)};
	}

	bool ClientConnection::hasJoined() const
	{
		return this->_joined;
	}

	bool ClientConnection::isAdmin() const
	{
		auto it = this->_players.find(this->_myId);

		return it != this->_players.end() && it->second.admin;
	}

	bool ClientConnection::spectating() const
	{
		return this->_spectating;
	}

	uint8_t ClientConnection::myId() const
	{
		return this->_myId;
	}

	const std::map<uint8_t, LobbyPlayer> &ClientConnection::players() const
	{
		return this->_players;
	}

	GameStartArgs ClientConnection::lobby() const
	{
		GameStartArgs args;

		args.map = this->_map;
		args.settings = this->_settings;
		for (uint8_t id : this->_order)
			args.players.push_back(this->_players.at(id).arg);
		return args;
	}

	const std::optional<GameStartParams> &ClientConnection::startedGame() const
	{
		return this->_startedGame;
	}

	const std::vector<UdpAnnouncement> &ClientConnection::udpAnnouncements() const
	{
		return this->_udpAnnouncements;
	}

	void ClientConnection::updateSelf(const PlayerArg &arg)
	{
		assert_exp(this->_joined);

		const LobbyPlayer &me = this->_players.at(this->_myId);

		// TODO: Get name from settings
		this->_send<ProtoLobby::PacketPlayerUpdate>(this->_remote(), this->_myId, arg, me.name, this->_myId, me.admin);
	}

	void ClientConnection::changeSettings(const std::string &map, const LobbySettings &settings)
	{
		assert_exp(this->_joined);
		this->_send<ProtoLobby::PacketSettingChange>(this->_remote(), map, settings);
	}

	void ClientConnection::requestStart()
	{
		assert_exp(this->_joined);
		this->_send<ProtoLobby::PacketGameStartRequest>(this->_remote());
	}

	void ClientConnection::notifyGameEnd()
	{
		if (this->_remotes.empty())
			return;
		this->_send<ProtoLobby::PacketGameEnd>(this->_remote());
	}

	const std::vector<uint8_t> &ClientConnection::playerOrder() const
	{
		return this->_order;
	}

	std::shared_ptr<ForwardTransport> ClientConnection::openForward(uint8_t peerId)
	{
		auto transport = std::make_shared<ForwardTransport>([this, peerId](const void *data, size_t size) {
			auto packet = ProtoLobby::PacketForward::create(peerId, data, size);

			this->_send(this->_remote(), packet.get(), static_cast<uint32_t>(sizeof(ProtoLobby::PacketForward) + size));
		});

		this->_forwards[peerId] = transport;
		return transport;
	}

	void ClientConnection::leave()
	{
		if (this->_remotes.empty())
			return;

		Remote &remote = this->_remote();

		this->_send<ProtoCommon::PacketQuit>(remote);
		remote.connectPhase = CONNECTION_STATE_DISCONNECTED;
	}

	void ClientConnection::_unexpected(Remote &remote, uint8_t opcode, size_t size)
	{
		this->_send<ProtoCommon::PacketError>(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, opcode, size);
	}

	LobbyPlayer ClientConnection::_playerFromLobby(const ProtoLobby::PackedPlayerLobby &data) const
	{
		LobbyPlayer player;

		player.id = static_cast<uint8_t>(data.index);
		player.name = ProtoLobby::fixedString(data.name, sizeof(data.name));
		player.admin = data.admin;
		player.arg = data.get();
		player.arg.control = player.id == this->_myId;
		return player;
	}

	void ClientConnection::_applyPlayer(const ProtoLobby::PackedPlayerLobby &data, uint8_t id, bool inserted)
	{
		LobbyPlayer player = this->_playerFromLobby(data);

		player.id = id;
		player.arg.control = id == this->_myId;
		if (!this->_players.contains(id)) {
			this->_order.push_back(id);
			inserted = true;
		}
		this->_players[id] = player;
		if (inserted && this->onPlayerJoin)
			this->onPlayerJoin(player);
		else if (!inserted && this->onPlayerUpdate)
			this->onPlayerUpdate(player);
	}

	void ClientConnection::_handlePacket(Remote &remote, ProtoLobby::Packet &packet, size_t size)
	{
		switch (static_cast<int>(packet.opcode)) {
		case ProtoCommon::OPCODE_HELLO:
			return this->_unexpected(remote, packet.opcode, size);
		case ProtoCommon::OPCODE_OLLEH: {
			if (this->_joinSent || remote.connectPhase != CONNECTION_STATE_CONNECTING)
				return this->_unexpected(remote, packet.opcode, size);

			const LobbyAssetChecksums &assets = this->_advertised ? *this->_advertised : lobbyAssetChecksums();
			auto request = ProtoLobby::PacketJoinRequest::create(this->_name, this->_color, assets.factions, assets.maps);

			this->_joinSent = true;
			return this->_send(remote, request.get(), static_cast<uint32_t>(request->packetSize()));
		}
		case ProtoLobby::OPCODE_JOIN_ACCEPT: {
			if (this->_joined)
				return this->_unexpected(remote, packet.opcode, size);

			const ProtoLobby::PacketJoinAccept &accept = packet.joinAccept;

			this->_myId = accept.yourId;
			this->_map = ProtoLobby::fixedString(accept.params.map, sizeof(accept.params.map));
			this->_settings = accept.params.settings.get();
			this->_players.clear();
			this->_order.clear();
			for (size_t i = 0; i < accept.params.playerCount; i++) {
				LobbyPlayer player = this->_playerFromLobby(accept.params.players[i]);

				player.arg.control = player.id == this->_myId;
				this->_order.push_back(player.id);
				this->_players.emplace(player.id, player);
			}
			this->_joined = true;
			this->_spectating = false;
			remote.connectPhase = CONNECTION_STATE_CONNECTED;
			if (this->onJoined)
				this->onJoined();
			return;
		}
		case ProtoLobby::OPCODE_UDP_OPEN: {
			UdpAnnouncement notice;

			notice.magic = packet.udpOpen.magic;
			memcpy(notice.ip, packet.udpOpen.ip, sizeof(notice.ip));
			notice.port = packet.udpOpen.port;
			this->_udpAnnouncements.push_back(notice);
			return;
		}
		case ProtoLobby::OPCODE_PLAYER_JOIN: {
			const ProtoLobby::PacketPlayerJoin &join = packet.playerJoin;

			if (this->_players.contains(join.player))
				return;
			LobbyPlayer player;

			player.id = join.player;
			player.name = ProtoLobby::fixedString(join.name, sizeof(join.name));
			player.arg.color = join.color.get();
			player.arg.control = player.id == this->_myId;
			this->_order.push_back(player.id);
			this->_players.emplace(player.id, player);
			if (this->onPlayerJoin)
				this->onPlayerJoin(player);
			return;
		}
		case ProtoLobby::OPCODE_PLAYER_UPDATE: {
			bool inserted = !this->_players.contains(packet.playerUpdate.player);

			this->_applyPlayer(packet.playerUpdate.data, packet.playerUpdate.player, inserted);
			return;
		}
		case ProtoLobby::OPCODE_PLAYER_LEFT: {
			uint8_t id = packet.playerLeft.player;
			auto order = std::find(this->_order.begin(), this->_order.end(), id);

			this->_players.erase(id);
			if (order != this->_order.end())
				this->_order.erase(order);
			if (this->onPlayerLeft)
				this->onPlayerLeft(id);
			return;
		}
		case ProtoLobby::OPCODE_SETTING_CHANGE:
			this->_map = ProtoLobby::fixedString(packet.settingChange.map, sizeof(packet.settingChange.map));
			this->_settings = packet.settingChange.settings.get();
			if (this->onSettingsChanged)
				this->onSettingsChanged();
			return;
		case ProtoLobby::OPCODE_FORWARD: {
			if (size < sizeof(ProtoLobby::PacketForward))
				return this->_unexpected(remote, packet.opcode, size);

			auto it = this->_forwards.find(packet.forward.player);

			if (it == this->_forwards.end())
				return;

			const char *payload = packet.forward.data;
			size_t payloadSize = size - sizeof(ProtoLobby::PacketForward);

			it->second->queue.emplace_back(payload, payload + payloadSize);
			return;
		}
		case ProtoLobby::OPCODE_GAME_START: {
			if (packet.gameStart.isRequest(size))
				return this->_unexpected(remote, packet.opcode, size);

			const ProtoLobby::PacketGameStart &start = packet.gameStart;
			GameStartParams params;

			params.seed = start.startParams.seed;
			params.map = ProtoLobby::fixedString(start.startParams.map, sizeof(start.startParams.map));
			params.settings = start.startParams.settings.get();
			params.players.reserve(start.startParams.playerCount);
			for (size_t i = 0; i < start.startParams.playerCount; i++)
				params.players.push_back(start.startParams.players[i].get());
			if (!start.spectator) {
				for (size_t i = 0; i < this->_order.size() && i < params.players.size(); i++)
					if (this->_order[i] == this->_myId)
						params.players[i].control = true;
			}
			this->_startedGame = params;
			this->_spectating = start.spectator;
			remote.connectPhase = CONNECTION_STATE_CONNECTED;
			if (this->onGameStart)
				this->onGameStart(params, start.spectator);
			return;
		}
		default:
			return this->_unexpected(remote, packet.opcode, size);
		}
	}
}
