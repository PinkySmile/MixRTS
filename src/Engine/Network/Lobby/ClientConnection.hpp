//
// Created by PinkySmile on 20/08/2022.
//

#ifndef MIXRTS_LOBBY_CLIENT_CONNECTION_HPP
#define MIXRTS_LOBBY_CLIENT_CONNECTION_HPP


#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <SFML/Network/IpAddress.hpp>
#include "Assets.hpp"
#include "Connection.hpp"
#include "Network/Transport/ForwardTransport.hpp"
#include "Resources/MSVCMacros.hpp"
#include "Utils.hpp"

namespace Lobby {
	struct LobbyPlayer {
		uint8_t id = 0;
		std::string name;
		PlayerArg arg;
		bool admin = false;
	};

	struct UdpAnnouncement {
		uint32_t magic = 0;
		char ip[16] = {};
		uint16_t port = 0;
	};

	class MYDLL_API ClientConnection : public Connection {
	public:
		std::function<void ()> onJoined;
		std::function<void (const LobbyPlayer &)> onPlayerJoin;
		std::function<void (const LobbyPlayer &)> onPlayerUpdate;
		std::function<void (uint8_t)> onPlayerLeft;
		std::function<void ()> onSettingsChanged;
		std::function<void (const GameStartParams &, bool spectator)> onGameStart;

		void connect(sf::IpAddress address, unsigned short port, const std::string &name, const HSLColor &color);
		//! Replaces the checksums advertised in JOIN_REQUEST. Used when the local assets are not the ones to announce.
		void setAdvertisedChecksums(std::unordered_map<std::string, uint32_t> factions, std::unordered_map<std::string, uint32_t> maps);

		void updateSelf(const PlayerArg &arg);
		void changeSettings(const std::string &map, const LobbySettings &settings);
		void requestStart();
		void notifyGameEnd();
		void leave();

		//! Lobby ids in join order, which is the order of GameStartParams::players.
		[[nodiscard]] const std::vector<uint8_t> &playerOrder() const;
		//! Game packets sent on the returned transport are forwarded to `peerId`. Payloads the server relays back from that peer are queued on it.
		std::shared_ptr<ForwardTransport> openForward(uint8_t peerId);

		[[nodiscard]] bool hasJoined() const;
		[[nodiscard]] bool isAdmin() const;
		[[nodiscard]] bool spectating() const;
		[[nodiscard]] uint8_t myId() const;
		[[nodiscard]] const std::map<uint8_t, LobbyPlayer> &players() const;
		[[nodiscard]] GameStartArgs lobby() const;
		[[nodiscard]] const std::optional<GameStartParams> &startedGame() const;
		[[nodiscard]] const std::vector<UdpAnnouncement> &udpAnnouncements() const;

	protected:
		void _handlePacket(Remote &remote, ProtoLobby::Packet &packet, size_t size) override;

	private:
		std::string _name;
		HSLColor _color;
		std::optional<LobbyAssetChecksums> _advertised;
		bool _joinSent = false;
		bool _joined = false;
		bool _spectating = false;
		uint8_t _myId = 0;
		std::string _map;
		LobbySettings _settings{1.f, false, false};
		std::map<uint8_t, LobbyPlayer> _players;
		std::vector<uint8_t> _order;
		std::optional<GameStartParams> _startedGame;
		std::vector<UdpAnnouncement> _udpAnnouncements;
		std::map<uint8_t, std::shared_ptr<ForwardTransport>> _forwards;

		Remote &_remote();
		void _unexpected(Remote &remote, uint8_t opcode, size_t size);
		void _applyPlayer(const ProtoLobby::PackedPlayerLobby &data, uint8_t id, bool inserted);
		LobbyPlayer _playerFromLobby(const ProtoLobby::PackedPlayerLobby &data) const;
	};
}


#endif //MIXRTS_LOBBY_CLIENT_CONNECTION_HPP
