//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_NET_GAME_CONNECTION_HPP
#define MIXRTS_NET_GAME_CONNECTION_HPP


#include <cstdint>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <SFML/System/Clock.hpp>
#include "IGameConnection.hpp"
#include "Packet.hpp"
#include "Network/Transport/ITransport.hpp"
#include "Resources/MSVCMacros.hpp"

namespace Netplay
{
	constexpr int MAX_INPUT_DELAY = 120;

	enum class Phase {
		WaitingReady,
		Measuring,
		Delay,
		Running
	};

	struct PeerEndpoint {
		uint8_t lobbyId = 0;
		size_t playerIndex = 0;
		std::shared_ptr<ITransport> transport;
	};

	//! Milliseconds between simulation ticks. The game runs at 50 ticks/second at speed 1.
	inline float simulationTickMs(float speed)
	{
		return speed > 0.f ? 20.f / speed : 20.f;
	}

	//! One match, every peer symmetric. Packets ride on whatever ITransport each peer was given.
	class MYDLL_API Connection : public IGameConnection {
	public:
		static constexpr float PEER_TIMEOUT = 10;

		Connection(std::vector<PeerEndpoint> peers, size_t localIndex, float speed);
		~Connection() override;

		void update();
		//! Loading finished. Sends GAME_READY. The timeout does not run before this.
		void notifyLoaded();
		//! A lobby PLAYER_LEFT. A peer of the running match is surrendered. Anyone else is ignored.
		void peerLeft(uint8_t lobbyId);

		void send(const TickInput &tick) override;
		std::list<TickInput> receive(size_t playerIndex) override;
		[[nodiscard]] std::optional<uint32_t> quitIndex(size_t playerIndex) const override;
		void timeSync(size_t playerIndex, int64_t diffUs, uint32_t tick) override;
		void reportChecksum(uint32_t tick, uint64_t checksum) override;
		void quit(uint32_t lastTick) override;
		[[nodiscard]] std::optional<DelayChange> pendingDelayChange() const override;
		void noteConfirmedTick(uint32_t tick) override;
		void markDelayApplied() override;
		//! Tests override the measured RTT so a delay change can be forced.
		void forceRtt(uint32_t rttMs);
		void clearForcedRtt();

		struct LinkStatus {
			size_t playerIndex = 0;
			std::string path;
			float rttMs = -1.f;
		};

		struct PeerSync {
			size_t playerIndex = 0;
			uint32_t tick = 0;
			bool haveChecksum = false;
			uint64_t checksum = 0;
		};

		struct SyncStatus {
			bool desynced = false;
			uint32_t tick = 0;
			uint64_t localChecksum = 0;
			size_t localIndex = 0;
			std::vector<PeerSync> peers;
		};

		[[nodiscard]] Phase phase() const;
		[[nodiscard]] uint32_t delayTicks() const;
		[[nodiscard]] size_t localIndex() const;
		[[nodiscard]] bool aborted() const;
		//! True once a local quit has been acknowledged, given up on, or the match was aborted.
		[[nodiscard]] bool lingerDone() const;
		[[nodiscard]] std::vector<LinkStatus> linkStatus() const;
		[[nodiscard]] bool desynced() const;
		[[nodiscard]] SyncStatus syncStatus() const;
		//! Fired when a later checksum tick matches every peer still in the match.
		std::function<void ()> onSyncRestored;

	private:
		struct Peer {
			uint8_t lobbyId = 0;
			size_t playerIndex = 0;
			std::shared_ptr<ITransport> transport;
			bool ready = false;
			bool readySeen = false;
			bool quitAcked = false;
			sf::Clock idle;
			int pongs = 0;
			uint32_t worstRtt = 0;
			std::deque<uint32_t> rttWindow;
			bool haveDelay = false;
			uint32_t reportedRtt = 0;
			bool quit = false;
			//! Dropped out of the match. The next receive yields one surrender, then empty ticks.
			bool left = false;
			bool surrenderQueued = false;
			uint32_t quitTick = 0;
			uint32_t ackedByThem = 0;
			uint32_t nextInput = 1;
			std::map<uint32_t, std::vector<uint8_t>> incoming;
			std::list<TickInput> inputs;
			std::map<uint32_t, sf::Clock> sentPings;
			std::map<uint32_t, uint64_t> pendingChecksums;
			std::map<uint32_t, uint64_t> checksums;
		};

		void _handlePacket(Peer &peer, const ProtoGame::PacketGameReady &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoGame::PacketDelay &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoGame::PacketGameInput &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoGame::PacketSyncTest &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoGame::PacketDesyncDetected &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoGame::PacketGameQuit &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoGame::PacketGameQuitAck &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoGame::PacketTimeSync &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoGame::Packet &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoCommon::PacketPing &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoCommon::PacketPong &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoCommon::PacketError &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoCommon::PacketQuit &packet, size_t size);
		void _handlePacket(Peer &peer, const ProtoCommon::Packet &packet, size_t size);

		template<typename T, typename ...Args>
		void _send(Peer &remote, Args &&... args)
		{
			T packet = T(args...);

			this->_send(remote, &packet, sizeof(packet));
		}
		void _send(Peer &peer, const void *data, size_t size);
		void _sendPings();
		void _beginMeasure();
		void _finishMeasure();
		void _tryRun();
		[[nodiscard]] uint32_t _delayFromRtt(uint32_t maxRtt) const;
		[[nodiscard]] uint32_t _matchRtt() const;
		void _refreshLocalWorst();
		void _noteRunningRtt(Peer &peer, uint32_t rtt);
		void _gossipDelay();
		void _adoptDelayChange(uint32_t changeTick, uint32_t nextDelay);
		void _considerDelay();
		void _checkReady();
		void _abort(const std::string &reason);
		void _markLeft(Peer &peer);
		void _desync(uint32_t tick, uint64_t computed, uint64_t received);
		void _dispatch(Peer &peer, const char *data, size_t size);
		void _handleInput(Peer &peer, const ProtoGame::PacketGameInput &packet, size_t size);
		void _flushIncoming(Peer &peer);
		void _sendUnacked(Peer &peer);
		void _resendReady();
		void _resendDelay();
		void _resendQuit();
		void _checkLinger();
		void _noteProgress(Peer &peer);
		Peer &_peer(size_t playerIndex);
		const Peer &_peer(size_t playerIndex) const;
		void _compareChecksum(uint32_t tick, uint64_t theirs);
		void _tryRestore(uint32_t tick);
		void _notePeerChecksum(Peer &peer, uint32_t tick, uint64_t checksum);

		std::vector<Peer> _peers;
		size_t _localIndex;
		float _speed;
		Phase _phase = Phase::WaitingReady;
		bool _loaded = false;
		bool _aborted = false;
		bool _localQuit = false;
		bool _desynced = false;
		uint32_t _desyncTick = 0;
		uint32_t _restoredTick = 0;
		uint32_t _syncTick = 0;
		uint64_t _localChecksum = 0;
		int _measurePings = 0;
		uint32_t _pingSeq = 1;
		uint32_t _localWorst = 0;
		uint32_t _delayTicks = 0;
		uint32_t _nextLocal = 1;
		uint32_t _confirmedTick = 0;
		uint32_t _holdTarget = 0;
		uint32_t _changeTick = 0;
		uint32_t _pendingDelay = 0;
		uint32_t _forcedRtt = 0;
		bool _holding = false;
		bool _cooling = false;
		bool _forcingRtt = false;
		sf::Clock _measureClock;
		sf::Clock _keepalive;
		sf::Clock _readyClock;
		sf::Clock _delayClock;
		sf::Clock _holdClock;
		sf::Clock _coolClock;
		sf::Clock _quitClock;
		sf::Clock _quitResend;
		bool _lingerFinished = false;
		uint32_t _quitTick = 0;
		std::deque<std::pair<uint32_t, uint64_t>> _recentChecksums;
		std::vector<std::optional<std::vector<uint8_t>>> _outgoing;
		std::map<uint32_t, uint64_t> _checksums;
		std::vector<char> _buffer;
	};
}


#endif //MIXRTS_NET_GAME_CONNECTION_HPP
