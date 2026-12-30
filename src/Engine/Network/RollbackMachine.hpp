//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_ROLLBACKMACHINE_HPP
#define MIXRTS_ROLLBACKMACHINE_HPP


#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <vector>
#include <SFML/System/Clock.hpp>
#include "Data/GameManager.hpp"
#include "Data/Replay.hpp"
#include "Network/Game/IGameConnection.hpp"
#include "Network/Inputs/ITickInput.hpp"

namespace Netplay
{
	constexpr uint32_t MAX_ROLLBACK = 20;
#ifdef _DEBUG
	constexpr uint32_t CHECKSUM_INTERVAL = 1;
#else
	constexpr uint32_t CHECKSUM_INTERVAL = 150;
#endif
	constexpr int DIFF_TIME_NB_AVG = 10;

	struct IRollbackSimulation {
		virtual ~IRollbackSimulation() = default;
		virtual uint64_t tick() const = 0;
		virtual void save(GameManager::GameStateSnapshot &out) = 0;
		virtual void load(const GameManager::GameStateSnapshot &snapshot) = 0;
		virtual void step(const std::vector<std::vector<ReplayAction>> &inputs) = 0;
		virtual bool finished() const = 0;
	};

	class MYDLL_API RollbackMachine {
	public:
		enum class UpdateStatus {
			GameEnded,
			Ok,
			NoInputs
		};

		RollbackMachine(
			IRollbackSimulation &simulation,
			IGameConnection &connection,
			const std::vector<ITickInput *> &inputs,
			size_t localIndex,
			uint32_t delay,
			int64_t tickUs,
			bool prioritizeFps = false
		);
		~RollbackMachine();

		UpdateStatus update(int64_t elapsedUs);
		UpdateStatus syncTestUpdate();
		[[nodiscard]] uint64_t simulatedTick() const;
		[[nodiscard]] std::vector<std::vector<RecordedAction>> confirmedLog() const;
		//! Parallel to confirmedLog(). One input per confirmed tick, per player.
		[[nodiscard]] std::vector<std::vector<ReplayInput>> confirmedInputs() const;
		//! Milliseconds since the match started, one per confirmed tick.
		[[nodiscard]] std::vector<uint32_t> confirmedTimestamps() const;
		//! Match clock used for frame timestamps. When unset, the machine uses its own clock.
		std::function<uint32_t ()> now;
		//! State after the last tick confirmed for every player. Null when nothing has been confirmed.
		//! The tick on the snapshot is that confirmed tick. The bytes are the next entry's before-step
		//! snapshot when one is buffered, which depends only on confirmed ticks.
		[[nodiscard]] const GameManager::GameStateSnapshot *confirmedState() const;
		//! After-step snapshot of a checksum tick. Kept after the tick leaves the buffer so a later
		//! desync can still be written, including the checksum tick before it. Null once it has aged
		//! out, or for any other tick.
		[[nodiscard]] const GameManager::GameStateSnapshot *checksumState(uint32_t tick) const;
		//! Fired once per confirmed tick, in tick order, including a tick whose prediction was right.
		std::function<void (uint64_t tick, const std::vector<std::vector<ReplayAction>> &actions, uint64_t checksum)> onConfirmed;
		//! Latest sample, then the average, as (mine, opponent) for the peer we are slowing down for.
		[[nodiscard]] std::pair<int64_t, int64_t> getLastDelayTimes() const;
		[[nodiscard]] std::pair<int64_t, int64_t> getLastAvgDelayTimes() const;
		[[nodiscard]] size_t getBufferSize() const;
		[[nodiscard]] size_t getMaxBufferSize() const;
		//! Clock scale from the last update. 1 is full speed. Always 1 when prioritize FPS is off.
		[[nodiscard]] float getPace() const;

	private:
		struct InputData {
			bool predicted = false;
			ReplayInput input;
			std::vector<ReplayAction> actions;
		};

		struct RollbackData {
			sf::Clock clock;
			std::vector<InputData> inputs;
			GameManager::GameStateSnapshot state;
			uint64_t checksum = 0;
			uint64_t tick = 0;
			uint32_t timestampMs = 0;
			bool logged = false;
		};

		struct PeerClock {
			std::deque<int64_t> mine;
			std::deque<int64_t> theirs;
			std::deque<sf::Clock> early;
		};

		void _consume(RollbackData &data, size_t player);
		bool _apply(RollbackData &data);
		void _applyDelayChange();
		[[nodiscard]] bool _delayChangeReady();
		bool _checkPredictedInputs();
		bool _blocked() const;
		void _logConfirmed();
		void _popConfirmed();
		[[nodiscard]] const GameManager::GameStateSnapshot *_stateAfter(std::list<RollbackData>::iterator it);
		void _onInputReceived(size_t player, uint32_t index);
		void _onTimeSync(size_t player, int64_t diffUs);
		void _emitEarly(uint64_t tick);
		[[nodiscard]] int64_t _adjustment() const;
		//! 1 up to the soft lead, then down to 0 at the lead limit.
		[[nodiscard]] float _pace() const;
		void _push(std::deque<int64_t> &samples, int64_t value);
		[[nodiscard]] static int64_t _average(const std::deque<int64_t> &samples);
		[[nodiscard]] static bool _same(const std::vector<ReplayAction> &left, const std::vector<ReplayAction> &right);
		[[nodiscard]] uint32_t _now() const;
		[[nodiscard]] const PeerClock *_trackedPeer() const;

		IRollbackSimulation &_sim;
		IGameConnection &_net;
		std::vector<ITickInput *> _inputs;
		size_t _localIndex;
		uint32_t _delay;
		uint32_t _catchUp = 0;
		int64_t _tickUs;
		int64_t _frameTimer = 0;
		bool _prioritizeFps = false;
		//! Lead, in predicted ticks, where the clock starts to slow down.
		size_t _softLead = 0;
		//! Lead where no new tick runs until the missing inputs arrive.
		size_t _leadLimit = 0;
		float _paceValue = 1.f;
		std::list<RollbackData> _savedData;
		std::map<size_t, PeerClock> _clocks;
		std::vector<std::vector<RecordedAction>> _log;
		std::vector<std::vector<ReplayInput>> _inputLog;
		std::vector<ReplayInput> _lastInput;
		std::vector<uint32_t> _timestamps;
		sf::Clock _clock;
		//! After-step snapshot of the most recently applied tick. Replaced on every step.
		std::optional<GameManager::GameStateSnapshot> _lastApplied;
		//! After-step snapshot of the last tick confirmed for every player.
		std::optional<GameManager::GameStateSnapshot> _confirmedSnapshot;
		//! After-step snapshots of recent checksum ticks, oldest first.
		std::map<uint32_t, GameManager::GameStateSnapshot> _checksumStates;
	};
}


#endif //MIXRTS_ROLLBACKMACHINE_HPP
