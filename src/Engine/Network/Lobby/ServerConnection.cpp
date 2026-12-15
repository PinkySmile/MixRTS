//
// Created by PinkySmile on 29/11/2026.
//

#include <algorithm>
#include <cstring>
#include <utility>
#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#include "ServerConnection.hpp"
#include "version.h"
#include "Data/Map.hpp"
#include "Data/Spawns.hpp"
#include <cstdio>
#include "Network/Exceptions.hpp"
#include "Network/Transport/TCPTransport.hpp"
#include "Network/Transport/UdpFrame.hpp"
#include "Resources/Game.hpp"

namespace Lobby {
	sf::Socket::Status ServerConnection::ListeningSocket::listen(unsigned short port)
	{
#ifdef _WIN32
		return sf::TcpListener::listen(port);
#else
		this->close();
		this->create(sf::IpAddress::Type::IpV4);

		int reuse = 1;

		if (setsockopt(this->getNativeHandle(), SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == -1)
			return sf::Socket::Status::Error;

		sockaddr_in address{};

		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_ANY);
		address.sin_port = htons(port);
		if (::bind(this->getNativeHandle(), reinterpret_cast<sockaddr *>(&address), sizeof(address)) == -1)
			return sf::Socket::Status::Error;
		if (::listen(this->getNativeHandle(), SOMAXCONN) == -1)
			return sf::Socket::Status::Error;
		return sf::Socket::Status::Done;
#endif
	}

	ServerConnection::ServerConnection() :
		_settings(game->lobbySettings.settings)
	{
	}

	void ServerConnection::host(unsigned short port)
	{
		this->host(port, port);
	}

	void ServerConnection::host(unsigned short tcpPort, unsigned short udpPort)
	{
		sf::Socket::Status status = this->_listener.listen(tcpPort);

		if (status != sf::Socket::Status::Done)
			throw NetworkException("Failed to listen on port " + std::to_string(tcpPort));
		if (!this->_udp.open(udpPort, false))
			throw NetworkException("Failed to listen on UDP port " + std::to_string(udpPort));
		this->_listener.setBlocking(false);
		this->_listening = true;
		this->_assets = lobbyAssetChecksums();
	}

	unsigned short ServerConnection::getPort() const
	{
		return this->_listener.getLocalPort();
	}

	unsigned short ServerConnection::getUdpPort() const
	{
		return this->_udp.v4Port();
	}

	bool ServerConnection::releaseWhenEmpty() const
	{
		return this->_occupied && this->_players.empty() && this->_spectators.empty();
	}

	bool ServerConnection::hostLeft() const
	{
		return this->_hostLeft;
	}

	uint32_t ServerConnection::_newMagic()
	{
		while (true) {
			auto magic = static_cast<uint32_t>(game->random());

			if (magic == 0)
				continue;

			bool used = false;

			for (const auto &player : this->_udpPlayers)
				used = used || player.second.magic == magic;
			for (const auto &pair : this->_pairMagic)
				used = used || pair.second == magic;
			if (!used)
				return magic;
		}
	}

	static void packV4(uint8_t ip[16], const sf::IpAddress &address)
	{
		unsigned a = 0;
		unsigned b = 0;
		unsigned c = 0;
		unsigned d = 0;

		memset(ip, 0, 16);
		if (sscanf(address.toString().c_str(), "%u.%u.%u.%u", &a, &b, &c, &d) != 4)
			return;
		ip[0] = static_cast<uint8_t>(a);
		ip[1] = static_cast<uint8_t>(b);
		ip[2] = static_cast<uint8_t>(c);
		ip[3] = static_cast<uint8_t>(d);
	}

	void ServerConnection::_sendUdpOpen(Remote &remote)
	{
		UdpPlayer info;

		info.magic = this->_newMagic();
		this->_udpPlayers[remote.id] = info;
		this->_send<ProtoLobby::PacketUDPOpen>(remote, info.magic, this->_udp.v4Port());
	}

	std::vector<ProtoLobby::PackedEndpoint> ServerConnection::_endpointsFor(uint8_t id) const
	{
		std::vector<ProtoLobby::PackedEndpoint> endpoints;
		auto it = this->_udpPlayers.find(id);

		if (it == this->_udpPlayers.end())
			return endpoints;

		const UdpPlayer &player = it->second;

		if (player.hello) {
			ProtoLobby::PackedEndpoint endpoint{};

			endpoint.family = 4;
			packV4(endpoint.ip, player.publicAddr);
			endpoint.port = player.publicPort;
			endpoints.push_back(endpoint);
		}
		if (player.hasLan && player.lanPort) {
			ProtoLobby::PackedEndpoint endpoint{};

			endpoint.family = 4;
			memcpy(endpoint.ip, player.lan, 4);
			endpoint.port = player.lanPort;
			endpoints.push_back(endpoint);
		}
		if (player.hasV6 && player.v6Port) {
			ProtoLobby::PackedEndpoint endpoint{};

			endpoint.family = 6;
			memcpy(endpoint.ip, player.v6, sizeof(player.v6));
			endpoint.port = player.v6Port;
			endpoints.push_back(endpoint);
		}
		return endpoints;
	}

	void ServerConnection::_sendPeerCandidates(uint8_t to, uint8_t about)
	{
		auto dest = this->_remotes.find(to);
		auto key = std::minmax(to, about);
		auto magic = this->_pairMagic.find({key.first, key.second});

		if (dest == this->_remotes.end() || magic == this->_pairMagic.end() || dest->second->connectPhase != CONNECTION_STATE_CONNECTED)
			return;

		std::vector<char> packet = ProtoLobby::PacketPeerCandidates::create(about, magic->second, this->_endpointsFor(about));

		this->_send(*dest->second, packet.data(), static_cast<uint32_t>(packet.size()));
	}

	void ServerConnection::_refreshPairs(uint8_t id)
	{
		if (!this->_players.contains(id))
			return;
		for (uint8_t other : this->_order) {
			std::pair<uint8_t, uint8_t> key;

			if (other == id)
				continue;
			key = std::minmax(id, other);
			if (!this->_pairMagic.contains(key))
				this->_pairMagic[key] = this->_newMagic();
			this->_sendPeerCandidates(id, other);
			this->_sendPeerCandidates(other, id);
		}
	}

	void ServerConnection::_onUdp(const sf::IpAddress &from, unsigned short port, std::vector<char> bytes)
	{
		Netplay::UdpView view = Netplay::udpParse(bytes.data(), bytes.size());

		if (!view.ok)
			return;
		if (view.kind == Netplay::UdpKind::ServerHello) {
			for (auto &[id, player] : this->_udpPlayers) {
				if (player.magic != view.magic)
					continue;
				player.hello = true;
				player.publicAddr = from;
				player.publicPort = port;

				auto reply = Netplay::udpServerOlleh(view.magic);

				this->_udp.send(from, port, reply.data(), reply.size());
				this->_refreshPairs(id);
				return;
			}
			return;
		}
		if (view.kind != Netplay::UdpKind::Relay || bytes.size() < 6)
			return;

		uint8_t sender = 0;
		bool known = false;

		for (const auto &[id, player] : this->_udpPlayers) {
			if (!player.hello || player.magic != view.magic || player.publicPort != port || player.publicAddr != from)
				continue;
			sender = id;
			known = true;
			break;
		}
		if (!known || !this->_players.contains(sender))
			return;

		uint8_t target = view.player;
		auto dest = this->_udpPlayers.find(target);

		if (target == sender || !this->_players.contains(target) || dest == this->_udpPlayers.end() || !dest->second.hello)
			return;
		bytes[5] = static_cast<char>(sender);
		this->_udp.send(dest->second.publicAddr, dest->second.publicPort, bytes.data(), bytes.size());
	}

	void ServerConnection::update()
	{
		if (this->_udp.openV4()) {
			std::vector<Netplay::UdpHub::Datagram> datagrams;

			this->_udp.poll(datagrams);
			for (Netplay::UdpHub::Datagram &datagram : datagrams)
				this->_onUdp(datagram.from, datagram.port, std::move(datagram.bytes));
		}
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
			printf("Check faction %i (%s): %08X", i, name.c_str(), packet.factions()[i].crc);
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

	void ServerConnection::_admitPlayer(Remote &remote, const std::string &name, const HSLColor &color, std::unordered_map<std::string, uint32_t> maps)
	{
		PlayerRecord record;

		record.id = remote.id;
		record.name = name;
		record.arg.faction = this->_defaultFaction();
		record.arg.color = color;
		record.arg.team = static_cast<char>(this->_order.size());
		record.arg.control = true;
		this->_occupied = true;
		record.admin = this->_order.empty();
		record.maps = std::move(maps);
		if (record.admin)
			this->_admin = record.id;
		if (this->_hostId == 0)
			this->_hostId = record.id;
		this->_order.push_back(record.id);
		this->_players.emplace(record.id, record);
		remote.connectPhase = CONNECTION_STATE_CONNECTED;
		this->_sendJoinAccept(remote);
		this->_sendUdpOpen(remote);
		this->_refreshPairs(record.id);

		ProtoLobby::PacketPlayerJoin joined(record.id, record.name, record.arg.color);

		this->_broadcast(&joined, sizeof(joined), record.id);
		this->_broadcastPlayer(record.id);
	}

	std::optional<uint8_t> ServerConnection::_pickSpectatorSource() const
	{
		for (uint8_t id : this->_order) {
			const PlayerRecord &player = this->_players.at(id);

			if (player.inGame && !player.gameEnded)
				return id;
		}
		return std::nullopt;
	}

	void ServerConnection::_sendSpectate(uint8_t spectatorId)
	{
		std::optional<uint8_t> source = this->_pickSpectatorSource();

		if (!source)
			return;
		this->_spectateSource = source;

		ProtoLobby::PacketSpectate packet(this->_gameId, *source);
		auto remote = this->_remotes.find(spectatorId);

		if (remote == this->_remotes.end())
			return;
		this->_send(*remote->second, &packet, sizeof(packet));
	}

	void ServerConnection::_updateSpectatorSource()
	{
		std::optional<uint8_t> source = this->_pickSpectatorSource();

		if (!source || source == this->_spectateSource)
			return;
		this->_spectateSource = source;

		ProtoLobby::PacketSpectate packet(this->_gameId, *source);

		for (const auto &[id, spectator] : this->_spectators) {
			(void)spectator;

			auto remote = this->_remotes.find(id);

			if (remote == this->_remotes.end())
				continue;
			this->_send(*remote->second, &packet, sizeof(packet));
		}
	}

	void ServerConnection::_promoteSpectators()
	{
		std::map<uint8_t, SpectatorRecord> spectators = std::move(this->_spectators);

		this->_spectators.clear();
		for (auto &[id, spectator] : spectators) {
			auto remote = this->_remotes.find(id);

			if (remote == this->_remotes.end())
				continue;
			this->_admitPlayer(*remote->second, spectator.name, spectator.color, std::move(spectator.maps));
		}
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
		this->_gameId++;
		this->_spectateSource.reset();

		std::shared_ptr<ProtoLobby::PacketGameStart> packet = ProtoLobby::PacketGameStart::create(params, false, this->_gameId);

		this->_broadcast(packet.get(), packet->packetSize());
	}

	void ServerConnection::_unlockIfDone()
	{
		if (!this->_gameRunning)
			return;
		for (uint8_t id : this->_order) {
			const PlayerRecord &player = this->_players.at(id);

			if (player.inGame && !player.gameEnded) {
				this->_updateSpectatorSource();
				return;
			}
		}
		this->_gameRunning = false;
		this->_spectateSource.reset();
		this->_promoteSpectators();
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
		auto order = std::ranges::find(this->_order, id);

		if (order != this->_order.end())
			this->_order.erase(order);
		this->_players.erase(it);
		this->_udpPlayers.erase(id);
		for (auto pair = this->_pairMagic.begin(); pair != this->_pairMagic.end(); ) {
			if (pair->first.first == id || pair->first.second == id)
				pair = this->_pairMagic.erase(pair);
			else
				++pair;
		}

		ProtoLobby::PacketPlayerLeft left(id);

		if (id == this->_hostId)
			this->_hostLeft = true;
		this->_broadcast(&left, sizeof(left), id);
		if (wasAdmin)
			this->_promoteAdmin();
		this->_unlockIfDone();
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoCommon::PacketHello &packet, size_t size)
	{
		if (remote.connectPhase != CONNECTION_STATE_NOT_INITIALIZED)
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, ProtoCommon::OPCODE_HELLO, size);
		if (packet.getMagic() != ProtoCommon::PacketHello::computeMagic(REAL_VERSION_STR))
			return this->_fail(remote, ProtoCommon::ERROR_VERSION_MISMATCH, ProtoCommon::OPCODE_HELLO, size);
		remote.connectPhase = CONNECTION_STATE_CONNECTING;
		this->_send<ProtoCommon::PacketOlleh>(remote);
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::PacketJoinRequest &packet, size_t size)
	{
		if (remote.connectPhase != CONNECTION_STATE_CONNECTING || this->_players.contains(remote.id) || this->_spectators.contains(remote.id))
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, ProtoLobby::OPCODE_JOIN_REQUEST, size);

		std::string name = ProtoLobby::fixedString(packet.name, sizeof(packet.name));

		if (name.empty())
			return this->_fail(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_JOIN_REQUEST, size);
		printf("New player joined: %i %s\n", remote.id, name.c_str());

		std::unordered_map<std::string, uint32_t> maps;

		if (!this->_checksumsMatch(packet, maps))
			return this->_fail(remote, ProtoCommon::ERROR_ASSETS_MISMATCH, ProtoLobby::OPCODE_JOIN_REQUEST, size);
		if (this->_gameRunning) {
			std::shared_ptr<ProtoLobby::PacketGameStart> start = ProtoLobby::PacketGameStart::create(this->_lastStart, true, this->_gameId);
			SpectatorRecord spectator;

			spectator.name = name;
			spectator.color = packet.color.get();
			spectator.maps = std::move(maps);
			remote.connectPhase = CONNECTION_STATE_CONNECTED;
			this->_occupied = true;
			this->_spectators.emplace(remote.id, std::move(spectator));
			this->_send(remote, start.get(), static_cast<uint32_t>(start->packetSize()));
			return this->_sendSpectate(remote.id);
		}
		return this->_admitPlayer(remote, name, packet.color.get(), std::move(maps));
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::PacketPlayerUpdate &packet, size_t size)
	{
		if (!this->_players.contains(remote.id))
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, ProtoLobby::OPCODE_PLAYER_UPDATE, size);
		if (this->_gameRunning)
			return this->_error(remote, ProtoCommon::ERROR_GAME_ALREADY_STARTED, ProtoLobby::OPCODE_PLAYER_UPDATE, size);

		// A client updates itself. The admin may name another joined player in the id field.
		uint8_t target = remote.id;

		if (this->_isAdmin(remote.id) && this->_players.contains(packet.player))
			target = packet.player;

		auto it = this->_players.find(target);
		PlayerArg arg = packet.data.get();

		if (!this->_assets.factions.contains(arg.faction))
			return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_PLAYER_UPDATE, size);
		if (arg.spawnPointIndex) {
			const MapInfo *map = this->_map.empty() ? nullptr : this->_findMap(this->_map);

			if (!map || *arg.spawnPointIndex >= map->startAreas.size())
				return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_PLAYER_UPDATE, size);
		}

		std::string name = ProtoLobby::fixedString(packet.data.name, sizeof(packet.data.name));

		if (target == remote.id && !name.empty())
			it->second.name = std::move(name);
		arg.control = true;
		it->second.arg = std::move(arg);
		printf("%s (%i) changed to %s (%d,%d,%d) %i\n", it->second.name.c_str(), it->first, it->second.arg.faction.c_str(), it->second.arg.color.h, it->second.arg.color.s, it->second.arg.color.l, it->second.arg.team);
		return this->_broadcastPlayer(it->second.id);
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::PacketSettingChange &packet, size_t size)
	{
		if (!this->_isAdmin(remote.id))
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, ProtoLobby::OPCODE_SETTING_CHANGE, size);
		if (this->_gameRunning)
			return this->_error(remote, ProtoCommon::ERROR_GAME_ALREADY_STARTED, ProtoLobby::OPCODE_SETTING_CHANGE, size);

		std::string map = ProtoLobby::fixedString(packet.map, sizeof(packet.map));

		if (map.empty())
			return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_SETTING_CHANGE, size);

		auto serverMap = this->_assets.maps.find(map);

		if (serverMap == this->_assets.maps.end())
			return this->_error(remote, ProtoCommon::ERROR_ASSETS_MISMATCH, ProtoLobby::OPCODE_SETTING_CHANGE, size);
		for (uint8_t id : this->_order) {
			const auto &known = this->_players.at(id).maps;
			auto clientMap = known.find(map);

			if (clientMap == known.end() || clientMap->second != serverMap->second) {
				if (clientMap == known.end())
					printf("%s: Client id %i doesn't have map\n", map.c_str(), id);
				else
					printf("%s: Client id %i has different map checksum: %i vs %i\n", map.c_str(), id, clientMap->second, serverMap->second);
				return this->_error(remote, ProtoCommon::ERROR_ASSETS_MISMATCH, ProtoLobby::OPCODE_SETTING_CHANGE, size);
			}
		}
		this->_map = map;
		this->_settings = packet.settings.get();

		ProtoLobby::PacketSettingChange echo(this->_map, this->_settings);

		this->_broadcast(&echo, sizeof(echo));
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::PacketGameStart &packet, size_t size)
	{
		if (!packet.isRequest(size))
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, ProtoLobby::OPCODE_GAME_START, size);
		if (!this->_isAdmin(remote.id))
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, ProtoLobby::OPCODE_GAME_START, size);
		if (this->_gameRunning)
			return this->_error(remote, ProtoCommon::ERROR_GAME_ALREADY_STARTED, ProtoLobby::OPCODE_GAME_START, size);
		return this->_startGame(remote, size);
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::PacketCandidates &packet, size_t size)
	{
		auto it = this->_udpPlayers.find(remote.id);

		if (it == this->_udpPlayers.end() || !this->_players.contains(remote.id))
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, ProtoLobby::OPCODE_CANDIDATES, size);
		it->second.hasLan = packet.v4Port != 0;
		it->second.lanPort = packet.v4Port;
		memcpy(it->second.lan, packet.v4, sizeof(it->second.lan));
		it->second.hasV6 = packet.v6Port != 0;
		it->second.v6Port = packet.v6Port;
		memcpy(it->second.v6, packet.v6, sizeof(it->second.v6));
		return this->_refreshPairs(remote.id);
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::PacketForward &packet, size_t size)
	{
		if (size < sizeof(ProtoLobby::PacketForward))
			return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_FORWARD, size);

		uint8_t target = packet.player;
		auto dest = this->_remotes.find(target);
		bool senderPlayer = this->_players.contains(remote.id);
		bool targetPlayer = this->_players.contains(target);
		bool senderSpectator = this->_spectators.contains(remote.id);
		bool targetSpectator = this->_spectators.contains(target);
		bool targetInMatch = targetPlayer && this->_players.at(target).inGame;
		bool players = senderPlayer && targetPlayer;
		bool spectatorToPlayer = senderSpectator && targetInMatch;
		bool playerToSpectator = senderPlayer && targetSpectator;

		if (target == remote.id || dest == this->_remotes.end() || (!players && !spectatorToPlayer && !playerToSpectator))
			return this->_error(remote, ProtoCommon::ERROR_INVALID_DATA, ProtoLobby::OPCODE_FORWARD, size);
		packet.player = remote.id;
		return this->_send(*dest->second, &packet, static_cast<uint32_t>(size));
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::PacketGameEnd &, size_t size)
	{
		if (!this->_gameRunning)
			return this->_error(remote, ProtoCommon::ERROR_GAME_NOT_STARTED, ProtoLobby::OPCODE_GAME_END, size);

		auto it = this->_players.find(remote.id);

		if (it == this->_players.end() || !it->second.inGame)
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, ProtoLobby::OPCODE_GAME_END, size);
		it->second.gameEnded = true;
		return this->_unlockIfDone();
	}

	void ServerConnection::_handlePacket(Remote &remote, ProtoLobby::Packet &packet, size_t size)
	{
		switch (static_cast<int>(packet.opcode)) {
		case ProtoCommon::OPCODE_HELLO:
			return this->_handlePacket(remote, packet.common.hello, size);
		case ProtoLobby::OPCODE_JOIN_REQUEST:
			return this->_handlePacket(remote, packet.joinRequest, size);
		case ProtoLobby::OPCODE_PLAYER_UPDATE:
			return this->_handlePacket(remote, packet.playerUpdate, size);
		case ProtoLobby::OPCODE_SETTING_CHANGE:
			return this->_handlePacket(remote, packet.settingChange, size);
		case ProtoLobby::OPCODE_GAME_START:
			return this->_handlePacket(remote, packet.gameStart, size);
		case ProtoLobby::OPCODE_CANDIDATES:
			return this->_handlePacket(remote, packet.candidates, size);
		case ProtoLobby::OPCODE_FORWARD:
			return this->_handlePacket(remote, packet.forward, size);
		case ProtoLobby::OPCODE_GAME_END:
			return this->_handlePacket(remote, packet.gameEnd, size);
		default:
			return this->_error(remote, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
		}
	}
}
