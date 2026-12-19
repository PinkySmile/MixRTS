//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_LOBBY_SERVER_CONNECTION_HPP
#define MIXRTS_LOBBY_SERVER_CONNECTION_HPP


#include <cstdint>
#include <map>
#include <utility>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <SFML/Network/IpAddress.hpp>
#include <SFML/Network/TcpListener.hpp>
#include "Assets.hpp"
#include "Connection.hpp"
#include "Network/Transport/UdpHub.hpp"
#include "Resources/MSVCMacros.hpp"
#include "Resources/SceneArgument.hpp"

struct MapInfo;

namespace Lobby {
	class MYDLL_API ServerConnection : public Connection {
	public:
		ServerConnection();
		void host(unsigned short port);
		void host(unsigned short tcpPort, unsigned short udpPort);
		[[nodiscard]] unsigned short getPort() const;
		[[nodiscard]] unsigned short getUdpPort() const;
		//! True once every joined player and spectator has left. The listen socket is still open until the owner drops it.
		[[nodiscard]] bool releaseWhenEmpty() const;
		//! True once the player who created this lobby has disconnected.
		[[nodiscard]] bool hostLeft() const;
		void update() override;

	protected:
		void _handlePacket(Remote &remote, ProtoCommon::PacketHello &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketJoinRequest &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketPlayerUpdate &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketSettingChange &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketGameStart &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketCandidates &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketForward &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketGameEnd &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::Packet &packet, size_t size) override;
		void _onRemoteRemoved(Remote &remote) override;

	private:
		struct PlayerRecord {
			uint8_t id = 0;
			std::string name;
			PlayerArg arg;
			bool admin = false;
			bool inGame = false;
			bool gameEnded = false;
			std::unordered_map<std::string, uint32_t> maps;
		};

		//! Listens with SO_REUSEADDR so the port can be bound again as soon as the previous lobby closes.
		class ListeningSocket : public sf::TcpListener {
		public:
			sf::Socket::Status listen(unsigned short port);
		};

		ListeningSocket _listener;
		uint8_t _nextId = 1;
		uint8_t _admin = 0;
		uint8_t _hostId = 0;
		bool _hostLeft = false;
		bool _listening = false;
		bool _occupied = false;
		bool _gameRunning = false;
		std::string _map;
		LobbySettings _settings;
		LobbyAssetChecksums _assets;
		struct SpectatorRecord {
			std::string name;
			HSLColor color;
			std::unordered_map<std::string, uint32_t> maps;
		};

		std::map<uint8_t, PlayerRecord> _players;
		std::vector<uint8_t> _order;
		std::map<uint8_t, SpectatorRecord> _spectators;
		GameStartParams _lastStart;
		uint32_t _gameId = 0;
		std::optional<uint8_t> _spectateSource;

		struct UdpPlayer {
			uint32_t magic = 0;
			bool hello = false;
			sf::IpAddress publicAddr = sf::IpAddress::Any;
			unsigned short publicPort = 0;
			bool hasLan = false;
			uint8_t lan[4] = {};
			unsigned short lanPort = 0;
			bool hasV6 = false;
			uint8_t v6[16] = {};
			unsigned short v6Port = 0;
		};

		Netplay::UdpHub _udp;
		std::map<uint8_t, UdpPlayer> _udpPlayers;
		std::map<std::pair<uint8_t, uint8_t>, uint32_t> _pairMagic;

		std::optional<uint8_t> _allocateId();
		uint32_t _newMagic();
		void _sendUdpOpen(Remote &remote);
		void _onUdp(const sf::IpAddress &from, unsigned short port, std::vector<char> bytes);
		void _refreshPairs(uint8_t id);
		std::vector<ProtoLobby::PackedEndpoint> _endpointsFor(uint8_t id) const;
		void _sendPeerCandidates(uint8_t to, uint8_t about);
		void _error(Remote &remote, unsigned code, uint8_t opcode, size_t size);
		void _fail(Remote &remote, unsigned code, uint8_t opcode, size_t size);
		void _broadcast(const void *data, size_t size, std::optional<uint8_t> except = {});
		void _broadcastPlayer(uint8_t id);
		bool _isAdmin(uint8_t id) const;
		const MapInfo *_findMap(const std::string &path) const;
		std::string _defaultFaction() const;
		bool _checksumsMatch(const ProtoLobby::PacketJoinRequest &packet, std::unordered_map<std::string, uint32_t> &clientMaps) const;
		void _sendJoinAccept(Remote &remote);
		void _admitPlayer(Remote &remote, const std::string &name, const HSLColor &color, std::unordered_map<std::string, uint32_t> maps);
		void _startGame(Remote &remote, size_t size);
		void _unlockIfDone();
		void _promoteAdmin();
		void _promoteSpectators();
		[[nodiscard]] std::optional<uint8_t> _pickSpectatorSource() const;
		void _sendSpectate(uint8_t spectatorId);
		void _updateSpectatorSource();
	};
}


#endif //MIXRTS_LOBBY_SERVER_CONNECTION_HPP
