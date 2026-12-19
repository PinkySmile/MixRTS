//
// Created by PinkySmile on 29/11/2026.
//

#include <exception>
#include <string>
#include "Connection.hpp"
#include "Network/Exceptions.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"

// Packets bigger than this cannot be received. Sends of a larger packet are rejected too.
#define RECV_BUFFER_SIZE (1 * 1024 * 1024)

namespace Lobby {
	Connection::~Connection() = default;

	Connection::Remote::Remote(Connection &base, const std::shared_ptr<ITransport> &transport, uint8_t id) :
		_base(&base),
		id(id),
		transport(transport)
	{
	}

	Connection::Remote::~Remote()
	{
		if (!this->_base || this->connectPhase == CONNECTION_STATE_DISCONNECTED)
			return;
		try {
			ProtoCommon::PacketQuit quit;

			this->_base->_send(*this, &quit, sizeof(quit));
		} catch (...) {
		}
		this->connectPhase = CONNECTION_STATE_DISCONNECTED;
	}

	void Connection::Remote::pingUpdate()
	{
		if (this->connectPhase == CONNECTION_STATE_DISCONNECTED || !this->_base)
			return;
		if (this->_ping.seqId != 0 && this->_lastPingSent.getElapsedTime().asSeconds() < 2)
			return;

		this->pingsSent.push_back(Ping{this->_ping.seqId, {}});
		this->_base->_send(*this, &this->_ping, sizeof(this->_ping));
		this->_ping.seqId++;
		this->_lastPingSent.restart();
	}

	void Connection::_send(Remote &remote, const void *packet, uint32_t size)
	{
		auto *pack = static_cast<const ProtoLobby::Packet *>(packet);

		assert_exp(size <= RECV_BUFFER_SIZE);
		assert_exp(size >= 1);
		game->logger.debug("[LOBBY][>" + std::to_string(remote.id) + "] " + pack->toString());
		remote.transport->send(packet, size);
	}

	void Connection::_onRemoteRemoved(Remote &)
	{
	}

	void Connection::_drop(std::unordered_map<uint8_t, std::unique_ptr<Remote>>::iterator &it)
	{
		Remote &remote = *it->second;

		try {
			this->_onRemoteRemoved(remote);
			if (remote.onDisconnect)
				remote.onDisconnect(remote);
			if (this->onDisconnect)
				this->onDisconnect(remote);
		} catch (const std::exception &error) {
			game->logger.error(std::string("Disconnect handler failed: ") + error.what());
		}
		it = this->_remotes.erase(it);
	}

	void Connection::update()
	{
		if (this->_buffer.empty())
			this->_buffer.resize(RECV_BUFFER_SIZE);

		auto *packet = reinterpret_cast<ProtoLobby::Packet *>(this->_buffer.data());
		auto it = this->_remotes.begin();

		while (it != this->_remotes.end()) {
			Remote &remote = *it->second;
			bool stale = remote.timeSinceLastPacket.getElapsedTime().asSeconds() >= CONNECT_TIMEOUT;

			if (stale || remote.connectPhase == CONNECTION_STATE_DISCONNECTED) {
				this->_drop(it);
				continue;
			}
			try {
				while (true) {
					size_t received = remote.transport->receive(packet, this->_buffer.size());

					if (received == 0)
						break;
					this->_dispatch(remote, *packet, received);
					if (remote.connectPhase == CONNECTION_STATE_DISCONNECTED)
						break;
				}
			} catch (const ErrorPacketException &error) {
				game->logger.error("[LOBBY][<" + std::to_string(remote.id) + "] Peer responded with " + error.getPacket().toString());
				if (this->onError)
					this->onError(remote, error.getPacket());
			} catch (const NetworkException &error) {
				game->logger.error("Disconnected " + std::string(error.what()));
				remote.connectPhase = CONNECTION_STATE_DISCONNECTED;
			}
			if (remote.connectPhase == CONNECTION_STATE_DISCONNECTED || remote.timeSinceLastPacket.getElapsedTime().asSeconds() >= CONNECT_TIMEOUT) {
				this->_drop(it);
				continue;
			}
			try {
				remote.pingUpdate();
			} catch (const NetworkException &error) {
				game->logger.error("Disconnected " + std::string(error.what()));
				remote.connectPhase = CONNECTION_STATE_DISCONNECTED;
				this->_drop(it);
				continue;
			}
			++it;
		}
	}

	void Connection::_dispatch(Remote &remote, ProtoLobby::Packet &packet, size_t size)
	{
		if (remote.connectPhase == CONNECTION_STATE_DISCONNECTED)
			return;
		remote.timeSinceLastPacket.restart();
		if (!ProtoLobby::hasValidSize(packet, size))
			return this->_send<ProtoCommon::PacketError>(remote, ProtoCommon::ERROR_SIZE_MISMATCH, packet.opcode, size);
		game->logger.debug("[LOBBY][<" + std::to_string(remote.id) + "] " + packet.toString());
		switch (static_cast<int>(packet.opcode)) {
		case ProtoCommon::OPCODE_PING:
			return this->_handlePacket(remote, packet.common.ping, size);
		case ProtoCommon::OPCODE_PONG:
			return this->_handlePacket(remote, packet.common.pong, size);
		case ProtoCommon::OPCODE_ERROR:
			return this->_handlePacket(remote, packet.common.error, size);
		case ProtoCommon::OPCODE_QUIT:
			return this->_handlePacket(remote, packet.common.quit, size);
		default:
			return this->_handlePacket(remote, packet, size);
		}
	}

	void Connection::_handlePacket(Remote &remote, ProtoCommon::PacketPing &packet, size_t)
	{
		this->_send<ProtoCommon::PacketPong>(remote, packet.seqId);
	}

	void Connection::_handlePacket(Remote &remote, ProtoCommon::PacketPong &packet, size_t)
	{
		if (remote.pingsSent.empty() || remote.pingsSent.front().sequence > packet.seqId)
			return;
		while (!remote.pingsSent.empty() && remote.pingsSent.front().sequence != packet.seqId) {
			remote.pingsSent.pop_front();
			remote.pingLost++;
		}
		if (remote.pingsSent.empty())
			return;

		auto time = remote.pingsSent.front().clock.getElapsedTime();

		remote.pingsSent.pop_front();
		remote.pingTimeLast = static_cast<unsigned>(time.asMilliseconds());
		remote.pingTimePeak = std::max(remote.pingTimePeak, remote.pingTimeLast);
		remote.pingTimeSum += remote.pingTimeLast;
		remote.pingsReceived.push_back(remote.pingTimeLast);
		if (remote.pingsReceived.size() > 120) {
			remote.pingTimeSum -= remote.pingsReceived.front();
			remote.pingsReceived.pop_front();
		}
	}

	void Connection::_handlePacket(Remote &, ProtoCommon::PacketError &packet, size_t)
	{
		throw ErrorPacketException(packet);
	}

	void Connection::_handlePacket(Remote &remote, ProtoCommon::PacketQuit &, size_t)
	{
		remote.connectPhase = CONNECTION_STATE_DISCONNECTED;
	}
}
