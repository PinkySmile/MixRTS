//
// Created by PinkySmile on 20/08/2022.
//

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <array>
#include <mutex>
#include <thread>
#include "ClientConnection.hpp"
#include "version.h"
#include "Network/Exceptions.hpp"
#include "Network/Transport/TCPTransport.hpp"
#include "Network/Transport/UdpFrame.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"

namespace Lobby {
	struct ClientConnection::PendingConnect {
		std::mutex mutex;
		bool done = false;
		bool abandoned = false;
		std::unique_ptr<sf::TcpSocket> socket;
		std::string error;
	};

	ClientConnection::~ClientConnection()
	{
		this->_cancelPending();
	}

	void ClientConnection::_attach(const std::shared_ptr<ITransport> &transport)
	{
		auto &remote = *this->_remotes.emplace(0, std::make_unique<Remote>(*this, transport, 0)).first->second;

		this->_send<ProtoCommon::PacketHello>(remote, REAL_VERSION_STR, sf::IpAddress::Any, 0);
		remote.connectPhase = CONNECTION_STATE_CONNECTING;
	}

	void ClientConnection::_takePending()
	{
		if (!this->_pending)
			return;

		std::unique_ptr<sf::TcpSocket> socket;
		std::string error;
		{
			std::lock_guard<std::mutex> lock(this->_pending->mutex);

			if (!this->_pending->done)
				return;
			socket = std::move(this->_pending->socket);
			error = this->_pending->error;
		}
		this->_pending.reset();
		if (socket)
			this->_attach(std::make_shared<TCPTransport>(socket.release()));
		else if (this->onConnectFailed)
			this->onConnectFailed(error.empty() ? "Connection failed" : error);
	}

	void ClientConnection::_cancelPending()
	{
		if (!this->_pending)
			return;

		{
			std::lock_guard<std::mutex> lock(this->_pending->mutex);

			this->_pending->abandoned = true;
		}
		this->_pending.reset();
	}

	Connection::Remote &ClientConnection::_remote()
	{
		assert_exp(this->_remotes.size() == 1);
		return *this->_remotes.begin()->second;
	}

	void ClientConnection::connect(sf::IpAddress address, unsigned short port, const std::string &name, const HSLColor &color)
	{
		if (!this->_remotes.empty() || this->_pending)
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
		this->_startedGameId = 0;
		this->_spectateSource.reset();
		this->_forwards.clear();
		this->_links.clear();
		this->_linkMagic.clear();
		this->_hub.close();
		this->_host = address;
		this->_sessionMagic = 0;
		this->_serverUdp = 0;
		this->_udpOpen = false;
		this->_serverPunched = false;
		this->_hellos = 0;

#ifdef __EMSCRIPTEN__
		// The web build has no pthreads. A refused connect is reported from update(), same as the threaded path.
		try {
			this->_attach(std::make_shared<TCPTransport>(address, port));
		} catch (const NetworkException &error) {
			auto pending = std::make_shared<PendingConnect>();

			pending->done = true;
			pending->error = error.what();
			this->_pending = pending;
		}
#else
		auto pending = std::make_shared<PendingConnect>();

		this->_pending = pending;
		std::thread([pending, address, port] {
			auto socket = std::make_unique<sf::TcpSocket>();
			sf::Socket::Status status = socket->connect(address, port, sf::seconds(CONNECT_TIMEOUT));
			std::lock_guard<std::mutex> lock(pending->mutex);

			if (pending->abandoned)
				return;
			pending->done = true;
			if (status != sf::Socket::Status::Done)
				pending->error = "Connection to " + address.toString() + ":" + std::to_string(port) + " failed";
			else
				pending->socket = std::move(socket);
		}).detach();
#endif
	}

	void ClientConnection::setAdvertisedChecksums(std::unordered_map<std::string, uint32_t> factions, std::unordered_map<std::string, uint32_t> maps)
	{
		this->_advertised = LobbyAssetChecksums{std::move(factions), std::move(maps)};
	}

	bool ClientConnection::isConnecting() const
	{
		return this->_pending != nullptr;
	}

	bool ClientConnection::hasJoined() const
	{
		return this->_joined;
	}

	bool ClientConnection::wasDropped() const
	{
		return this->_joined && this->_remotes.empty() && !this->_pending;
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

	bool ClientConnection::hasIpv6() const
	{
		return this->_hub.hasV6();
	}

	void ClientConnection::update()
	{
		this->_takePending();
		Connection::update();
		if (!this->_hub.openV4())
			return;

		std::vector<Netplay::UdpHub::Datagram> datagrams;

		this->_hub.poll(datagrams);
		for (const Netplay::UdpHub::Datagram &datagram : datagrams)
			this->_onDatagram(datagram.from, datagram.port, datagram.bytes.data(), datagram.bytes.size());
		this->_punchServer();
		for (auto &[id, link] : this->_links)
			link->update();
	}

	void ClientConnection::_bindHub()
	{
		if (this->_hub.openV4())
			return;
		this->_hub.open(0, true);
	}

	static void packV4(uint8_t ip[4], const sf::IpAddress &address)
	{
		unsigned a = 0;
		unsigned b = 0;
		unsigned c = 0;
		unsigned d = 0;

		memset(ip, 0, 4);
		if (sscanf(address.toString().c_str(), "%u.%u.%u.%u", &a, &b, &c, &d) != 4)
			return;
		ip[0] = static_cast<uint8_t>(a);
		ip[1] = static_cast<uint8_t>(b);
		ip[2] = static_cast<uint8_t>(c);
		ip[3] = static_cast<uint8_t>(d);
	}

	void ClientConnection::_sendCandidates()
	{
		if (this->_remotes.empty() || !this->_hub.openV4())
			return;

		uint8_t v4[4] = {};
		uint16_t v4Port = 0;
		uint8_t v6[16] = {};
		uint16_t v6Port = 0;

		if (std::optional<sf::IpAddress> local = sf::IpAddress::getLocalAddress(sf::IpAddress::Type::IpV4)) {
			packV4(v4, *local);
			v4Port = this->_hub.v4Port();
		}
		if (this->_hub.hasV6()) {
			std::optional<sf::IpAddress> local = sf::IpAddress::getLocalAddress(sf::IpAddress::Type::IpV6);

			if (!local)
				local = sf::IpAddress::LocalHostV6;
			std::array<uint8_t, 16> bytes = local->toBytes();

			memcpy(v6, bytes.data(), sizeof(v6));
			v6Port = this->_hub.v6Port();
		}

		ProtoLobby::PacketCandidates candidates(v4, v4Port, v6, v6Port);

		this->_send(this->_remote(), &candidates, sizeof(candidates));
	}

	void ClientConnection::_punchServer()
	{
		if (!this->_udpOpen || this->_serverPunched || !this->_hub.openV4())
			return;
		if (this->_helloStart.getElapsedTime().asSeconds() >= 10)
			return;
		if (this->_hellos > 0 && this->_helloClock.getElapsedTime().asMilliseconds() < 200)
			return;

		std::vector<char> hello = Netplay::udpServerHello(this->_sessionMagic);

		this->_hub.send(this->_host, this->_serverUdp, hello.data(), hello.size());
		this->_hellos++;
		this->_helloClock.restart();
	}

	void ClientConnection::_attachRelay()
	{
		for (auto &[id, link] : this->_links) {
			uint8_t peerId = id;

			link->setPath(Netplay::PeerLink::Kind::UdpRelay, [this, peerId](const void *data, size_t size) {
				if (!this->_serverPunched)
					return;
				if (this->_remotes.empty())
					throw NetworkException("Lobby relay is closed");

				std::vector<char> relay = Netplay::udpRelay(this->_sessionMagic, peerId, data, size);

				this->_hub.send(this->_host, this->_serverUdp, relay.data(), relay.size());
			});
		}
	}

	std::shared_ptr<Netplay::PeerLink> ClientConnection::_ensureLink(uint8_t peerId)
	{
		auto existing = this->_links.find(peerId);

		if (existing != this->_links.end())
			return existing->second;

		auto link = std::make_shared<Netplay::PeerLink>(0);

		link->setPath(Netplay::PeerLink::Kind::TcpRelay, [this, peerId](const void *data, size_t size) {
			if (this->_remotes.empty())
				throw NetworkException("Lobby relay is closed");

			auto packet = ProtoLobby::PacketForward::create(peerId, data, size);

			this->_send(this->_remote(), packet.get(), static_cast<uint32_t>(sizeof(ProtoLobby::PacketForward) + size));
		});
		this->_links.emplace(peerId, link);
		if (this->_serverPunched)
			this->_attachRelay();
		return link;
	}

	std::shared_ptr<Netplay::PeerLink> ClientConnection::openPeerLink(uint8_t peerId)
	{
		assert_exp(this->_joined);
		assert_exp(peerId != this->_myId);
		assert_exp(this->_players.contains(peerId));
		return this->_ensureLink(peerId);
	}

	void ClientConnection::_onDatagram(const sf::IpAddress &from, unsigned short port, const char *data, size_t size)
	{
		Netplay::UdpView view = Netplay::udpParse(data, size);

		if (!view.ok)
			return;
		if (from == this->_host && port == this->_serverUdp) {
			if (view.kind == Netplay::UdpKind::ServerOlleh && view.magic == this->_sessionMagic) {
				this->_serverPunched = true;
				this->_attachRelay();
				return;
			}
			if (view.kind == Netplay::UdpKind::Relay) {
				auto link = this->_links.find(view.player);

				if (link == this->_links.end() || !view.inner)
					return;
				link->second->receiveFrame(Netplay::PeerLink::Kind::UdpRelay, view.inner, view.innerSize, nullptr, 0);
			}
			return;
		}

		auto magic = this->_linkMagic.find(view.magic);

		if (magic == this->_linkMagic.end())
			return;

		auto link = this->_links.find(magic->second);

		if (link == this->_links.end())
			return;
		link->second->receiveFrame(
			from.isV6() ? Netplay::PeerLink::Kind::P2P6 : Netplay::PeerLink::Kind::P2P4,
			data,
			size,
			&from,
			port
		);
	}

	void ClientConnection::updateSelf(const PlayerArg &arg)
	{
		this->updatePlayer(this->_myId, arg);
	}

	void ClientConnection::updatePlayer(uint8_t id, const PlayerArg &arg)
	{
		assert_exp(this->_joined);

		const LobbyPlayer &player = this->_players.at(id);

		this->_send<ProtoLobby::PacketPlayerUpdate>(this->_remote(), id, arg, player.name, id, player.admin);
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
		try {
			this->_send<ProtoLobby::PacketGameEnd>(this->_remote());
		} catch (const NetworkException &) {
		}
	}

	void ClientConnection::_onRemoteRemoved(Remote &remote)
	{
		for (auto &[id, link] : this->_links) {
			link->clearPath(Netplay::PeerLink::Kind::TcpRelay);
			link->clearPath(Netplay::PeerLink::Kind::UdpRelay);
		}
		Connection::_onRemoteRemoved(remote);
	}

	const std::vector<uint8_t> &ClientConnection::playerOrder() const
	{
		return this->_order;
	}

	uint32_t ClientConnection::startedGameId() const
	{
		return this->_startedGameId;
	}

	std::optional<uint8_t> ClientConnection::spectateSource() const
	{
		return this->_spectateSource;
	}

	Netplay::SpectatorFeed &ClientConnection::spectatorFeed()
	{
		return this->_feed;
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
		this->_cancelPending();
		if (this->_remotes.empty())
			return;

		Remote &remote = this->_remote();

		try {
			this->_send<ProtoCommon::PacketQuit>(remote);
		} catch (const NetworkException &) {
			// The socket is already dead. Leaving still drops the local session.
		}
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

	void ClientConnection::_handlePacket(Remote &remote, ProtoCommon::PacketOlleh &, size_t size)
	{
		if (this->_joinSent || remote.connectPhase != CONNECTION_STATE_CONNECTING)
			return this->_unexpected(remote, ProtoCommon::OPCODE_OLLEH, size);

		const LobbyAssetChecksums &assets = this->_advertised ? *this->_advertised : lobbyAssetChecksums();
		auto request = ProtoLobby::PacketJoinRequest::create(this->_name, this->_color, assets.factions, assets.maps);

		this->_joinSent = true;
		return this->_send(remote, request.get(), static_cast<uint32_t>(request->packetSize()));
	}

	void ClientConnection::_handlePacket(Remote &remote, ProtoLobby::PacketJoinAccept &accept, size_t size)
	{
		if (this->_joined)
			return this->_unexpected(remote, ProtoLobby::OPCODE_JOIN_ACCEPT, size);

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
			if (player.id != this->_myId)
				this->_ensureLink(player.id);
		}
		this->_joined = true;
		this->_spectating = false;
		remote.connectPhase = CONNECTION_STATE_CONNECTED;
		if (this->onJoined)
			this->onJoined();
	}

	void ClientConnection::_handlePacket(Remote &, ProtoLobby::PacketUDPOpen &packet, size_t)
	{
		this->_sessionMagic = packet.magic;
		this->_serverUdp = packet.port;
		this->_udpOpen = this->_serverUdp != 0;
		this->_serverPunched = false;
		this->_hellos = 0;
		this->_helloStart.restart();
		this->_helloClock.restart();
		this->_bindHub();
		this->_sendCandidates();
	}

	void ClientConnection::_handlePacket(Remote &remote, ProtoLobby::PacketPeerCandidates &packet, size_t size)
	{
		if (!packet.validSize(size))
			return this->_unexpected(remote, ProtoLobby::OPCODE_PEER_CANDIDATES, size);

		uint8_t peerId = packet.player;
		std::shared_ptr<Netplay::PeerLink> link = this->_ensureLink(peerId);
		std::vector<std::pair<sf::IpAddress, unsigned short>> v4;
		std::vector<std::pair<sf::IpAddress, unsigned short>> v6;

		for (auto it = this->_linkMagic.begin(); it != this->_linkMagic.end(); ) {
			if (it->second == peerId)
				it = this->_linkMagic.erase(it);
			else
				++it;
		}
		this->_linkMagic[packet.magic] = peerId;
		link->setMagic(packet.magic);
		for (uint8_t i = 0; i < packet.count; i++) {
			const ProtoLobby::PackedEndpoint &endpoint = packet.endpoints[i];

			if (endpoint.family == 4) {
				v4.emplace_back(sf::IpAddress(endpoint.ip[0], endpoint.ip[1], endpoint.ip[2], endpoint.ip[3]), endpoint.port);
			} else if (endpoint.family == 6) {
				std::array<uint8_t, 16> bytes{};

				memcpy(bytes.data(), endpoint.ip, bytes.size());
				v6.emplace_back(sf::IpAddress(bytes), endpoint.port);
			}
		}
		link->setDirect(
			[this](const sf::IpAddress &address, unsigned short port, const void *data, size_t bytes) {
				this->_hub.send(address, port, data, bytes);
			},
			Netplay::PeerLink::Kind::P2P4,
			std::move(v4)
		);
		link->setDirect(
			[this](const sf::IpAddress &address, unsigned short port, const void *data, size_t bytes) {
				this->_hub.send(address, port, data, bytes);
			},
			Netplay::PeerLink::Kind::P2P6,
			std::move(v6)
		);
	}

	void ClientConnection::_handlePacket(Remote &, ProtoLobby::PacketPlayerJoin &join, size_t)
	{
		if (this->_players.contains(join.player))
			return;
		LobbyPlayer player;

		player.id = join.player;
		player.name = ProtoLobby::fixedString(join.name, sizeof(join.name));
		player.arg.color = join.color.get();
		player.arg.control = player.id == this->_myId;
		this->_order.push_back(player.id);
		this->_players.emplace(player.id, player);
		if (player.id != this->_myId)
			this->_ensureLink(player.id);
		if (this->onPlayerJoin)
			this->onPlayerJoin(player);
	}

	void ClientConnection::_handlePacket(Remote &, ProtoLobby::PacketPlayerUpdate &packet, size_t)
	{
		bool inserted = !this->_players.contains(packet.player);

		this->_applyPlayer(packet.data, packet.player, inserted);
	}

	void ClientConnection::_handlePacket(Remote &, ProtoLobby::PacketPlayerLeft &packet, size_t)
	{
		uint8_t id = packet.player;
		auto order = std::find(this->_order.begin(), this->_order.end(), id);

		this->_players.erase(id);
		this->_links.erase(id);
		for (auto magic = this->_linkMagic.begin(); magic != this->_linkMagic.end(); ) {
			if (magic->second == id)
				magic = this->_linkMagic.erase(magic);
			else
				++magic;
		}
		if (order != this->_order.end())
			this->_order.erase(order);
		if (this->onPlayerLeft)
			this->onPlayerLeft(id);
	}

	void ClientConnection::_handlePacket(Remote &, ProtoLobby::PacketSettingChange &packet, size_t)
	{
		this->_map = ProtoLobby::fixedString(packet.map, sizeof(packet.map));
		this->_settings = packet.settings.get();
		if (this->onSettingsChanged)
			this->onSettingsChanged();
	}

	void ClientConnection::_handlePacket(Remote &remote, ProtoLobby::PacketForward &packet, size_t size)
	{
		if (size < sizeof(ProtoLobby::PacketForward))
			return this->_unexpected(remote, ProtoLobby::OPCODE_FORWARD, size);

		const char *payload = packet.data;
		size_t payloadSize = size - sizeof(ProtoLobby::PacketForward);
		auto link = this->_links.find(packet.player);
		auto it = this->_forwards.find(packet.player);

		if (link != this->_links.end())
			link->second->receiveFrame(Netplay::PeerLink::Kind::TcpRelay, payload, payloadSize, nullptr, 0);
		if (it != this->_forwards.end()) {
			it->second->queue.emplace_back(payload, payload + payloadSize);
			return;
		}
		if (link != this->_links.end())
			return;

		uint8_t spectatorId = packet.player;

		this->_feed.receive(spectatorId, payload, payloadSize, [this, spectatorId](const void *data, size_t replySize) {
			if (this->_remotes.empty())
				return;

			auto reply = ProtoLobby::PacketForward::create(spectatorId, data, replySize);

			this->_send(this->_remote(), reply.get(), static_cast<uint32_t>(sizeof(ProtoLobby::PacketForward) + replySize));
		});
	}

	void ClientConnection::_handlePacket(Remote &remote, ProtoLobby::PacketGameStart &start, size_t size)
	{
		if (start.isRequest(size))
			return this->_unexpected(remote, ProtoLobby::OPCODE_GAME_START, size);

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
		this->_startedGameId = start.gameId;
		this->_spectating = start.spectator;
		remote.connectPhase = CONNECTION_STATE_CONNECTED;
		if (this->onGameStart)
			this->onGameStart(params, start.spectator);
	}

	void ClientConnection::_handlePacket(Remote &, ProtoLobby::PacketSpectate &packet, size_t)
	{
		this->_spectateSource = packet.source;
		this->_startedGameId = packet.gameId;
	}

	void ClientConnection::_handlePacket(Remote &remote, ProtoLobby::Packet &packet, size_t size)
	{
		switch (static_cast<int>(packet.opcode)) {
		case ProtoCommon::OPCODE_HELLO:
			return this->_unexpected(remote, packet.opcode, size);
		case ProtoCommon::OPCODE_OLLEH:
			return this->_handlePacket(remote, packet.common.olleh, size);
		case ProtoLobby::OPCODE_JOIN_ACCEPT:
			return this->_handlePacket(remote, packet.joinAccept, size);
		case ProtoLobby::OPCODE_UDP_OPEN:
			return this->_handlePacket(remote, packet.udpOpen, size);
		case ProtoLobby::OPCODE_PEER_CANDIDATES:
			return this->_handlePacket(remote, packet.peerCandidates, size);
		case ProtoLobby::OPCODE_PLAYER_JOIN:
			return this->_handlePacket(remote, packet.playerJoin, size);
		case ProtoLobby::OPCODE_PLAYER_UPDATE:
			return this->_handlePacket(remote, packet.playerUpdate, size);
		case ProtoLobby::OPCODE_PLAYER_LEFT:
			return this->_handlePacket(remote, packet.playerLeft, size);
		case ProtoLobby::OPCODE_SETTING_CHANGE:
			return this->_handlePacket(remote, packet.settingChange, size);
		case ProtoLobby::OPCODE_FORWARD:
			return this->_handlePacket(remote, packet.forward, size);
		case ProtoLobby::OPCODE_GAME_START:
			return this->_handlePacket(remote, packet.gameStart, size);
		case ProtoLobby::OPCODE_SPECTATE:
			return this->_handlePacket(remote, packet.spectate, size);
		default:
			return this->_unexpected(remote, packet.opcode, size);
		}
	}
}
