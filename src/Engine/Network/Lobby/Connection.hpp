//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_LOBBY_CONNECTION_HPP
#define MIXRTS_LOBBY_CONNECTION_HPP


#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <unordered_map>
#include <vector>
#include <SFML/System/Clock.hpp>
#include "ILobbyConnection.hpp"
#include "Packet.hpp"
#include "Network/Transport/ITransport.hpp"
#include "Resources/MSVCMacros.hpp"

#ifndef CONNECT_TIMEOUT
//! Seconds without a packet before a peer is dropped.
#define CONNECT_TIMEOUT 10
#endif

namespace Lobby {
	class MYDLL_API Connection : public ILobbyConnection {
	public:
		enum ConnectionState {
			CONNECTION_STATE_DISCONNECTED = -1,
			CONNECTION_STATE_NOT_INITIALIZED,
			CONNECTION_STATE_CONNECTING,
			CONNECTION_STATE_CONNECTED
		};

		class Remote {
		private:
			struct Ping {
				unsigned sequence = 0;
				sf::Clock clock;
			};

			Connection *_base;
			ProtoCommon::PacketPing _ping{0};
			sf::Clock _lastPingSent;

		public:
			uint8_t id;
			std::shared_ptr<ITransport> transport;
			volatile ConnectionState connectPhase = CONNECTION_STATE_NOT_INITIALIZED;
			std::list<Ping> pingsSent;
			unsigned pingTimeLast = 0;
			unsigned pingTimePeak = 0;
			unsigned pingTimeSum = 0;
			unsigned pingLost = 0;
			std::list<unsigned> pingsReceived;
			sf::Clock timeSinceLastPacket;
			std::function<void (Remote &remote)> onDisconnect;

			Remote(Connection &base, const std::shared_ptr<ITransport> &transport, uint8_t id);
			Remote(const Remote &) = delete;
			Remote &operator=(const Remote &) = delete;
			~Remote();
			void pingUpdate();
		};

		std::function<void (Remote &remote, const ProtoCommon::PacketError &error)> onError;
		std::function<void (Remote &remote)> onDisconnect;

		~Connection() override;

		void update() override;

	protected:
		std::unordered_map<uint8_t, std::unique_ptr<Remote>> _remotes;

		template<typename T, typename ...Args>
		void _send(Remote &remote, Args &&... args)
		{
			T packet = T(args...);

			this->_send(remote, &packet, sizeof(packet));
		}
		void _send(Remote &remote, const void *packet, uint32_t size);

		virtual void _handlePacket(Remote &remote, ProtoLobby::Packet &packet, size_t size) = 0;
		virtual void _onRemoteRemoved(Remote &remote);

	private:
		std::vector<unsigned char> _buffer;

		void _dispatch(Remote &remote, ProtoLobby::Packet &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoCommon::PacketPing &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoCommon::PacketPong &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoCommon::PacketError &packet, size_t size);
		void _handlePacket(Remote &remote, ProtoCommon::PacketQuit &packet, size_t size);
		void _drop(std::unordered_map<uint8_t, std::unique_ptr<Remote>>::iterator &it);
	};
}


#endif //MIXRTS_LOBBY_CONNECTION_HPP
