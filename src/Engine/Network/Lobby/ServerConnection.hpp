//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_LOBBY_SERVER_CONNECTION_HPP
#define MIXRTS_LOBBY_SERVER_CONNECTION_HPP


#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <SFML/Network/TcpListener.hpp>
#include "Assets.hpp"
#include "Connection.hpp"
#include "Resources/MSVCMacros.hpp"
#include "Resources/SceneArgument.hpp"

struct MapInfo;

namespace Lobby {
	class MYDLL_API ServerConnection : public Connection {
	public:
		void host(unsigned short port);
		[[nodiscard]] unsigned short getPort() const;
		void update() override;

	protected:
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

		sf::TcpListener _listener;
		uint8_t _nextId = 1;
		uint8_t _admin = 0;
		bool _listening = false;
		bool _gameRunning = false;
		std::string _map;
		LobbySettings _settings{1.f, false, false};
		LobbyAssetChecksums _assets;
		std::map<uint8_t, PlayerRecord> _players;
		std::vector<uint8_t> _order;
		std::unordered_set<uint8_t> _spectators;
		GameStartParams _lastStart;

		std::optional<uint8_t> _allocateId();
		void _error(Remote &remote, unsigned code, uint8_t opcode, size_t size);
		void _fail(Remote &remote, unsigned code, uint8_t opcode, size_t size);
		void _broadcast(const void *data, size_t size, std::optional<uint8_t> except = {});
		void _broadcastPlayer(uint8_t id);
		bool _isAdmin(uint8_t id) const;
		const MapInfo *_findMap(const std::string &path) const;
		std::string _defaultFaction() const;
		bool _checksumsMatch(const ProtoLobby::PacketJoinRequest &packet, std::unordered_map<std::string, uint32_t> &clientMaps) const;
		void _sendJoinAccept(Remote &remote);
		void _startGame(Remote &remote, size_t size);
		void _unlockIfDone();
		void _promoteAdmin();
	};
}


#endif //MIXRTS_LOBBY_SERVER_CONNECTION_HPP
