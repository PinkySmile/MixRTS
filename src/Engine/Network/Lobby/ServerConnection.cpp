//
// Created by PinkySmile on 29/11/2026.
//

#include <algorithm>
#include <utility>
#include "ServerConnection.hpp"
#include "version.h"
#include "Data/Map.hpp"
#include "Data/Spawns.hpp"
#include "Network/Exceptions.hpp"
#include "Network/Transport/TCPTransport.hpp"
#include "Resources/Game.hpp"

namespace Lobby {
	void ServerConnection::host(unsigned short port)
	{
		sf::Socket::Status status = this->_listener.listen(port);

		if (status != sf::Socket::Status::Done)
			throw NetworkException("Failed to listen on port " + std::to_string(port));
		this->_listener.setBlocking(false);
		this->_listening = true;
		this->_assets = lobbyAssetChecksums();
	}

	unsigned short ServerConnection::getPort() const
	{
		return this->_listener.getLocalPort();
	}

	void ServerConnection::update()
	{
		if (this->_listening) {
			while (true) {
				auto socket = std::make_unique<sf::TcpSocket>();
				sf::Socket::Status status = this->_listener.accept(*socket);

				if (status != sf::Socket::Status::Done)
					break;

				std::optional<uint8_t> id = this->_allocateId();

				if (!id)
					continue;

				std::shared_ptr<ITransport> transport(new TCPTransport(socket.release()));

				this->_remotes.emplace(*id, std::make_unique<Remote>(*this, transport, *id));
			}
		}
		Connection::update();
	}

	std::optional<uint8_t> ServerConnection::_allocateId()
	{
		for (int i = 0; i < 256; i++) {
			uint8_t id = this->_nextId++;

			if (id == 0 || this->_remotes.contains(id))
				continue;
			return id;
		}
		return {};
	}

	void ServerConnection::_error(Remote &remote, unsigned code, uint8_t opcode, size_t size)
	{
		this->_send<ProtoCommon::PacketError>(remote, code, opcode, size);
	}

	void ServerConnection::_fail(Remote &remote, unsigned code, uint8_t opcode, size_t size)
	{
		this->_error(remote, code, opcode, size);
		remote.connectPhase = CONNECTION_STATE_DISCONNECTED;
	}

	void ServerConnection::_broadcast(const void *data, size_t size, std::optional<uint8_t> except)
	{
		for (auto &[id, remote] : this->_remotes) {
			if ((except && *except == id) || remote->connectPhase != CONNECTION_STATE_CONNECTED)
				continue;
			try {
				this->_send(*remote, data, static_cast<uint32_t>(size));
			} catch (const NetworkException &) {
				remote->connectPhase = CONNECTION_STATE_DISCONNECTED;
			}
		}
	}

	void ServerConnection::_broadcastPlayer(uint8_t id)
	{
		const PlayerRecord &player = this->_players.at(id);
		ProtoLobby::PacketPlayerUpdate packet(player.id, player.arg, player.name, player.id, player.admin);

		this->_broadcast(&packet, sizeof(packet));
	}

	bool ServerConnection::_isAdmin(uint8_t id) const
	{
		auto it = this->_players.find(id);

		return it != this->_players.end() && it->second.admin;
	}

	const MapInfo *ServerConnection::_findMap(const std::string &path) const
	{
		for (const MapInfo &map : game->modManager.getMaps())
			if (map.path == path)
				return &map;
		return nullptr;
	}

	std::string ServerConnection::_defaultFaction() const
	{
		for (const std::string &name : game->modManager.getFactionList()) {
			if (!this->_assets.factions.contains(name))
				continue;
			if (game->modManager.getFaction(name).isSelectable())
				return name;
		}
		return {};
	}

	bool ServerConnection::_checksumsMatch(const ProtoLobby::PacketJoinRequest &packet, std::unordered_map<std::string, uint32_t> &clientMaps) const
	{
		for (uint16_t i = 0; i < packet.factionCount; i++) {
			std::string name = ProtoLobby::fixedString(packet.factions()[i].name, sizeof(packet.factions()[i].name));
			auto it = this->_assets.factions.find(name);

			if (name.empty())
				continue;
			printf("Check faction %i (%s): %08Xi", i, name.c_str(), packet.factions()[i].crc);
			if (it == this->_assets.factions.end()) {
				printf(": not found\n");
				return false;
			}
			if (it->second != packet.factions()[i].crc) {
				printf(" vs %08X\n", packet.factions()[i].crc);
				return false;
			}
			printf(": OK\n");
		}
		for (uint16_t i = 0; i < packet.mapCount; i++) {
			std::string name = ProtoLobby::fixedString(packet.maps()[i].name, sizeof(packet.maps()[i].name));
			uint32_t crc = packet.maps()[i].crc;
			auto it = this->_assets.maps.find(name);

			if (name.empty())
				continue;
			printf("Check map %i (%s): %08X", i, name.c_str(), packet.maps()[i].crc);
			if (it == this->_assets.maps.end()) {
				printf(": not found\n");
			} else if (it->second != packet.maps()[i].crc) {
				printf(" vs %08X\n", packet.maps()[i].crc);
				return false;
			} else
				printf(": OK\n");
			clientMaps[name] = crc;
		}
		if (!this->_map.empty()) {
			auto client = clientMaps.find(this->_map);
			auto server = this->_assets.maps.find(this->_map);

			if (server == this->_assets.maps.end() || client == clientMaps.end() || client->second != server->second)
				return false;
		}
		return true;
	}

	void ServerConnection::_sendJoinAccept(Remote &remote)
	{
		GameStartArgs args;
		std::vector<std::string> names;
		std::vector<uint32_t> indices;
		uint32_t adminIndex = 0;

		args.map = this->_map;
		args.settings = this->_settings;
		for (size_t i = 0; i < this->_order.size(); i++) {
			const PlayerRecord &player = this->_players.at(this->_order[i]);

			args.players.push_back(player.arg);
			names.push_back(player.name);
			indices.push_back(player.id);
			if (player.admin)
				adminIndex = static_cast<uint32_t>(i);
		}

		std::shared_ptr<ProtoLobby::PacketJoinAccept> packet = ProtoLobby::PacketJoinAccept::create(args, names, adminIndex, indices, remote.id);

		this->_send(remote, packet.get(), static_cast<uint32_t>(packet->packetSize()));
	}

	void ServerConnection::_startGame(Remote &remote, size_t size)
	{
		if (this->_map.empty() || this->_order.empty())
			return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_GAME_START, size);

		GameStartParams params;
		std::vector<PlayerArg> players;

		params.seed = static_cast<unsigned>(game->random());
		params.map = this->_map;
		params.settings = this->_settings;
		for (uint8_t id : this->_order) {
			const PlayerRecord &player = this->_players.at(id);

			if (!this->_assets.factions.contains(player.arg.faction))
				return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_GAME_START, size);
			players.push_back(player.arg);
		}
		try {
			genSpawns(players, params, params.settings.randomSpawn);
		} catch (const std::exception &error) {
			game->logger.error(std::string("Failed to start the lobby: ") + error.what());
			return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_GAME_START, size);
		}
		for (uint8_t id : this->_order) {
			PlayerRecord &player = this->_players.at(id);

			player.inGame = true;
			player.gameEnded = false;
		}
		this->_gameRunning = true;
		this->_lastStart = params;

		std::shared_ptr<ProtoLobby::PacketGameStart> packet = ProtoLobby::PacketGameStart::create(params, false);

		this->_broadcast(packet.get(), packet->packetSize());
	}

	void ServerConnection::_unlockIfDone()
	{
		if (!this->_gameRunning)
			return;
		for (uint8_t id : this->_order) {
			const PlayerRecord &player = this->_players.at(id);

			if (player.inGame && !player.gameEnded)
				return;
		}
		this->_gameRunning = false;
		for (uint8_t id : this->_order) {
			PlayerRecord &player = this->_players.at(id);

			player.inGame = false;
			player.gameEnded = false;
		}
	}

	void ServerConnection::_promoteAdmin()
	{
		for (uint8_t id : this->_order)
			this->_players.at(id).admin = false;
		if (this->_order.empty()) {
			this->_admin = 0;
			return;
		}

		uint8_t id = this->_order.front();

		this->_players.at(id).admin = true;
		this->_admin = id;
		this->_broadcastPlayer(id);
	}

	void ServerConnection::_onRemoteRemoved(Remote &remote)
	{
		this->_spectators.erase(remote.id);

		auto it = this->_players.find(remote.id);

		if (it == this->_players.end())
			return;

		bool wasAdmin = it->second.admin;
		uint8_t id = remote.id;
		auto order = std::find(this->_order.begin(), this->_order.end(), id);

		if (order != this->_order.end())
			this->_order.erase(order);
		this->_players.erase(it);

		ProtoLobby::PacketPlayerLeft left(id);

		this->_broadcast(&left, sizeof(left), id);
		if (wasAdmin)
			this->_promoteAdmin();
		this->_unlockIfDone();
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::Packet &packet, size_t size)
	{
		switch (static_cast<int>(packet.opcode)) {
		case ProtoCommon::OPCODE_HELLO:
			if (remote.connectPhase != CONNECTION_STATE_NOT_INITIALIZED)
				return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			if (packet.common.hello.getMagic() != ProtoCommon::PacketHello::computeMagic(REAL_VERSION_STR))
				return this->_fail(remote, ProtoCommon::ERROR_VERSION_MISMATCH, packet.opcode, size);
			remote.connectPhase = CONNECTION_STATE_CONNECTING;
			return this->_send<ProtoCommon::PacketOlleh>(remote);
		case ProtoLobby::OPCODE_JOIN_REQUEST: {
			if (remote.connectPhase != CONNECTION_STATE_CONNECTING || this->_players.contains(remote.id) || this->_spectators.contains(remote.id))
				return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);

			std::string name = ProtoLobby::fixedString(packet.joinRequest.name, sizeof(packet.joinRequest.name));

			if (name.empty())
				return this->_fail(remote, ProtoCommon::ERROR_INVALID_DATA, packet.opcode, size);
			printf("New player joined: %i %s\n", remote.id, name.c_str());

			std::unordered_map<std::string, uint32_t> maps;

			if (!this->_checksumsMatch(packet.joinRequest, maps))
				return this->_fail(remote, ProtoCommon::ERROR_ASSETS_MISMATCH, packet.opcode, size);
			if (this->_gameRunning) {
				std::shared_ptr<ProtoLobby::PacketGameStart> start = ProtoLobby::PacketGameStart::create(this->_lastStart, true);

				remote.connectPhase = CONNECTION_STATE_CONNECTED;
				this->_spectators.insert(remote.id);
				return this->_send(remote, start.get(), static_cast<uint32_t>(start->packetSize()));
			}

			PlayerRecord record;

			record.id = remote.id;
			record.name = name;
			record.arg.faction = this->_defaultFaction();
			record.arg.color = packet.joinRequest.color.get();
			record.arg.team = static_cast<char>(this->_order.size());
			record.arg.control = true;
			record.admin = this->_order.empty();
			record.maps = std::move(maps);
			if (record.admin)
				this->_admin = record.id;
			this->_order.push_back(record.id);
			this->_players.emplace(record.id, record);
			remote.connectPhase = CONNECTION_STATE_CONNECTED;
			this->_sendJoinAccept(remote);

			ProtoLobby::PacketPlayerJoin joined(record.id, record.name, record.arg.color);

			this->_broadcast(&joined, sizeof(joined), record.id);
			return this->_broadcastPlayer(record.id);
		}
		case ProtoLobby::OPCODE_PLAYER_UPDATE: {
			auto it = this->_players.find(remote.id);

			if (it == this->_players.end())
				return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			if (this->_gameRunning)
				return this->_error(remote, ProtoCommon::ERROR_GAME_ALREADY_STARTED, packet.opcode, size);

			PlayerArg arg = packet.playerUpdate.data.get();

			if (!this->_assets.factions.contains(arg.faction))
				return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, packet.opcode, size);
			if (arg.spawnPointIndex) {
				const MapInfo *map = this->_map.empty() ? nullptr : this->_findMap(this->_map);

				if (!map || *arg.spawnPointIndex >= map->startAreas.size())
					return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, packet.opcode, size);
			}

			std::string name = ProtoLobby::fixedString(packet.playerUpdate.data.name, sizeof(packet.playerUpdate.data.name));

			if (!name.empty())
				it->second.name = std::move(name);
			arg.control = true;
			it->second.arg = std::move(arg);
			return this->_broadcastPlayer(it->second.id);
		}
		case ProtoLobby::OPCODE_SETTING_CHANGE: {
			if (!this->_isAdmin(remote.id))
				return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			if (this->_gameRunning)
				return this->_error(remote, ProtoCommon::ERROR_GAME_ALREADY_STARTED, packet.opcode, size);

			std::string map = ProtoLobby::fixedString(packet.settingChange.map, sizeof(packet.settingChange.map));

			if (map.empty())
				return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, packet.opcode, size);

			auto serverMap = this->_assets.maps.find(map);

			if (serverMap == this->_assets.maps.end())
				return this->_error(remote, ProtoCommon::ERROR_ASSETS_MISMATCH, packet.opcode, size);
			for (uint8_t id : this->_order) {
				const auto &known = this->_players.at(id).maps;
				auto clientMap = known.find(map);

				if (clientMap == known.end() || clientMap->second != serverMap->second) {
					if (clientMap == known.end())
						printf("%s: Client id %i doesn't have map\n", map.c_str(), id);
					else
						printf("%s: Client id %i has different map checksum: %i vs %i\n", map.c_str(), id, clientMap->second, serverMap->second);
					return this->_error(remote, ProtoCommon::ERROR_ASSETS_MISMATCH, packet.opcode, size);
				}
			}
			this->_map = map;
			this->_settings = packet.settingChange.settings.get();

			ProtoLobby::PacketSettingChange echo(this->_map, this->_settings);

			return this->_broadcast(&echo, sizeof(echo));
		}
		case ProtoLobby::OPCODE_GAME_START:
			if (!packet.gameStart.isRequest(size))
				return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			if (!this->_isAdmin(remote.id))
				return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			if (this->_gameRunning)
				return this->_error(remote, ProtoCommon::ERROR_GAME_ALREADY_STARTED, packet.opcode, size);
			return this->_startGame(remote, size);
		case ProtoLobby::OPCODE_FORWARD: {
			if (!this->_players.contains(remote.id) || size < sizeof(ProtoLobby::PacketForward))
				return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, packet.opcode, size);

			uint8_t target = packet.forward.player;
			auto dest = this->_remotes.find(target);

			if (target == remote.id || !this->_players.contains(target) || dest == this->_remotes.end())
				return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, packet.opcode, size);
			packet.forward.player = remote.id;
			return this->_send(*dest->second, &packet, static_cast<uint32_t>(size));
		}
		case ProtoLobby::OPCODE_GAME_END: {
			if (!this->_gameRunning)
				return this->_error(remote, ProtoCommon::ERROR_GAME_NOT_STARTED, packet.opcode, size);

			auto it = this->_players.find(remote.id);

			if (it == this->_players.end() || !it->second.inGame)
				return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			it->second.gameEnded = true;
			return this->_unlockIfDone();
		}
		default:
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
		}
	}
}
