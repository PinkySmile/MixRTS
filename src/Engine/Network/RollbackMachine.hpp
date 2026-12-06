//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_ROLLBACKMACHINE_HPP
#define MIXRTS_ROLLBACKMACHINE_HPP


#include <cstdint>
#include <deque>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "Data/GameManager.hpp"
#include "Data/Replay.hpp"
#include "Network/Game/IGameConnection.hpp"

namespace Netplay
{
	constexpr uint32_t MAX_ROLLBACK = 20;
	constexpr uint32_t CHECKSUM_INTERVAL = 20;

	struct IRollbackSimulation {
		virtual ~IRollbackSimulation() = default;
		virtual uint64_t tick() const = 0;
		virtual void save(GameManager::GameStateSnapshot &out) = 0;
		virtual void load(const GameManager::GameStateSnapshot &snapshot) = 0;
		//! One entry per player. Called once per simulated tick.
		virtual void step(const std::vector<std::vector<ReplayAction>> &inputs) = 0;
	};

	enum class AdvanceResult {
		Stopped,
		Stalled,
		Throttled,
		Warmup,
		Stepped
	};

	class MYDLL_API RollbackMachine {
	public:
		//! Called once per real tick, never during a re-simulation. Returns this player's orders.
		std::function<std::vector<ReplayAction> ()> pollLocal;

		RollbackMachine(IRollbackSimulation &simulation, IGameConnection &connection, size_t playerCount, size_t localIndex, uint32_t delayTicks);

		AdvanceResult advance();
		void stop();

		[[nodiscard]] bool stopped() const;
		[[nodiscard]] uint64_t simulatedTick() const;
		//! Confirmed orders, sparse and tagged with the tick they belong to. This is the match replay.
		[[nodiscard]] std::vector<std::vector<RecordedAction>> confirmedLog() const;

	private:
		struct Slot {
			std::vector<ReplayAction> actions;
			bool present = false;
			bool confirmed = false;
			bool predicted = false;
		};
		struct Snap {
			uint32_t tick = 0;
			GameManager::GameStateSnapshot state;
		};

		Slot &_slot(size_t player, uint32_t tick);
		[[nodiscard]] bool _confirmed(size_t player, uint32_t tick) const;
		[[nodiscard]] bool _stalled() const;
		[[nodiscard]] bool _throttled() const;
		[[nodiscard]] bool _allConfirmed(uint32_t tick) const;
		void _receive(size_t player, uint32_t tick, std::vector<ReplayAction> actions);
		void _peerQuit(size_t player, uint32_t lastTick);
		void _rollbackFrom(uint32_t tick);
		void _step(uint32_t tick);
		void _maybeChecksum(uint32_t tick);
		[[nodiscard]] static bool _same(const std::vector<ReplayAction> &left, const std::vector<ReplayAction> &right);

		IRollbackSimulation &_sim;
		IGameConnection &_net;
		size_t _playerCount;
		size_t _local;
		uint32_t _delay;
		uint32_t _collected = 0;
		bool _stopped = false;
		std::vector<std::vector<Slot>> _slots;
		std::vector<uint32_t> _acked;
		std::unordered_map<size_t, uint32_t> _quit;
		std::deque<Snap> _snaps;
		std::unordered_set<uint32_t> _reported;
	};
}


#endif //MIXRTS_ROLLBACKMACHINE_HPP
