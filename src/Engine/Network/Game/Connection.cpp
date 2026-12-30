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
#include "Network/Transport/PeerLink.hpp"
#include "Network/Transport/UdpFrame.hpp"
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
	static constexpr size_t INPUT_PACKET_LIMIT = UDP_PAYLOAD;
	static constexpr size_t RECV_BUFFER_SIZE = 1024 * 1024;
	//! Keepalive is one ping a second. Three samples drop a brief spike before the hold ends.
	static constexpr size_t RTT_WINDOW = 2;
	static constexpr int DELAY_HOLD_MS = 5000;
	static constexpr int DELAY_COOLDOWN_MS = 5000;
	//! Confirmed ticks trail the simulated tick by at most the rollback window.
	static constexpr uint32_t DELAY_CHANGE_MARGIN = 20;

	static uint16_t readU16(const char *data)
	{
		auto bytes = reinterpret_cast<const unsigned char *>(data);

		return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
	}

	Connection::Connection(std::vector<PeerEndpoint> peers, size_t localIndex, float speed) :
		_localIndex(localIndex),
		_speed(speed),
		_buffer(RECV_BUFFER_SIZE)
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

	bool Connection::lingerDone() const
	{
		return this->_localQuit && (this->_lingerFinished || this->_aborted);
	}

	bool Connection::desynced() const
	{
		return this->_desynced;
	}

	Connection::SyncStatus Connection::syncStatus() const
	{
		SyncStatus status;

		status.desynced = this->_desynced;
		status.tick = this->_syncTick;
		status.localChecksum = this->_localChecksum;
		status.localIndex = this->_localIndex;
		for (const Peer &peer : this->_peers) {
			PeerSync sync;

			sync.playerIndex = peer.playerIndex;
			auto it = peer.checksums.find(this->_syncTick);

			if (it != peer.checksums.end()) {
				sync.haveChecksum = true;
				sync.tick = this->_syncTick;
				sync.checksum = it->second;
			} else if (!peer.checksums.empty()) {
				auto last = std::prev(peer.checksums.end());

				sync.haveChecksum = true;
				sync.tick = last->first;
				sync.checksum = last->second;
			}
			status.peers.push_back(sync);
		}
		return status;
	}

	std::vector<Connection::LinkStatus> Connection::linkStatus() const
	{
		std::vector<LinkStatus> status;

		for (const Peer &peer : this->_peers) {
			auto *link = dynamic_cast<PeerLink *>(peer.transport.get());

			if (!link)
				continue;

			LinkStatus entry;

			entry.playerIndex = peer.playerIndex;
			entry.path = link->pathName();
			entry.rttMs = link->pathRttMs();
			status.push_back(entry);
		}
		return status;
	}

	void Connection::_send(Peer &peer, const void *data, size_t size)
	{
		auto *pack = static_cast<const ProtoGame::Packet *>(data);

		assert_exp(size <= RECV_BUFFER_SIZE);
		assert_exp(size >= 1);
		game->logger.debug("[GAME][>" + std::to_string(peer.playerIndex) + "] " + pack->toString());
		if (!peer.transport)
			return;
		try {
			peer.transport->send(data, size);
		} catch (const NetworkException &error) {
			if (this->_localQuit || peer.quit)
				return;
			if (this->_phase == Phase::Running)
				this->_markLeft(peer);
			else
				this->_abort(std::string("Peer disconnected: ") + error.what());
		}
	}

	void Connection::_noteProgress(Peer &peer)
	{
		peer.ready = true;
		peer.readySeen = true;
		if (this->_phase == Phase::WaitingReady)
			this->_checkReady();
	}

	void Connection::_resendReady()
	{
		if (!this->_loaded || this->_phase != Phase::WaitingReady)
			return;

		bool waiting = false;

		for (const Peer &peer : this->_peers)
			waiting = waiting || !peer.readySeen;
		if (!waiting || this->_readyClock.getElapsedTime().asMilliseconds() < 200)
			return;
		this->_readyClock.restart();
		for (Peer &peer : this->_peers) {
			if (peer.readySeen)
				continue;
			this->_send<ProtoGame::PacketGameReady>(peer, peer.ready ? 1 : 0);
		}
	}

	void Connection::_resendDelay()
	{
		if (this->_phase != Phase::Delay && this->_phase != Phase::Running)
			return;
		if (this->_delayClock.getElapsedTime().asMilliseconds() < 200)
			return;
		this->_delayClock.restart();
		this->_gossipDelay();
	}

	uint32_t Connection::_delayFromRtt(uint32_t maxRtt) const
	{
		float tickMs = simulationTickMs(this->_speed);
		int ticks = static_cast<int>(std::ceil(static_cast<float>(maxRtt) / 2.f / tickMs)) + 1;

		if (ticks < 1)
			ticks = 1;
		if (ticks > MAX_INPUT_DELAY)
			ticks = MAX_INPUT_DELAY;
		return static_cast<uint32_t>(ticks);
	}

	uint32_t Connection::_matchRtt() const
	{
		uint32_t maxRtt = this->_localWorst;

		for (const Peer &peer : this->_peers)
			maxRtt = std::max(maxRtt, peer.reportedRtt);
		return maxRtt;
	}

	void Connection::_gossipDelay()
	{
		for (Peer &peer : this->_peers) {
			if (peer.quit)
				continue;
			this->_send<ProtoGame::PacketDelay>(peer, this->_localWorst, this->_changeTick, this->_pendingDelay);
		}
	}

	void Connection::_refreshLocalWorst()
	{
		uint32_t worst = 0;

		if (this->_forcingRtt)
			worst = this->_forcedRtt;
		else {
			for (const Peer &peer : this->_peers) {
				uint32_t peerWorst = peer.worstRtt;

				for (uint32_t sample : peer.rttWindow)
					peerWorst = std::max(peerWorst, sample);
				if (peer.rttWindow.empty() && peer.pongs == 0)
					peerWorst = LOST_PING_RTT;
				worst = std::max(worst, peerWorst);
			}
		}
		if (worst == this->_localWorst)
			return;
		this->_localWorst = worst;
		if (this->_phase == Phase::Running)
			this->_gossipDelay();
	}

	void Connection::_noteRunningRtt(Peer &peer, uint32_t rtt)
	{
		if (this->_forcingRtt)
			rtt = this->_forcedRtt;
		peer.rttWindow.push_back(rtt);
		while (peer.rttWindow.size() > RTT_WINDOW)
			peer.rttWindow.pop_front();
		peer.worstRtt = 0;
		for (uint32_t sample : peer.rttWindow)
			peer.worstRtt = std::max(peer.worstRtt, sample);
		this->_refreshLocalWorst();
		this->_considerDelay();
	}

	void Connection::_adoptDelayChange(uint32_t changeTick, uint32_t nextDelay)
	{
		if (changeTick == 0 || nextDelay == 0)
			return;
		if (this->_changeTick != 0 && changeTick <= this->_changeTick)
			return;
		game->logger.info(
			"Input delay " + std::to_string(this->_delayTicks) +
			" -> " + std::to_string(nextDelay) +
			" at tick " + std::to_string(changeTick) +
			" (max RTT " + std::to_string(this->_matchRtt()) + "ms)"
		);
		this->_changeTick = changeTick;
		this->_pendingDelay = nextDelay;
		this->_delayTicks = nextDelay;
		this->_holding = false;
		this->_cooling = true;
		this->_coolClock.restart();
	}

	void Connection::_considerDelay()
	{
		if (this->_phase != Phase::Running || this->_changeTick != 0)
			return;

		uint32_t target = this->_delayFromRtt(this->_matchRtt());

		if (target == this->_delayTicks) {
			this->_holding = false;
			return;
		}
		if (this->_cooling && this->_coolClock.getElapsedTime().asMilliseconds() < DELAY_COOLDOWN_MS)
			return;
		this->_cooling = false;
		if (!this->_holding || this->_holdTarget != target) {
			this->_holding = true;
			this->_holdTarget = target;
			this->_holdClock.restart();
			return;
		}
		if (this->_holdClock.getElapsedTime().asMilliseconds() < DELAY_HOLD_MS)
			return;

		uint32_t changeTick = this->_confirmedTick + this->_delayTicks + DELAY_CHANGE_MARGIN;

		if (changeTick < this->_delayTicks + DELAY_CHANGE_MARGIN)
			changeTick = this->_delayTicks + DELAY_CHANGE_MARGIN;
		this->_adoptDelayChange(changeTick, target);
		this->_gossipDelay();
	}

	std::optional<Connection::DelayChange> Connection::pendingDelayChange() const
	{
		if (this->_changeTick == 0)
			return std::nullopt;

		DelayChange change;

		change.tick = this->_changeTick;
		change.delay = this->_pendingDelay;
		return change;
	}

	void Connection::noteConfirmedTick(uint32_t tick)
	{
		if (tick > this->_confirmedTick)
			this->_confirmedTick = tick;
	}

	void Connection::markDelayApplied()
	{
		if (this->_changeTick == 0)
			return;
		this->_changeTick = 0;
		this->_pendingDelay = 0;
	}

	void Connection::forceRtt(uint32_t rttMs)
	{
		this->_forcingRtt = true;
		this->_forcedRtt = rttMs;
		if (this->_phase != Phase::Running)
			return;
		this->_refreshLocalWorst();
		this->_considerDelay();
	}

	void Connection::clearForcedRtt()
	{
		this->_forcingRtt = false;
		if (this->_phase != Phase::Running)
			return;
		this->_refreshLocalWorst();
		this->_considerDelay();
	}

	void Connection::_checkLinger()
	{
		if (!this->_localQuit || this->_lingerFinished)
			return;
		for (const Peer &peer : this->_peers) {
			if (peer.quitAcked || peer.quit)
				continue;
			if (this->_quitClock.getElapsedTime().asSeconds() >= 3)
				this->_lingerFinished = true;
			return;
		}
		this->_lingerFinished = true;
	}

	void Connection::_resendQuit()
	{
		if (!this->_localQuit || this->_lingerFinished)
			return;
		this->_checkLinger();
		if (this->_lingerFinished || this->_quitResend.getElapsedTime().asMilliseconds() < 100)
			return;
		this->_quitResend.restart();
		for (Peer &peer : this->_peers) {
			if (peer.quitAcked || peer.quit)
				continue;
			this->_send<ProtoGame::PacketGameQuit>(peer, this->_quitTick);
		}
	}

	void Connection::_abort(const std::string &reason)
	{
		if (this->_aborted || this->_localQuit)
			return;
		this->_aborted = true;
		game->logger.error("Match aborted: " + reason);
		for (Peer &peer : this->_peers)
			this->_send<ProtoCommon::PacketQuit>(peer);
		if (this->onAbort)
			this->onAbort(reason);
	}

	void Connection::_markLeft(Peer &peer)
	{
		if (peer.left || this->_aborted)
			return;
		peer.left = true;
		peer.quit = true;
		game->logger.info("Player " + std::to_string(peer.playerIndex) + " left the match");
	}

	void Connection::_desync(uint32_t tick, uint64_t computed, uint64_t received)
	{
		if (this->_aborted || tick <= this->_restoredTick)
			return;

		bool first = !this->_desynced;

		this->_desynced = true;
		if (tick >= this->_desyncTick)
			this->_desyncTick = tick;
		game->logger.error(
			"Desync at tick " + std::to_string(tick) +
			" computed " + std::to_string(computed) +
			" received " + std::to_string(received)
		);

		if (first) {
			for (Peer &peer : this->_peers)
				this->_send<ProtoGame::PacketDesyncDetected>(peer, tick, computed, received);
		}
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
		else
			this->_tryRestore(tick);
	}

	void Connection::_notePeerChecksum(Peer &peer, uint32_t tick, uint64_t checksum)
	{
		peer.checksums[tick] = checksum;
		while (peer.checksums.size() > 64)
			peer.checksums.erase(peer.checksums.begin());
	}

	void Connection::_tryRestore(uint32_t tick)
	{
		if (!this->_desynced || tick <= this->_desyncTick)
			return;

		auto local = this->_checksums.find(tick);

		if (local == this->_checksums.end())
			return;
		for (const Peer &peer : this->_peers) {
			if (peer.quit)
				continue;

			auto it = peer.checksums.find(tick);

			if (it == peer.checksums.end() || it->second != local->second)
				return;
		}
		this->_desynced = false;
		this->_restoredTick = tick;
		game->logger.info("Sync restored at tick " + std::to_string(tick));
		if (this->onSyncRestored)
			this->onSyncRestored();
	}

	void Connection::notifyLoaded()
	{
		if (this->_loaded)
			return;
		this->_loaded = true;
		this->_readyClock.restart();
		for (Peer &peer : this->_peers)
			this->_send<ProtoGame::PacketGameReady>(peer, 0);
		if (this->_peers.empty()) {
			this->_phase = Phase::Running;
			this->_delayTicks = 1;
			return;
		}
		this->_checkReady();
	}

	void Connection::peerLeft(uint8_t lobbyId)
	{
		for (Peer &peer : this->_peers) {
			if (peer.lobbyId != lobbyId)
				continue;
			if (this->_phase != Phase::Running)
				return this->_abort("Player left the lobby");
			this->_markLeft(peer);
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

			peer.sentPings.emplace(seq, sf::Clock{});
			this->_send<ProtoCommon::PacketPing>(peer, seq);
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
		this->_delayClock.restart();

		for (Peer &peer : this->_peers)
			this->_send<ProtoGame::PacketDelay>(peer, worst);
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

		uint32_t maxRtt = this->_matchRtt();

		this->_delayTicks = this->_delayFromRtt(maxRtt);
		this->_phase = Phase::Running;
		this->_keepalive.restart();
		this->_delayClock.restart();
		for (Peer &peer : this->_peers) {
			peer.idle.restart();
			peer.rttWindow.clear();
			peer.rttWindow.push_back(peer.worstRtt ? peer.worstRtt : LOST_PING_RTT);
		}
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
				peer.inputs.push_back(ReplayData::decodeTickInput(blob.data(), blob.size()));
				for (auto &action : peer.inputs.back().actions)
					game->logger.debug("Inject action for " + std::to_string(peer.playerIndex) + ": " + ReplayData::tickActionToString(action));
			} catch (const std::exception &e) {
				this->_abort(std::string("Bad input: ") + e.what());
				return;
			}
			if (this->onInputReceived)
				this->onInputReceived(peer.playerIndex, index);
		}
	}

	void Connection::_handleInput(Peer &peer, const ProtoGame::PacketGameInput &packet, size_t)
	{
		size_t offset = 0;

		if (packet.ackTick > peer.ackedByThem)
			peer.ackedByThem = packet.ackTick;
		for (uint16_t i = 0; i < packet.tickCount; i++) {
			uint16_t blob = readU16(&packet.data[offset]);
			uint32_t tick = packet.firstTick + i;

			offset += 2;
			if (tick >= peer.nextInput && !peer.incoming.contains(tick))
				peer.incoming.emplace(tick, std::vector<uint8_t>(&packet.data[offset], &packet.data[blob + offset]));
			offset += blob;
		}
		this->_flushIncoming(peer);
	}

	void Connection::_handlePacket(Peer &peer, const ProtoGame::PacketGameReady &packet, size_t)
	{
		peer.ready = true;
		if (packet.seenYours)
			peer.readySeen = true;
		this->_checkReady();
	}

	void Connection::_handlePacket(Peer &peer, const ProtoGame::PacketDelay &packet, size_t)
	{
		bool changed = !peer.haveDelay || peer.reportedRtt != packet.worstRttMs;

		peer.reportedRtt = packet.worstRttMs;
		peer.haveDelay = true;
		this->_noteProgress(peer);
		if (this->_phase == Phase::Running) {
			this->_adoptDelayChange(packet.changeTick, packet.nextDelay);
			this->_considerDelay();
			if (changed || packet.changeTick != 0)
				this->_send<ProtoGame::PacketDelay>(peer, this->_localWorst, this->_changeTick, this->_pendingDelay);
		}
		this->_tryRun();
	}

	void Connection::_handlePacket(Peer &peer, const ProtoGame::PacketGameInput &packet, size_t size)
	{
		this->_noteProgress(peer);
		this->_handleInput(peer, packet, size);
	}

	void Connection::_handlePacket(Peer &peer, const ProtoGame::PacketSyncTest &packet, size_t)
	{
		this->_noteProgress(peer);
		for (uint8_t i = 0; i < packet.count; i++) {
			uint32_t tick = packet.slots[i].tick;
			uint64_t checksum = packet.slots[i].checksum;
			auto pending = peer.pendingChecksums.find(tick);

			if (pending != peer.pendingChecksums.end() && pending->second == checksum)
				continue;
			peer.pendingChecksums[tick] = checksum;
			this->_notePeerChecksum(peer, tick, checksum);
			this->_compareChecksum(tick, checksum);
			if (this->_checksums.contains(tick))
				peer.pendingChecksums.erase(tick);
		}
	}

	void Connection::_handlePacket(Peer &, const ProtoGame::PacketDesyncDetected &packet, size_t)
	{
		game->logger.error(packet.toString());
		if (packet.tick <= this->_restoredTick)
			return;
		this->_desynced = true;
		if (packet.tick >= this->_desyncTick)
			this->_desyncTick = packet.tick;
		if (this->onDesync)
			this->onDesync(packet.tick, packet.computed, packet.received);
	}

	void Connection::_handlePacket(Peer &peer, const ProtoGame::PacketGameQuit &packet, size_t)
	{
		if (this->_phase != Phase::Running)
			return this->_abort("Peer left before the match started");
		peer.quit = true;
		peer.quitTick = packet.lastTick;
		this->_noteProgress(peer);
		this->_send<ProtoGame::PacketGameQuitAck>(peer);
		this->_checkLinger();
	}

	void Connection::_handlePacket(Peer &peer, const ProtoGame::PacketGameQuitAck &, size_t)
	{
		peer.quitAcked = true;
		this->_checkLinger();
	}

	void Connection::_handlePacket(Peer &peer, const ProtoGame::PacketTimeSync &packet, size_t)
	{
		this->_noteProgress(peer);
		if (this->onTimeSync)
			this->onTimeSync(peer.playerIndex, packet.tick, packet.diffUs);
	}

	void Connection::_handlePacket(Peer &peer, const ProtoGame::Packet &packet, size_t size)
	{
		if (packet.opcode >= ProtoGame::OPCODE_COUNT) {
			this->_send<ProtoCommon::PacketError>(peer, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			return this->_abort("Unexpected game packet");
		}
		if (!ProtoGame::hasValidSize(packet, size)) {
			this->_send<ProtoCommon::PacketError>(peer, ProtoCommon::ERROR_INVALID_DATA, packet.opcode, size);
			return this->_abort("Invalid game packet");
		}
		game->logger.debug("[GAME][<" + std::to_string(peer.playerIndex) + "] " + packet.toString());

		if (+packet.opcode < +ProtoCommon::OPCODE_COUNT)
			return this->_handlePacket(peer, packet.common, size);
		switch (packet.opcode) {
		case ProtoGame::OPCODE_GAME_READY:
			return this->_handlePacket(peer, packet.ready, size);
		case ProtoGame::OPCODE_DELAY:
			return this->_handlePacket(peer, packet.delay, size);
		case ProtoGame::OPCODE_INPUT:
			return this->_handlePacket(peer, packet.input, size);
		case ProtoGame::OPCODE_SYNC_TEST:
			return this->_handlePacket(peer, packet.sync, size);
		case ProtoGame::OPCODE_DESYNC_DETECTED:
			return this->_handlePacket(peer, packet.desync, size);
		case ProtoGame::OPCODE_GAME_QUIT:
			return this->_handlePacket(peer, packet.quit, size);
		case ProtoGame::OPCODE_GAME_QUIT_ACK:
			return this->_handlePacket(peer, packet.quitAck, size);
		case ProtoGame::OPCODE_TIME_SYNC:
			return this->_handlePacket(peer, packet.timeSync, size);
		default:
			this->_send<ProtoCommon::PacketError>(peer, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			return this->_abort("Unexpected game packet");
		}
	}

	void Connection::_handlePacket(Peer &peer, const ProtoCommon::PacketPing &ping, size_t size)
	{
		if (size != sizeof(ProtoCommon::PacketPing))
			return this->_abort("Bad ping");
		this->_send<ProtoCommon::PacketPong>(peer, ping.seqId);
	}

	void Connection::_handlePacket(Peer &peer, const ProtoCommon::PacketPong &pong, size_t size)
	{
		if (size != sizeof(ProtoCommon::PacketPong))
			return this->_abort("Bad pong");

		auto it = peer.sentPings.find(pong.seqId);

		if (it == peer.sentPings.end())
			return;
		auto rtt = static_cast<uint32_t>(it->second.getElapsedTime().asMilliseconds());

		if (this->_phase == Phase::Measuring) {
			peer.pongs++;
			peer.worstRtt = std::max(peer.worstRtt, rtt);
		} else if (this->_phase == Phase::Running)
			this->_noteRunningRtt(peer, rtt);
		peer.sentPings.erase(it);
	}

	void Connection::_handlePacket(Peer &, const ProtoCommon::PacketError &packet, size_t size)
	{
		if (size != sizeof(ProtoCommon::PacketError))
			return this->_abort("Bad error packet");
		return this->_abort(packet.toString());
	}

	void Connection::_handlePacket(Peer &peer, const ProtoCommon::PacketQuit &, size_t)
	{
		if (this->_phase != Phase::Running)
			return this->_abort("Peer disconnected");
		this->_markLeft(peer);
	}

	void Connection::_handlePacket(Peer &peer, const ProtoCommon::Packet &packet, size_t size)
	{
		switch (packet.opcode) {
		case ProtoCommon::OPCODE_PING:
			return this->_handlePacket(peer, packet.ping, size);
		case ProtoCommon::OPCODE_PONG:
			return this->_handlePacket(peer, packet.pong, size);
		case ProtoCommon::OPCODE_ERROR:
			return this->_handlePacket(peer, packet.error, size);
		case ProtoCommon::OPCODE_QUIT:
			return this->_handlePacket(peer, packet.quit, size);
		default:
			this->_send<ProtoCommon::PacketError>(peer, ProtoCommon::ERROR_UNEXPECTED_OPCODE, packet.opcode, size);
			return this->_abort("Unexpected packet");
		}
	}

	void Connection::_dispatch(Peer &peer, const char *data, size_t size)
	{
		if (size == 0)
			return;
		peer.idle.restart();

		auto &packet = *reinterpret_cast<const ProtoGame::Packet *>(data);

		this->_handlePacket(peer, packet, size);
	}

	void Connection::update()
	{
		if (this->_localQuit)
			this->_resendQuit();
		if (this->_loaded && this->_phase == Phase::WaitingReady)
			this->_resendReady();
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
		if (this->_phase == Phase::Delay || this->_phase == Phase::Running)
			this->_resendDelay();
		if (this->_phase == Phase::Running)
			this->_considerDelay();
		if (this->_phase == Phase::Running && !this->_localQuit) {
			for (Peer &peer : this->_peers)
				if (!peer.quit)
					this->_sendUnacked(peer);
		}
		if (this->_aborted || this->_phase == Phase::WaitingReady)
			return;
		for (Peer &peer : this->_peers) {
			if (peer.quit)
				continue;
			if (peer.idle.getElapsedTime().asSeconds() > PEER_TIMEOUT) {
				if (this->_phase == Phase::Running)
					this->_markLeft(peer);
				else {
					this->_abort("Peer timed out");
					return;
				}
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
			this->_considerDelay();
		}
	}

	void Connection::_sendUnacked(Peer &peer)
	{
		if (peer.quit)
			return;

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

	void Connection::send(const TickInput &tick)
	{
		assert_exp(!this->_aborted && !this->_localQuit && this->_phase == Phase::Running);

		uint32_t index = this->_nextLocal++;

		if (this->_outgoing.size() <= index)
			this->_outgoing.resize(index + 1);
		this->_outgoing[index] = ReplayData::encodeTickInput(tick);
		for (Peer &peer : this->_peers)
			this->_sendUnacked(peer);
	}

	std::list<TickInput> Connection::receive(size_t playerIndex)
	{
		Peer &peer = this->_peer(playerIndex);
		std::list<TickInput> out;

		out.swap(peer.inputs);
		if (peer.left && !peer.surrenderQueued) {
			peer.surrenderQueued = true;
			TickInput tick;

			tick.actions.push_back(UI::SurrenderEvent{false});
			out.push_back(std::move(tick));
		}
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

		if (peer.quit)
			return;
		this->_send<ProtoGame::PacketTimeSync>(peer, tick, diffUs);
	}

	void Connection::reportChecksum(uint32_t tick, uint64_t checksum)
	{
		if (this->_aborted || this->_phase != Phase::Running)
			return;
		this->_checksums[tick] = checksum;
		this->_syncTick = tick;
		this->_localChecksum = checksum;
		while (this->_checksums.size() > 64)
			this->_checksums.erase(this->_checksums.begin());
		this->_recentChecksums.emplace_back(tick, checksum);
		while (this->_recentChecksums.size() > 3)
			this->_recentChecksums.pop_front();

		ProtoGame::SyncSlot slots[3] = {};
		auto count = static_cast<uint8_t>(this->_recentChecksums.size());

		for (uint8_t i = 0; i < count; i++) {
			slots[i].tick = this->_recentChecksums[i].first;
			slots[i].checksum = this->_recentChecksums[i].second;
		}

		for (Peer &peer : this->_peers) {
			if (peer.quit)
				continue;
			this->_send<ProtoGame::PacketSyncTest>(peer, slots, count);
			auto pending = peer.pendingChecksums.find(tick);

			if (pending == peer.pendingChecksums.end())
				continue;
			this->_notePeerChecksum(peer, tick, pending->second);
			this->_compareChecksum(tick, pending->second);
			peer.pendingChecksums.erase(pending);
		}
		this->_tryRestore(tick);
	}

	void Connection::quit(uint32_t lastTick)
	{
		if (this->_localQuit)
			return;
		this->_localQuit = true;
		this->_quitTick = lastTick;
		this->_quitClock.restart();
		this->_quitResend.restart();

		for (Peer &peer : this->_peers)
			this->_send<ProtoGame::PacketGameQuit>(peer, lastTick);
		this->_checkLinger();
	}
}
