//
// Created by PinkySmile on 29/11/2026.
//

#include <algorithm>
#include <optional>
#include "RollbackMachine.hpp"
#include "Resources/Game.hpp"

namespace Netplay
{
	RollbackMachine::RollbackMachine(IRollbackSimulation &simulation, IGameConnection &connection, size_t playerCount, size_t localIndex, uint32_t delayTicks) :
		_sim(simulation),
		_net(connection),
		_playerCount(playerCount),
		_local(localIndex),
		_delay(delayTicks),
		_slots(playerCount),
		_acked(playerCount, 0)
	{
		this->_net.onInputs = [this](size_t player, uint32_t tick, std::vector<ReplayAction> actions) {
			this->_receive(player, tick, std::move(actions));
		};
		this->_net.onAck = [this](size_t player, uint32_t tick) {
			if (player < this->_acked.size())
				this->_acked[player] = std::max(this->_acked[player], tick);
		};
		this->_net.onPeerQuit = [this](size_t player, uint32_t lastTick) {
			this->_peerQuit(player, lastTick);
		};
	}

	bool RollbackMachine::stopped() const
	{
		return this->_stopped;
	}

	void RollbackMachine::stop()
	{
		this->_stopped = true;
	}

	uint64_t RollbackMachine::simulatedTick() const
	{
		return this->_sim.tick();
	}

	RollbackMachine::Slot &RollbackMachine::_slot(size_t player, uint32_t tick)
	{
		std::vector<Slot> &row = this->_slots[player];

		if (row.size() <= tick)
			row.resize(tick + 1);
		return row[tick];
	}

	bool RollbackMachine::_confirmed(size_t player, uint32_t tick) const
	{
		const std::vector<Slot> &row = this->_slots[player];

		return tick < row.size() && row[tick].confirmed;
	}

	bool RollbackMachine::_allConfirmed(uint32_t tick) const
	{
		for (size_t player = 0; player < this->_playerCount; player++)
			if (!this->_confirmed(player, tick))
				return false;
		return true;
	}

	bool RollbackMachine::_same(const std::vector<ReplayAction> &left, const std::vector<ReplayAction> &right)
	{
		return ReplayData::encodeTickActions(left) == ReplayData::encodeTickActions(right);
	}

	bool RollbackMachine::_stalled() const
	{
		uint64_t sim = this->_sim.tick();

		if (sim == 0)
			return false;

		uint32_t oldest = 0;

		for (uint32_t tick = 1; tick <= sim; tick++) {
			if (!this->_allConfirmed(tick)) {
				oldest = tick;
				break;
			}
		}
		if (oldest == 0)
			return false;
		return sim + 1 - oldest >= MAX_ROLLBACK;
	}

	bool RollbackMachine::_throttled() const
	{
		bool any = false;
		uint32_t slowest = UINT32_MAX;

		for (size_t player = 0; player < this->_playerCount; player++) {
			if (player == this->_local || this->_quit.contains(player))
				continue;
			any = true;
			slowest = std::min(slowest, this->_acked[player]);
		}
		return any && this->_sim.tick() > slowest + this->_delay + 2;
	}

	void RollbackMachine::_maybeChecksum(uint32_t tick)
	{
		if (tick == 0 || tick % CHECKSUM_INTERVAL != 0 || !this->_allConfirmed(tick))
			return;
		if (!this->_reported.insert(tick).second)
			return;

		GameManager::GameStateSnapshot snapshot;

		this->_sim.save(snapshot);
		this->_net.reportChecksum(tick, snapshot.checksum);
	}

	void RollbackMachine::_step(uint32_t tick)
	{
		Snap snap;

		snap.tick = tick;
		this->_sim.save(snap.state);
		this->_snaps.push_back(std::move(snap));
		while (this->_snaps.size() > MAX_ROLLBACK)
			this->_snaps.pop_front();

		std::vector<std::vector<ReplayAction>> inputs(this->_playerCount);

		for (size_t player = 0; player < this->_playerCount; player++) {
			Slot &slot = this->_slot(player, tick);

			if (!slot.present) {
				bool left = this->_quit.contains(player) && tick > this->_quit.at(player);

				slot.present = true;
				slot.confirmed = player == this->_local || left;
				slot.predicted = !slot.confirmed;
			}
			inputs[player] = slot.actions;
		}
		this->_sim.step(inputs);
		this->_maybeChecksum(tick);
	}

	void RollbackMachine::_rollbackFrom(uint32_t tick)
	{
		uint32_t target = static_cast<uint32_t>(this->_sim.tick());
		std::optional<GameManager::GameStateSnapshot> state;

		for (const Snap &snap : this->_snaps)
			if (snap.tick == tick)
				state = snap.state;
		if (!state) {
			if (game)
				game->logger.error("Rollback snapshot for tick " + std::to_string(tick) + " is gone");
			this->_stopped = true;
			return;
		}
		if (game)
			game->logger.info("Rollback to tick " + std::to_string(tick));
		for (auto it = this->_reported.begin(); it != this->_reported.end(); ) {
			if (*it >= tick)
				it = this->_reported.erase(it);
			else
				++it;
		}
		this->_sim.load(*state);
		while (!this->_snaps.empty() && this->_snaps.back().tick >= tick)
			this->_snaps.pop_back();
		for (uint32_t cursor = tick; cursor <= target; cursor++)
			this->_step(cursor);
	}

	void RollbackMachine::_receive(size_t player, uint32_t tick, std::vector<ReplayAction> actions)
	{
		if (this->_stopped || player >= this->_playerCount || player == this->_local || tick == 0)
			return;

		Slot &slot = this->_slot(player, tick);
		bool stepped = this->_sim.tick() >= tick;
		bool same = slot.present && _same(slot.actions, actions);

		slot.actions = std::move(actions);
		slot.present = true;
		slot.confirmed = true;
		slot.predicted = false;
		if (stepped && !same)
			this->_rollbackFrom(tick);
	}

	void RollbackMachine::_peerQuit(size_t player, uint32_t lastTick)
	{
		if (player >= this->_playerCount)
			return;
		this->_quit[player] = lastTick;
		for (uint32_t tick = lastTick + 1; tick <= this->_sim.tick(); tick++) {
			Slot &slot = this->_slot(player, tick);

			if (slot.confirmed)
				continue;
			slot.actions.clear();
			slot.present = true;
			slot.confirmed = true;
			slot.predicted = false;
		}
	}

	AdvanceResult RollbackMachine::advance()
	{
		if (this->_stopped)
			return AdvanceResult::Stopped;
		// A stall or a throttle skips the slot entirely, so the input delay does not consume inputs that never run.
		if (this->_stalled())
			return AdvanceResult::Stalled;
		if (this->_throttled())
			return AdvanceResult::Throttled;

		this->_collected++;

		std::vector<ReplayAction> actions = this->pollLocal ? this->pollLocal() : std::vector<ReplayAction>{};
		Slot &local = this->_slot(this->_local, this->_collected);

		local.actions = std::move(actions);
		local.present = true;
		local.confirmed = true;
		local.predicted = false;
		this->_net.sendInputs(this->_collected, local.actions);
		if (this->_collected <= this->_delay)
			return AdvanceResult::Warmup;
		this->_step(this->_collected - this->_delay);
		if (this->_stopped)
			return AdvanceResult::Stopped;
		return AdvanceResult::Stepped;
	}

	std::vector<std::vector<RecordedAction>> RollbackMachine::confirmedLog() const
	{
		std::vector<std::vector<RecordedAction>> log(this->_playerCount);
		uint64_t last = this->_sim.tick();

		for (size_t player = 0; player < this->_playerCount; player++) {
			const std::vector<Slot> &row = this->_slots[player];

			for (uint32_t tick = 1; tick <= last && tick < row.size(); tick++) {
				const Slot &slot = row[tick];

				if (!slot.confirmed)
					continue;
				for (const ReplayAction &action : slot.actions)
					log[player].push_back(RecordedAction{tick, action});
			}
		}
		return log;
	}
}
