//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_ROLLBACKMACHINE_HPP
#define MIXRTS_ROLLBACKMACHINE_HPP


#include <cstdint>
#include <deque>
#include <list>
#include <map>
#include <vector>
#include <SFML/System/Clock.hpp>
#include "Data/GameManager.hpp"
#include "Data/Replay.hpp"
#include "Network/Game/IGameConnection.hpp"
#include "Network/Inputs/ITickInput.hpp"

namespace Netplay
{
	constexpr uint32_t MAX_ROLLBACK = 20;
	constexpr uint32_t CHECKSUM_INTERVAL = 20;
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
			int64_t tickUs
		);
		~RollbackMachine();

		UpdateStatus update(int64_t elapsedUs);
		UpdateStatus syncTestUpdate();
		[[nodiscard]] uint64_t simulatedTick() const;
		[[nodiscard]] std::vector<std::vector<RecordedAction>> confirmedLog() const;
		//! Latest sample, then the average, as (mine, opponent) for the peer we are slowing down for.
		[[nodiscard]] std::pair<int64_t, int64_t> getLastDelayTimes() const;
		[[nodiscard]] std::pair<int64_t, int64_t> getLastAvgDelayTimes() const;
		[[nodiscard]] size_t getBufferSize() const;
		[[nodiscard]] size_t getMaxBufferSize() const;

	private:
		struct InputData {
			bool predicted = false;
			std::vector<ReplayAction> actions;
		};

		struct RollbackData {
			sf::Clock clock;
			std::vector<InputData> inputs;
			GameManager::GameStateSnapshot state;
			uint64_t checksum = 0;
			uint64_t tick = 0;
			bool logged = false;
		};

		struct PeerClock {
			std::deque<int64_t> mine;
			std::deque<int64_t> theirs;
			std::deque<sf::Clock> early;
		};

		void _consume(RollbackData &data, size_t player);
		bool _apply(RollbackData &data);
		bool _checkPredictedInputs();
		bool _blocked() const;
		void _noteConfirmed(RollbackData &data);
		void _popConfirmed();
		void _onInputReceived(size_t player, uint32_t index);
		void _onTimeSync(size_t player, int64_t diffUs);
		void _emitEarly(uint64_t tick);
		[[nodiscard]] int64_t _adjustment() const;
		void _push(std::deque<int64_t> &samples, int64_t value);
		[[nodiscard]] static int64_t _average(const std::deque<int64_t> &samples);
		[[nodiscard]] static bool _same(const std::vector<ReplayAction> &left, const std::vector<ReplayAction> &right);
		[[nodiscard]] const PeerClock *_trackedPeer() const;

		IRollbackSimulation &_sim;
		IGameConnection &_net;
		std::vector<ITickInput *> _inputs;
		size_t _localIndex;
		uint32_t _delay;
		int64_t _tickUs;
		int64_t _frameTimer = 0;
		std::list<RollbackData> _savedData;
		std::map<size_t, PeerClock> _clocks;
		std::vector<std::vector<RecordedAction>> _log;
	};
}


#endif //MIXRTS_ROLLBACKMACHINE_HPP
