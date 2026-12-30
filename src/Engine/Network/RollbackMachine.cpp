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

		//! Long enough for a late SYNC_TEST. Older checksum ticks are dropped.
		constexpr size_t CHECKSUM_STATES_KEPT = 16;
		//! One more than the checksum window, so the frame before a retained tick is still there to save.
		constexpr size_t CHECKSUM_STATES_WITH_PREVIOUS = CHECKSUM_STATES_KEPT + 1;
		//! Game time one frame may simulate when prioritize FPS is on. speed * 1.5 ticks.
		constexpr int64_t FRAME_CAP_US = 30000;
	}

	RollbackMachine::RollbackMachine(
		IRollbackSimulation &simulation,
		IGameConnection &connection,
		const std::vector<ITickInput *> &inputs,
		size_t localIndex,
		uint32_t delay,
		int64_t tickUs,
		bool prioritizeFps
	) :
		_sim(simulation),
		_net(connection),
		_inputs(inputs),
		_localIndex(localIndex),
		_delay(delay),
		_tickUs(tickUs),
		_prioritizeFps(prioritizeFps),
		_log(inputs.size()),
		_inputLog(inputs.size()),
		_lastInput(inputs.size())
	{
		assert_exp(this->_tickUs > 0);
		assert_exp(this->_localIndex < this->_inputs.size());
		// One frame of capped game time, plus a tick of slack for inputs that arrive in bursts.
		this->_softLead = static_cast<size_t>((FRAME_CAP_US + this->_tickUs - 1) / this->_tickUs) + 1;
		if (this->_softLead > 10)
			this->_softLead = 10;
		this->_leadLimit = this->_softLead * 2;
		if (this->_leadLimit > 15)
			this->_leadLimit = 15;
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
		auto strip = [](const std::vector<ReplayAction> &actions) {
			std::vector<ReplayAction> kept;

			kept.reserve(actions.size());
			for (const ReplayAction &action : actions) {
				if (isRawInputAction(action))
					continue;
				// A remote resize or scale change is local display state. It must not roll the match back.
				if (std::holds_alternative<ScreenSizeChanged>(action) || std::holds_alternative<SettingsChanged>(action))
					continue;
				kept.push_back(action);
			}
			return kept;
		};

		return ReplayData::encodeTickActions(strip(left)) == ReplayData::encodeTickActions(strip(right));
	}

	uint32_t RollbackMachine::_now() const
	{
		if (this->now)
			return this->now();
		int64_t ms = this->_clock.getElapsedTime().asMilliseconds();

		if (ms < 0)
			return 0;
		if (ms > UINT32_MAX)
			return UINT32_MAX;
		return static_cast<uint32_t>(ms);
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
		data.inputs[player].input = input.getInput();
		data.inputs[player].predicted = false;
		this->_lastInput[player] = data.inputs[player].input;
	}

	void RollbackMachine::_logConfirmed()
	{
		// Predicted ticks are always a suffix, so the front of the buffer is the tick order.
		auto last = this->_savedData.end();

		for (auto it = this->_savedData.begin(); it != this->_savedData.end(); ++it) {
			bool predicted = false;

			for (const InputData &input : it->inputs)
				predicted |= input.predicted;
			if (predicted)
				break;
			last = it;
			if (it->logged)
				continue;
			it->logged = true;
			assert_exp(it->tick <= UINT32_MAX);

			std::vector<std::vector<ReplayAction>> actions;

			actions.reserve(it->inputs.size());
			this->_timestamps.push_back(it->timestampMs);
			for (size_t player = 0; player < it->inputs.size(); player++) {
				actions.push_back(it->inputs[player].actions);
				this->_inputLog[player].push_back(it->inputs[player].input);
				for (const ReplayAction &action : it->inputs[player].actions)
					this->_log[player].push_back(RecordedAction{static_cast<uint32_t>(it->tick), action});
			}
			if (it->tick % CHECKSUM_INTERVAL == 0) {
				const GameManager::GameStateSnapshot *after = this->_stateAfter(it);

				assert_msg(after, "Confirmed tick " + std::to_string(it->tick) + " has no after-step snapshot");
				assert_eq(after->tick, it->tick);
				this->_checksumStates[static_cast<uint32_t>(it->tick)] = *after;
				while (this->_checksumStates.size() > CHECKSUM_STATES_WITH_PREVIOUS)
					this->_checksumStates.erase(this->_checksumStates.begin());
				this->_net.reportChecksum(static_cast<uint32_t>(it->tick), it->checksum);
			}
			if (this->onConfirmed)
				this->onConfirmed(it->tick, actions, it->checksum);
		}
		if (last == this->_savedData.end())
			return;
		this->_net.noteConfirmedTick(static_cast<uint32_t>(last->tick));

		auto next = std::next(last);

		// The next entry was saved before it stepped, so it is this tick's result.
		// The newest tick has no follower: its result is the last snapshot applied.
		if (next != this->_savedData.end())
			this->_confirmedSnapshot = next->state;
		else
			this->_confirmedSnapshot = this->_lastApplied;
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
		this->_lastApplied = std::move(after);
		return !this->_sim.finished();
	}

	void RollbackMachine::_applyDelayChange()
	{
		std::optional<IGameConnection::DelayChange> change = this->_net.pendingDelayChange();

		if (!change)
			return;
		if (this->_sim.tick() + 1 < change->tick)
			return;
		if (!this->_delayChangeReady())
			return;

		uint32_t previous = this->_delay;

		if (change->delay > previous) {
			uint32_t extra = change->delay - previous;

			for (ITickInput *input : this->_inputs)
				input->beginRepeat(extra);
		} else if (change->delay < previous)
			this->_catchUp = previous - change->delay;
		for (ITickInput *input : this->_inputs)
			input->setDelay(change->delay);
		this->_delay = change->delay;
		this->_net.markDelayApplied();
		game->logger.info(
			"Applied input delay " + std::to_string(previous) +
			" -> " + std::to_string(this->_delay) +
			" at tick " + std::to_string(change->tick)
		);
	}

	bool RollbackMachine::_delayChangeReady()
	{
		std::optional<IGameConnection::DelayChange> change = this->_net.pendingDelayChange();

		if (!change || change->delay >= this->_delay)
			return true;

		uint32_t extra = this->_delay - change->delay;

		for (ITickInput *input : this->_inputs)
			if (input->availableTicks() < extra)
				return false;
		return true;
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

	const GameManager::GameStateSnapshot *RollbackMachine::_stateAfter(std::list<RollbackData>::iterator it)
	{
		auto next = std::next(it);

		// The next entry was saved before it stepped, so its snapshot is this tick's result.
		if (next != this->_savedData.end() && next->state.tick == it->tick)
			return &next->state;
		if (this->_lastApplied && this->_lastApplied->tick == it->tick)
			return &*this->_lastApplied;
		return nullptr;
	}

	void RollbackMachine::_popConfirmed()
	{
		this->_logConfirmed();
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

	float RollbackMachine::_pace() const
	{
		size_t lead = this->getBufferSize();

		if (lead <= this->_softLead)
			return 1.f;
		if (lead >= this->_leadLimit)
			return 0.f;
		return static_cast<float>(this->_leadLimit - lead) / static_cast<float>(this->_leadLimit - this->_softLead);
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
		if (this->_prioritizeFps) {
			// Inputs are normally resolved only when a tick is due. A peer paced down to 0
			// would otherwise never see its lead shrink, and would stay frozen.
			if (!this->_checkPredictedInputs()) {
				this->_logConfirmed();
				return UpdateStatus::GameEnded;
			}
			this->_popConfirmed();
		}
		if (this->_blocked())
			return UpdateStatus::NoInputs;
		if (this->_prioritizeFps) {
			this->_paceValue = this->_pace();

			int64_t fed = static_cast<int64_t>(static_cast<double>(elapsedUs) * this->_paceValue) + this->_adjustment();

			if (fed > FRAME_CAP_US)
				fed = FRAME_CAP_US;
			this->_frameTimer += fed;
		} else {
			this->_paceValue = 1.f;
			this->_frameTimer += elapsedUs;
			this->_frameTimer += this->_adjustment();
		}

		bool stepped = false;

		while (this->_frameTimer >= this->_tickUs || this->_catchUp > 0) {
			if (this->_blocked()) {
				if (this->_prioritizeFps && this->_frameTimer >= this->_tickUs)
					this->_frameTimer = this->_tickUs - 1;
				return UpdateStatus::Ok;
			}
			if (this->_catchUp == 0 && this->_prioritizeFps && this->getBufferSize() >= this->_leadLimit) {
				if (this->_frameTimer >= this->_tickUs)
					this->_frameTimer = this->_tickUs - 1;
				break;
			}
			if (!this->_checkPredictedInputs()) {
				this->_logConfirmed();
				return UpdateStatus::GameEnded;
			}
			if (stepped) {
				for (ITickInput *input : this->_inputs)
					input->topUp();
				if (this->_blocked()) {
					if (this->_prioritizeFps && this->_frameTimer >= this->_tickUs)
						this->_frameTimer = this->_tickUs - 1;
					return UpdateStatus::Ok;
				}
			}
			this->_applyDelayChange();
			if (this->_net.pendingDelayChange() && this->_sim.tick() + 1 >= this->_net.pendingDelayChange()->tick && !this->_delayChangeReady())
				return UpdateStatus::Ok;
			if (this->_catchUp > 0) {
				for (ITickInput *input : this->_inputs)
					if (!input->hasInputs())
						return UpdateStatus::Ok;
			}

			uint64_t next = this->_sim.tick() + 1;

			this->_emitEarly(next);

			RollbackData data;

			data.clock.restart();
			data.inputs.resize(this->_inputs.size());
			data.timestampMs = this->_now();
			for (size_t player = 0; player < this->_inputs.size(); player++) {
				if (this->_inputs[player]->hasInputs())
					this->_consume(data, player);
				else {
					data.inputs[player].predicted = true;
					data.inputs[player].input = this->_lastInput[player];
				}
			}
			this->_sim.save(data.state);
			if (!this->_apply(data)) {
				this->_savedData.push_back(std::move(data));
				this->_logConfirmed();
				return UpdateStatus::GameEnded;
			}
			this->_savedData.push_back(std::move(data));
			this->_popConfirmed();
			if (this->_catchUp > 0)
				this->_catchUp--;
			else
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

	std::vector<std::vector<ReplayInput>> RollbackMachine::confirmedInputs() const
	{
		return this->_inputLog;
	}

	std::vector<uint32_t> RollbackMachine::confirmedTimestamps() const
	{
		return this->_timestamps;
	}

	const GameManager::GameStateSnapshot *RollbackMachine::confirmedState() const
	{
		if (!this->_confirmedSnapshot)
			return nullptr;
		return &*this->_confirmedSnapshot;
	}

	const GameManager::GameStateSnapshot *RollbackMachine::checksumState(uint32_t tick) const
	{
		auto it = this->_checksumStates.find(tick);

		if (it == this->_checksumStates.end())
			return nullptr;
		return &it->second;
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

	float RollbackMachine::getPace() const
	{
		return this->_paceValue;
	}
}
