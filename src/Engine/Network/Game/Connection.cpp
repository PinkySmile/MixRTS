//
// Created by PinkySmile on 29/11/2026.
//

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stddef.h>
#include "Connection.hpp"
#include "Packet.hpp"
#include "Network/Common/Packet.hpp"
#include "Network/Exceptions.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"
#ifdef ERROR_INVALID_DATA
#undef ERROR_INVALID_DATA
#endif

namespace Netplay
{
	static constexpr int PING_SAMPLES = 5;
	static constexpr int PING_INTERVAL_MS = 100;
	static constexpr int PING_GRACE_MS = 300;
	static constexpr uint32_t LOST_PING_RTT = 200;
	static constexpr size_t INPUT_PACKET_LIMIT = 256 * 1024;

	static uint16_t readU16(const char *data)
	{
		auto bytes = reinterpret_cast<const unsigned char *>(data);

		return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
	}

	Connection::Connection(std::vector<PeerEndpoint> peers, size_t localIndex, float speed) :
		_localIndex(localIndex),
		_speed(speed),
		_buffer(1024 * 1024)
	{
		this->_peers.reserve(peers.size());
		for (PeerEndpoint &endpoint : peers) {
			Peer peer;

			peer.lobbyId = endpoint.lobbyId;
			peer.playerIndex = endpoint.playerIndex;
			peer.transport = std::move(endpoint.transport);
			this->_peers.push_back(std::move(peer));
		}
	}

	Connection::~Connection() = default;

	Phase Connection::phase() const
	{
		return this->_phase;
	}

	uint32_t Connection::delayTicks() const
	{
		return this->_delayTicks;
	}

	size_t Connection::localIndex() const
	{
		return this->_localIndex;
	}

	bool Connection::aborted() const
	{
		return this->_aborted;
	}

	void Connection::_send(Peer &peer, const void *data, size_t size)
	{
		if (!peer.transport || peer.quit)
			return;
		peer.transport->send(data, size);
	}

	void Connection::_abort(const std::string &reason)
	{
		if (this->_aborted || this->_localQuit)
			return;
		this->_aborted = true;
		game->logger.error("Match aborted: " + reason);
		if (this->onAbort)
			this->onAbort(reason);
	}

	void Connection::_desync(uint32_t tick, uint64_t computed, uint64_t received)
	{
		if (this->_desynced || this->_aborted)
			return;
		this->_desynced = true;
		game->logger.error(
			"Desync at tick " + std::to_string(tick) +
			" computed " + std::to_string(computed) +
			" received " + std::to_string(received)
		);

		ProtoGame::PacketDesyncDetected packet(tick, computed, received);

		for (Peer &peer : this->_peers)
			this->_send(peer, &packet, sizeof(packet));
		if (this->onDesync)
			this->onDesync(tick, computed, received);
	}

	void Connection::_compareChecksum(uint32_t tick, uint64_t theirs)
	{
		auto it = this->_checksums.find(tick);

		if (it == this->_checksums.end())
			return;
		if (it->second != theirs)
			this->_desync(tick, it->second, theirs);
	}

	void Connection::notifyLoaded()
	{
		if (this->_loaded)
			return;
		this->_loaded = true;

		ProtoGame::PacketGameReady ready;

		for (Peer &peer : this->_peers)
			this->_send(peer, &ready, sizeof(ready));
		if (this->_peers.empty()) {
			this->_phase = Phase::Running;
			this->_delayTicks = 1;
			return;
		}
		this->_checkReady();
	}

	void Connection::peerLeft(uint8_t lobbyId)
	{
		for (const Peer &peer : this->_peers)
			if (peer.lobbyId == lobbyId) {
				this->_abort("Player left the lobby");
				return;
			}
	}

	void Connection::_checkReady()
	{
		if (!this->_loaded || this->_phase != Phase::WaitingReady)
			return;
		for (const Peer &peer : this->_peers)
			if (!peer.ready)
				return;
		this->_beginMeasure();
	}

	void Connection::_sendPings()
	{
		for (Peer &peer : this->_peers) {
			if (peer.quit)
				continue;

			uint32_t seq = this->_pingSeq++;
			ProtoCommon::PacketPing ping(seq);

			peer.sentPings.emplace(seq, sf::Clock{});
			this->_send(peer, &ping, sizeof(ping));
		}
	}

	void Connection::_beginMeasure()
	{
		this->_phase = Phase::Measuring;
		this->_measurePings = 0;
		this->_measureClock.restart();
		for (Peer &peer : this->_peers)
			peer.idle.restart();
		this->_sendPings();
		this->_measurePings = 1;
	}

	void Connection::_finishMeasure()
	{
		if (this->_phase != Phase::Measuring)
			return;

		uint32_t worst = 0;

		for (const Peer &peer : this->_peers)
			worst = std::max(worst, peer.pongs ? peer.worstRtt : LOST_PING_RTT);
		this->_localWorst = worst;
		this->_phase = Phase::Delay;

		ProtoGame::PacketDelay delay(worst);

		for (Peer &peer : this->_peers)
			this->_send(peer, &delay, sizeof(delay));
		game->logger.info("Worst RTT " + std::to_string(worst) + "ms");
		this->_tryRun();
	}

	void Connection::_tryRun()
	{
		if (this->_phase != Phase::Delay)
			return;
		for (const Peer &peer : this->_peers)
			if (!peer.haveDelay)
				return;

		uint32_t maxRtt = this->_localWorst;

		for (const Peer &peer : this->_peers)
			maxRtt = std::max(maxRtt, peer.reportedRtt);

		float tickMs = simulationTickMs(this->_speed);
		int ticks = static_cast<int>(std::ceil(static_cast<float>(maxRtt) / 2.f / tickMs)) + 1;

		if (ticks < 1)
			ticks = 1;
		if (ticks > MAX_INPUT_DELAY)
			ticks = MAX_INPUT_DELAY;
		this->_delayTicks = static_cast<uint32_t>(ticks);
		this->_phase = Phase::Running;
		this->_keepalive.restart();
		for (Peer &peer : this->_peers)
			peer.idle.restart();
		game->logger.info("Input delay " + std::to_string(this->_delayTicks) + " ticks (max RTT " + std::to_string(maxRtt) + "ms)");
	}

	Connection::Peer &Connection::_peer(size_t playerIndex)
	{
		for (Peer &peer : this->_peers)
			if (peer.playerIndex == playerIndex)
				return peer;
		assert_not_reached();
		return this->_peers.front();
	}

	const Connection::Peer &Connection::_peer(size_t playerIndex) const
	{
		for (const Peer &peer : this->_peers)
			if (peer.playerIndex == playerIndex)
				return peer;
		assert_not_reached();
		return this->_peers.front();
	}

	void Connection::_flushIncoming(Peer &peer)
	{
		while (peer.incoming.contains(peer.nextInput)) {
			uint32_t index = peer.nextInput;
			std::vector<uint8_t> blob = std::move(peer.incoming[index]);

			peer.incoming.erase(index);
			peer.nextInput = index + 1;
			try {
				peer.inputs.push_back(ReplayData::decodeTickActions(blob.data(), blob.size()));
			} catch (const std::exception &e) {
				this->_abort(std::string("Bad input: ") + e.what());
				return;
			}
			if (this->onInputReceived)
				this->onInputReceived(peer.playerIndex, index);
		}
	}

	void Connection::_handleInput(Peer &peer, const char *data, size_t)
	{
		auto &packet = *reinterpret_cast<const ProtoGame::PacketGameInput *>(data);
		size_t offset = offsetof(ProtoGame::PacketGameInput, data);

		if (packet.ackTick > peer.ackedByThem)
			peer.ackedByThem = packet.ackTick;
		for (uint16_t i = 0; i < packet.tickCount; i++) {
			uint16_t blob = readU16(data + offset);
			uint32_t tick = packet.firstTick + i;

			offset += 2;
			if (tick >= peer.nextInput && !peer.incoming.contains(tick))
				peer.incoming.emplace(tick, std::vector<uint8_t>(data + offset, data + offset + blob));
			offset += blob;
		}
		this->_flushIncoming(peer);
	}

	void Connection::_dispatch(Peer &peer, const char *data, size_t size)
	{
		if (size == 0)
			return;
		peer.idle.restart();

		auto opcode = static_cast<uint8_t>(data[0]);

		if (opcode < ProtoCommon::OPCODE_COUNT) {
			switch (opcode) {
			case ProtoCommon::OPCODE_PING:
				if (size != sizeof(ProtoCommon::PacketPing))
					return this->_abort("Bad ping");
				{
					auto &ping = *reinterpret_cast<const ProtoCommon::PacketPing *>(data);
					ProtoCommon::PacketPong pong(ping.seqId);

					this->_send(peer, &pong, sizeof(pong));
				}
				return;
			case ProtoCommon::OPCODE_PONG:
				if (size != sizeof(ProtoCommon::PacketPong))
					return this->_abort("Bad pong");
				{
					auto &pong = *reinterpret_cast<const ProtoCommon::PacketPong *>(data);
					auto it = peer.sentPings.find(pong.seqId);

					if (it == peer.sentPings.end())
						return;
					if (this->_phase == Phase::Measuring) {
						auto rtt = static_cast<uint32_t>(it->second.getElapsedTime().asMilliseconds());

						peer.pongs++;
						peer.worstRtt = std::max(peer.worstRtt, rtt);
					}
					peer.sentPings.erase(it);
				}
				return;
			case ProtoCommon::OPCODE_ERROR:
				if (size != sizeof(ProtoCommon::PacketError))
					return this->_abort("Bad error packet");
				return this->_abort(reinterpret_cast<const ProtoCommon::PacketError *>(data)->toString());
			case ProtoCommon::OPCODE_QUIT:
				return this->_abort("Peer disconnected");
			default: {
				ProtoCommon::PacketError error(ProtoCommon::ERROR_UNEXPECTED_OPCODE, opcode, size);

				this->_send(peer, &error, sizeof(error));
				return this->_abort("Unexpected packet");
			}
			}
		}

		auto &packet = *reinterpret_cast<const ProtoGame::Packet *>(data);

		if (opcode >= ProtoGame::OPCODE_COUNT) {
			ProtoCommon::PacketError error(ProtoCommon::ERROR_UNEXPECTED_OPCODE, opcode, size);

			this->_send(peer, &error, sizeof(error));
			return this->_abort("Unexpected game packet");
		}
		if (!ProtoGame::hasValidSize(packet, size)) {
			ProtoCommon::PacketError error(ProtoCommon::ERROR_INVALID_DATA, opcode, size);

			this->_send(peer, &error, sizeof(error));
			return this->_abort("Invalid game packet");
		}
		switch (packet.opcode) {
		case ProtoGame::OPCODE_GAME_READY:
			peer.ready = true;
			this->_checkReady();
			return;
		case ProtoGame::OPCODE_DELAY:
			peer.reportedRtt = packet.delay.worstRttMs;
			peer.haveDelay = true;
			this->_tryRun();
			return;
		case ProtoGame::OPCODE_INPUT:
			return this->_handleInput(peer, data, size);
		case ProtoGame::OPCODE_SYNC_TEST:
			peer.pendingChecksums[packet.sync.tick] = packet.sync.checksum;
			this->_compareChecksum(packet.sync.tick, packet.sync.checksum);
			if (this->_checksums.contains(packet.sync.tick))
				peer.pendingChecksums.erase(packet.sync.tick);
			return;
		case ProtoGame::OPCODE_DESYNC_DETECTED:
			game->logger.error(packet.desync.toString());
			if (!this->_desynced) {
				this->_desynced = true;
				if (this->onDesync)
					this->onDesync(packet.desync.tick, packet.desync.computed, packet.desync.received);
			}
			return;
		case ProtoGame::OPCODE_GAME_QUIT:
			if (this->_phase != Phase::Running)
				return this->_abort("Peer left before the match started");
			peer.quit = true;
			peer.quitTick = packet.quit.lastTick;
			return;
		case ProtoGame::OPCODE_TIME_SYNC:
			if (this->onTimeSync)
				this->onTimeSync(peer.playerIndex, packet.timeSync.tick, packet.timeSync.diffUs);
			return;
		default: {
			ProtoCommon::PacketError error(ProtoCommon::ERROR_UNEXPECTED_OPCODE, opcode, size);

			this->_send(peer, &error, sizeof(error));
			return this->_abort("Unexpected game packet");
		}
		}
	}

	void Connection::update()
	{
		if (this->_aborted)
			return;
		for (Peer &peer : this->_peers)
			this->_flushIncoming(peer);
		for (Peer &peer : this->_peers) {
			if (!peer.transport)
				continue;
			while (!this->_aborted) {
				size_t size = peer.transport->receive(this->_buffer.data(), this->_buffer.size());

				if (size == 0)
					break;
				this->_dispatch(peer, this->_buffer.data(), size);
			}
		}
		if (this->_aborted || this->_phase == Phase::WaitingReady)
			return;
		for (const Peer &peer : this->_peers) {
			if (peer.quit)
				continue;
			if (peer.idle.getElapsedTime().asSeconds() > PEER_TIMEOUT) {
				this->_abort("Peer timed out");
				return;
			}
		}
		if (this->_phase == Phase::Measuring) {
			bool allBack = true;

			for (const Peer &peer : this->_peers)
				if (peer.pongs < PING_SAMPLES)
					allBack = false;
			if (allBack)
				this->_finishMeasure();
			else if (this->_measurePings < PING_SAMPLES && this->_measureClock.getElapsedTime().asMilliseconds() >= PING_INTERVAL_MS) {
				this->_sendPings();
				this->_measurePings++;
				this->_measureClock.restart();
			} else if (this->_measurePings >= PING_SAMPLES && this->_measureClock.getElapsedTime().asMilliseconds() >= PING_GRACE_MS)
				this->_finishMeasure();
		}
		if (this->_phase == Phase::Running && this->_keepalive.getElapsedTime().asMilliseconds() >= 1000) {
			this->_sendPings();
			this->_keepalive.restart();
		}
	}

	void Connection::_sendUnacked(Peer &peer)
	{
		uint32_t tick = peer.ackedByThem + 1;

		while (tick < this->_outgoing.size() && this->_outgoing[tick]) {
			std::vector<std::vector<uint8_t>> ticks;
			size_t bytes = offsetof(ProtoGame::PacketGameInput, data);

			while (tick < this->_outgoing.size() && this->_outgoing[tick]) {
				size_t add = 2 + this->_outgoing[tick]->size();

				if (!ticks.empty() && bytes + add > INPUT_PACKET_LIMIT)
					break;
				ticks.push_back(*this->_outgoing[tick]);
				bytes += add;
				tick++;
			}

			uint32_t first = tick - static_cast<uint32_t>(ticks.size());
			std::vector<char> packet = ProtoGame::PacketGameInput::create(peer.nextInput - 1, first, ticks);

			this->_send(peer, packet.data(), packet.size());
		}
	}

	void Connection::send(const std::vector<ReplayAction> &actions)
	{
		assert_exp(!this->_aborted && !this->_localQuit && this->_phase == Phase::Running);

		uint32_t index = this->_nextLocal++;

		if (this->_outgoing.size() <= index)
			this->_outgoing.resize(index + 1);
		this->_outgoing[index] = ReplayData::encodeTickActions(actions);
		for (Peer &peer : this->_peers)
			this->_sendUnacked(peer);
	}

	std::list<std::vector<ReplayAction>> Connection::receive(size_t playerIndex)
	{
		Peer &peer = this->_peer(playerIndex);
		std::list<std::vector<ReplayAction>> out;

		out.swap(peer.inputs);
		return out;
	}

	std::optional<uint32_t> Connection::quitIndex(size_t playerIndex) const
	{
		const Peer &peer = this->_peer(playerIndex);

		if (!peer.quit)
			return std::nullopt;
		return peer.quitTick;
	}

	void Connection::timeSync(size_t playerIndex, int64_t diffUs, uint32_t tick)
	{
		Peer &peer = this->_peer(playerIndex);
		ProtoGame::PacketTimeSync packet(tick, diffUs);

		this->_send(peer, &packet, sizeof(packet));
	}

	void Connection::reportChecksum(uint32_t tick, uint64_t checksum)
	{
		if (this->_aborted || this->_desynced || this->_phase != Phase::Running)
			return;
		this->_checksums[tick] = checksum;

		ProtoGame::PacketSyncTest packet(tick, checksum);

		for (Peer &peer : this->_peers) {
			this->_send(peer, &packet, sizeof(packet));
			auto pending = peer.pendingChecksums.find(tick);

			if (pending == peer.pendingChecksums.end())
				continue;
			this->_compareChecksum(tick, pending->second);
			peer.pendingChecksums.erase(pending);
		}
	}

	void Connection::quit(uint32_t lastTick)
	{
		if (this->_localQuit)
			return;
		this->_localQuit = true;

		ProtoGame::PacketGameQuit packet(lastTick);

		for (Peer &peer : this->_peers)
			this->_send(peer, &packet, sizeof(packet));
	}
}
