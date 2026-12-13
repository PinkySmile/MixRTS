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
#include <SFML/System/Clock.hpp>
#include "Assets.hpp"
#include "Connection.hpp"
#include "Network/Spectator/SpectatorFeed.hpp"
#include "Network/Transport/ForwardTransport.hpp"
#include "Network/Transport/PeerLink.hpp"
#include "Network/Transport/UdpHub.hpp"
#include "Resources/MSVCMacros.hpp"
#include "Utils.hpp"

namespace Lobby {
	struct LobbyPlayer {
		uint8_t id = 0;
		std::string name;
		PlayerArg arg;
		bool admin = false;
	};

	class MYDLL_API ClientConnection : public Connection {
	public:
		std::function<void ()> onJoined;
		std::function<void (const LobbyPlayer &)> onPlayerJoin;
		std::function<void (const LobbyPlayer &)> onPlayerUpdate;
		std::function<void (uint8_t)> onPlayerLeft;
		std::function<void ()> onSettingsChanged;
		std::function<void (const GameStartParams &, bool spectator)> onGameStart;
		//! TCP connect failed or was refused. The attempt is finished and hasJoined() stays false.
		std::function<void (const std::string &)> onConnectFailed;

		~ClientConnection() override;

		void connect(sf::IpAddress address, unsigned short port, const std::string &name, const HSLColor &color);
		void update() override;
		//! Replaces the checksums advertised in JOIN_REQUEST. Used when the local assets are not the ones to announce.
		void setAdvertisedChecksums(std::unordered_map<std::string, uint32_t> factions, std::unordered_map<std::string, uint32_t> maps);

		void updateSelf(const PlayerArg &arg);
		//! Sends a PLAYER_UPDATE for `id`. The server applies it to that player only when this client is the admin; otherwise the id is ignored.
		void updatePlayer(uint8_t id, const PlayerArg &arg);
		void changeSettings(const std::string &map, const LobbySettings &settings);
		void requestStart();
		void notifyGameEnd();
		void leave();

		//! Lobby ids in join order, which is the order of GameStartParams::players.
		[[nodiscard]] const std::vector<uint8_t> &playerOrder() const;
		//! Game packets sent on the returned transport are forwarded to `peerId`. Payloads the server relays back from that peer are queued on it.
		std::shared_ptr<ForwardTransport> openForward(uint8_t peerId);
		//! The link is created as soon as the peer is known, so probing starts before the match.
		std::shared_ptr<Netplay::PeerLink> openPeerLink(uint8_t peerId);

		[[nodiscard]] bool isConnecting() const;
		[[nodiscard]] bool hasJoined() const;
		//! Joined, then the lobby connection died. The match can keep running on a direct path.
		[[nodiscard]] bool wasDropped() const;
		[[nodiscard]] bool isAdmin() const;
		[[nodiscard]] bool spectating() const;
		[[nodiscard]] uint8_t myId() const;
		[[nodiscard]] const std::map<uint8_t, LobbyPlayer> &players() const;
		[[nodiscard]] GameStartArgs lobby() const;
		[[nodiscard]] const std::optional<GameStartParams> &startedGame() const;
		[[nodiscard]] uint32_t startedGameId() const;
		[[nodiscard]] std::optional<uint8_t> spectateSource() const;
		Netplay::SpectatorFeed &spectatorFeed();
		[[nodiscard]] bool hasIpv6() const;

	protected:
		void _handlePacket(Remote &remote, ProtoCommon::PacketOlleh &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketJoinAccept &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketUDPOpen &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketPeerCandidates &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketPlayerJoin &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketPlayerUpdate &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketPlayerLeft &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketSettingChange &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketForward &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketGameStart &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::PacketSpectate &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoLobby::Packet &packet, size_t size) override;
		void _onRemoteRemoved(Remote &remote) override;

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
		uint32_t _startedGameId = 0;
		std::optional<uint8_t> _spectateSource;
		Netplay::SpectatorFeed _feed;
		std::map<uint8_t, std::shared_ptr<ForwardTransport>> _forwards;
		std::map<uint8_t, std::shared_ptr<Netplay::PeerLink>> _links;
		std::map<uint32_t, uint8_t> _linkMagic;
		Netplay::UdpHub _hub;
		sf::IpAddress _host = sf::IpAddress::Any;
		uint32_t _sessionMagic = 0;
		unsigned short _serverUdp = 0;
		bool _udpOpen = false;
		bool _serverPunched = false;
		int _hellos = 0;
		sf::Clock _helloClock;
		sf::Clock _helloStart;

		std::shared_ptr<Netplay::PeerLink> _ensureLink(uint8_t peerId);
		void _bindHub();
		void _sendCandidates();
		void _punchServer();
		void _attachRelay();
		void _onDatagram(const sf::IpAddress &from, unsigned short port, const char *data, size_t size);

		struct PendingConnect;

		std::shared_ptr<PendingConnect> _pending;

		Remote &_remote();
		void _attach(const std::shared_ptr<ITransport> &transport);
		void _takePending();
		void _cancelPending();
		void _unexpected(Remote &remote, uint8_t opcode, size_t size);
		void _applyPlayer(const ProtoLobby::PackedPlayerLobby &data, uint8_t id, bool inserted);
		LobbyPlayer _playerFromLobby(const ProtoLobby::PackedPlayerLobby &data) const;
	};
}


#endif //MIXRTS_LOBBY_CLIENT_CONNECTION_HPP
