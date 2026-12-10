//
// Created by PinkySmile on 29/11/2026.
//

#include <algorithm>
#include "RollbackMachine.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"

namespace Netplay
{
	namespace {
		int64_t clampSetback(int64_t value, int64_t limit)
		{
			if (value > limit)
				return limit;
			if (value < -limit)
				return -limit;
			return value;
		}
	}

	RollbackMachine::RollbackMachine(
		IRollbackSimulation &simulation,
		IGameConnection &connection,
		const std::vector<ITickInput *> &inputs,
		size_t localIndex,
		uint32_t delay,
		int64_t tickUs
	) :
		_sim(simulation),
		_net(connection),
		_inputs(inputs),
		_localIndex(localIndex),
		_delay(delay),
		_tickUs(tickUs),
		_log(inputs.size())
	{
		assert_exp(this->_tickUs > 0);
		assert_exp(this->_localIndex < this->_inputs.size());
		for (ITickInput *input : this->_inputs)
			assert_exp(input);
		this->_net.onInputReceived = [this](size_t player, uint32_t index) {
			this->_onInputReceived(player, index);
		};
		this->_net.onTimeSync = [this](size_t player, uint32_t, int64_t diff) {
			this->_onTimeSync(player, diff);
		};
		for (size_t player = 0; player < this->_inputs.size(); player++) {
			if (player == this->_localIndex)
				continue;
			this->_clocks.emplace(player, PeerClock{});
			for (uint32_t i = 0; i < this->_delay; i++)
				this->_net.timeSync(player, 0, i);
		}
	}

	RollbackMachine::~RollbackMachine()
	{
		this->_net.onInputReceived = nullptr;
		this->_net.onTimeSync = nullptr;
	}

	bool RollbackMachine::_same(const std::vector<ReplayAction> &left, const std::vector<ReplayAction> &right)
	{
		return ReplayData::encodeTickActions(left) == ReplayData::encodeTickActions(right);
	}

	void RollbackMachine::_push(std::deque<int64_t> &samples, int64_t value)
	{
		if (samples.size() >= DIFF_TIME_NB_AVG)
			samples.pop_front();
		samples.push_back(value);
	}

	int64_t RollbackMachine::_average(const std::deque<int64_t> &samples)
	{
		if (samples.empty())
			return 0;

		int64_t sum = 0;

		for (int64_t sample : samples)
			sum += sample;
		return sum / static_cast<int64_t>(samples.size());
	}

	void RollbackMachine::_consume(RollbackData &data, size_t player)
	{
		ITickInput &input = *this->_inputs[player];

		assert_exp(input.hasInputs());
		input.update();
		data.inputs[player].actions = input.getActions();
		data.inputs[player].predicted = false;
	}

	void RollbackMachine::_noteConfirmed(RollbackData &data)
	{
		if (data.logged)
			return;
		for (const InputData &input : data.inputs)
			if (input.predicted)
				return;
		data.logged = true;
		assert_exp(data.tick <= UINT32_MAX);
		for (size_t player = 0; player < data.inputs.size(); player++)
			for (const ReplayAction &action : data.inputs[player].actions)
				this->_log[player].push_back(RecordedAction{static_cast<uint32_t>(data.tick), action});
		if (data.tick % CHECKSUM_INTERVAL == 0)
			this->_net.reportChecksum(static_cast<uint32_t>(data.tick), data.checksum);
	}

	bool RollbackMachine::_apply(RollbackData &data)
	{
		std::vector<std::vector<ReplayAction>> inputs;

		inputs.reserve(data.inputs.size());
		for (const InputData &input : data.inputs)
			inputs.push_back(input.actions);
		this->_sim.step(inputs);

		GameManager::GameStateSnapshot after;

		this->_sim.save(after);
		data.tick = after.tick;
		data.checksum = after.checksum;
		this->_noteConfirmed(data);
		return !this->_sim.finished();
	}

	bool RollbackMachine::_blocked() const
	{
		if (this->_savedData.size() < MAX_ROLLBACK)
			return false;

		const RollbackData &front = this->_savedData.front();

		for (size_t player = 0; player < front.inputs.size(); player++)
			if (front.inputs[player].predicted && !this->_inputs[player]->hasInputs())
				return true;
		return false;
	}

	bool RollbackMachine::_checkPredictedInputs()
	{
		if (this->_savedData.empty())
			return true;

		auto it = this->_savedData.begin();

		while (true) {
			bool different = false;
			bool waiting = false;

			for (size_t player = 0; player < it->inputs.size(); player++) {
				if (!it->inputs[player].predicted)
					continue;
				// Each player's orders are their own queue. A player still waiting must keep this
				// frame predicted, and the walk stops here so a later frame cannot take that order.
				if (!this->_inputs[player]->hasInputs()) {
					waiting = true;
					continue;
				}

				std::vector<ReplayAction> previous = it->inputs[player].actions;

				this->_consume(*it, player);
				if (!this->_same(previous, it->inputs[player].actions))
					different = true;
			}
			if (different)
				break;
			if (waiting)
				return true;
			++it;
			if (it == this->_savedData.end())
				return true;
		}

		this->_sim.load(it->state);

		bool save = false;
		size_t rolled = 0;

		while (it != this->_savedData.end()) {
			for (size_t player = 0; player < it->inputs.size(); player++)
				if (it->inputs[player].predicted && this->_inputs[player]->hasInputs())
					this->_consume(*it, player);
			if (save)
				this->_sim.save(it->state);
			if (!this->_apply(*it))
				return false;
			save = true;
			rolled++;
			++it;
		}
		if (game)
			game->logger.info("Rolled back " + std::to_string(rolled) + " ticks");
		return true;
	}

	void RollbackMachine::_popConfirmed()
	{
		while (this->_savedData.size() > 1) {
			bool predicted = false;

			for (const InputData &input : this->_savedData.front().inputs)
				predicted |= input.predicted;
			if (predicted)
				break;
			this->_savedData.pop_front();
		}
	}

	void RollbackMachine::_onInputReceived(size_t player, uint32_t index)
	{
		if (player == this->_localIndex)
			return;

		uint64_t target = static_cast<uint64_t>(index) + this->_delay;
		PeerClock &clock = this->_clocks[player];

		for (RollbackData &data : this->_savedData) {
			if (data.tick != target)
				continue;

			int64_t us = data.clock.getElapsedTime().asMicroseconds();

			this->_push(clock.mine, us);
			this->_net.timeSync(player, us, static_cast<uint32_t>(target));
			return;
		}
		clock.early.emplace_back();
	}

	void RollbackMachine::_onTimeSync(size_t player, int64_t diffUs)
	{
		if (player == this->_localIndex)
			return;
		this->_push(this->_clocks[player].theirs, diffUs);
	}

	void RollbackMachine::_emitEarly(uint64_t tick)
	{
		if (tick <= this->_delay)
			return;
		for (auto &[player, clock] : this->_clocks) {
			if (clock.early.empty())
				continue;

			int64_t us = clock.early.front().getElapsedTime().asMicroseconds();

			clock.early.pop_front();
			this->_push(clock.mine, -us);
			this->_net.timeSync(player, -us, static_cast<uint32_t>(tick));
		}
	}

	int64_t RollbackMachine::_adjustment() const
	{
		int64_t limit = this->_tickUs / 16;
		int64_t best = 0;
		bool any = false;

		if (limit < 1)
			limit = 1;
		for (const auto &[player, clock] : this->_clocks) {
			(void)player;
			if (clock.mine.empty() && clock.theirs.empty())
				continue;

			int64_t adj = clampSetback((this->_average(clock.theirs) - this->_average(clock.mine)) / 4, limit);

			if (!any || adj < best)
				best = adj;
			any = true;
		}
		return any ? best : 0;
	}

	const RollbackMachine::PeerClock *RollbackMachine::_trackedPeer() const
	{
		const PeerClock *tracked = nullptr;
		int64_t worst = 0;

		for (const auto &[player, clock] : this->_clocks) {
			(void)player;

			int64_t delta = this->_average(clock.theirs) - this->_average(clock.mine);

			if (delta < 0)
				delta = -delta;
			if (!tracked || delta >= worst) {
				tracked = &clock;
				worst = delta;
			}
		}
		return tracked;
	}

	RollbackMachine::UpdateStatus RollbackMachine::update(int64_t elapsedUs)
	{
		for (ITickInput *input : this->_inputs)
			input->topUp();
		if (this->_blocked())
			return UpdateStatus::NoInputs;
		this->_frameTimer += elapsedUs;
		this->_frameTimer += this->_adjustment();

		bool stepped = false;

		while (this->_frameTimer >= this->_tickUs) {
			if (this->_blocked())
				return UpdateStatus::Ok;
			if (!this->_checkPredictedInputs())
				return UpdateStatus::GameEnded;
			if (stepped) {
				for (ITickInput *input : this->_inputs)
					input->topUp();
				if (this->_blocked())
					return UpdateStatus::Ok;
			}

			uint64_t next = this->_sim.tick() + 1;

			this->_emitEarly(next);

			RollbackData data;

			data.clock.restart();
			data.inputs.resize(this->_inputs.size());
			for (size_t player = 0; player < this->_inputs.size(); player++) {
				if (this->_inputs[player]->hasInputs())
					this->_consume(data, player);
				else
					data.inputs[player].predicted = true;
			}
			this->_sim.save(data.state);
			if (!this->_apply(data)) {
				this->_savedData.push_back(std::move(data));
				return UpdateStatus::GameEnded;
			}
			this->_savedData.push_back(std::move(data));
			this->_popConfirmed();
			this->_frameTimer -= this->_tickUs;
			stepped = true;
		}
		return stepped ? UpdateStatus::Ok : UpdateStatus::NoInputs;
	}

	RollbackMachine::UpdateStatus RollbackMachine::syncTestUpdate()
	{
		for (ITickInput *input : this->_inputs)
			input->topUp();

		GameManager::GameStateSnapshot before;

		this->_sim.save(before);

		std::vector<std::vector<ReplayAction>> inputs;

		for (ITickInput *input : this->_inputs) {
			assert_exp(input->hasInputs());
			input->update();
			inputs.push_back(input->getActions());
		}
		this->_sim.step(inputs);

		GameManager::GameStateSnapshot after;

		this->_sim.save(after);
		this->_sim.load(before);
		this->_sim.step(inputs);

		GameManager::GameStateSnapshot again;

		this->_sim.save(again);
		if (after.checksum != again.checksum || after.data.size() != again.data.size()) {
			size_t compared = std::min(after.data.size(), again.data.size());
			int shown = 0;

			game->logger.error(
				"syncTest tick " + std::to_string(after.tick) +
				" checksum " + std::to_string(after.checksum) + " then " + std::to_string(again.checksum) +
				" size " + std::to_string(after.data.size()) + " then " + std::to_string(again.data.size())
			);
			for (size_t i = 0; i < compared && shown < 16; i++) {
				if (after.data[i] == again.data[i])
					continue;
				game->logger.error(
					"syncTest byte " + std::to_string(i) +
					" " + std::to_string(static_cast<unsigned>(after.data[i])) +
					" then " + std::to_string(static_cast<unsigned>(again.data[i]))
				);
				shown++;
			}
			assert_msg(false, "syncTest diverged at tick " + std::to_string(after.tick));
		}
		return this->_sim.finished() ? UpdateStatus::GameEnded : UpdateStatus::Ok;
	}

	uint64_t RollbackMachine::simulatedTick() const
	{
		return this->_sim.tick();
	}

	std::vector<std::vector<RecordedAction>> RollbackMachine::confirmedLog() const
	{
		return this->_log;
	}

	std::pair<int64_t, int64_t> RollbackMachine::getLastDelayTimes() const
	{
		const PeerClock *clock = this->_trackedPeer();

		if (!clock)
			return {0, 0};
		return {
			clock->mine.empty() ? 0 : clock->mine.back(),
			clock->theirs.empty() ? 0 : clock->theirs.back()
		};
	}

	std::pair<int64_t, int64_t> RollbackMachine::getLastAvgDelayTimes() const
	{
		const PeerClock *clock = this->_trackedPeer();

		if (!clock)
			return {0, 0};
		return {this->_average(clock->mine), this->_average(clock->theirs)};
	}

	size_t RollbackMachine::getBufferSize() const
	{
		size_t predicted = 0;

		for (const RollbackData &data : this->_savedData)
			for (const InputData &input : data.inputs)
				if (input.predicted) {
					predicted++;
					break;
				}
		return predicted;
	}

	size_t RollbackMachine::getMaxBufferSize() const
	{
		return MAX_ROLLBACK;
	}
}
