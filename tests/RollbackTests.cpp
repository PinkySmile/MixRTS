//
// Created by PinkySmile on 29/11/2026.
//

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <optional>
#include <vector>
#include <gtest/gtest.h>
#include "GameFixture.hpp"
#include "Data/Objects/GameObject.hpp"
#include "Data/Replay.hpp"
#include "Network/Game/GameManagerSimulation.hpp"
#include "Network/Inputs/DelayInput.hpp"
#include "Network/Inputs/ITickInput.hpp"
#include "Network/RollbackMachine.hpp"
#include "Resources/Assert.hpp"
#include "UI/RollbackCombinedUI.hpp"
#include "UI/UI.hpp"

namespace {
	uint64_t mixByte(uint64_t hash, uint8_t byte)
	{
		hash ^= byte;
		hash *= 0x100000001b3ull;
		return hash;
	}

	class FakeSim : public Netplay::IRollbackSimulation {
	public:
		uint64_t state = 1469598103934665603ull;
		uint64_t current = 0;
		int loads = 0;

		uint64_t tick() const override
		{
			return this->current;
		}

		void save(GameManager::GameStateSnapshot &out) override
		{
			out.data.resize(sizeof(this->state));
			std::memcpy(out.data.data(), &this->state, sizeof(this->state));
			out.tick = this->current;
			out.checksum = this->state;
		}

		void load(const GameManager::GameStateSnapshot &snapshot) override
		{
			this->loads++;
			std::memcpy(&this->state, snapshot.data.data(), sizeof(this->state));
			this->current = snapshot.tick;
		}

		void step(const std::vector<std::vector<ReplayAction>> &inputs) override
		{
			this->current++;
			for (size_t player = 0; player < inputs.size(); player++) {
				std::vector<uint8_t> bytes = ReplayData::encodeTickActions(inputs[player]);

				this->state = mixByte(this->state, static_cast<uint8_t>(player));
				for (uint8_t byte : bytes)
					this->state = mixByte(this->state, byte);
			}
		}

		bool finished() const override
		{
			return false;
		}
	};

	class FakeNet : public Netplay::IGameConnection {
	public:
		bool corrupt = false;
		std::map<size_t, std::optional<uint32_t>> quits;
		std::vector<std::pair<uint32_t, uint64_t>> checksums;
		std::vector<std::tuple<size_t, int64_t, uint32_t>> syncs;

		void send(const TickInput &) override
		{
		}

		std::list<TickInput> receive(size_t) override
		{
			return {};
		}

		std::optional<uint32_t> quitIndex(size_t player) const override
		{
			auto it = this->quits.find(player);

			if (it == this->quits.end())
				return std::nullopt;
			return it->second;
		}

		void timeSync(size_t player, int64_t diffUs, uint32_t tick) override
		{
			this->syncs.emplace_back(player, diffUs, tick);
		}

		void reportChecksum(uint32_t tick, uint64_t checksum) override
		{
			this->checksums.emplace_back(tick, checksum);
			if (this->corrupt && this->onDesync) {
				this->corrupt = false;
				this->onDesync(tick, checksum, checksum ^ 1);
			}
		}

		void quit(uint32_t) override
		{
		}
	};

	class LocalScript : public Netplay::ITickInput {
	public:
		explicit LocalScript(std::function<std::vector<ReplayAction> (uint32_t)> script) :
			_script(std::move(script))
		{
		}

		bool hasInputs() override
		{
			return true;
		}

		void update() override
		{
			this->_current = this->_script(this->_next++);
		}

		std::vector<ReplayAction> getActions() const override
		{
			return this->_current;
		}

	private:
		std::function<std::vector<ReplayAction> (uint32_t)> _script;
		uint32_t _next = 1;
		std::vector<ReplayAction> _current;
	};

	class RemoteScript : public Netplay::ITickInput {
	public:
		std::deque<std::vector<ReplayAction>> queued;
		bool quit = false;

		bool hasInputs() override
		{
			return this->quit || !this->queued.empty();
		}

		void update() override
		{
			assert_exp(this->hasInputs());
			if (this->queued.empty())
				this->_current.clear();
			else {
				this->_current = std::move(this->queued.front());
				this->queued.pop_front();
			}
		}

		std::vector<ReplayAction> getActions() const override
		{
			return this->_current;
		}

	private:
		std::vector<ReplayAction> _current;
	};

	std::vector<ReplayAction> scripted(uint32_t tick, size_t player)
	{
		if (player == 0 && tick == 3)
			return {UI::SurrenderEvent{false}};
		if (player == 1 && tick == 4)
			return {UI::SurrenderEvent{true}};
		return {};
	}

	struct Match {
		FakeSim sim;
		FakeNet net;
		LocalScript local;
		RemoteScript remote;
		std::vector<Netplay::ITickInput *> inputs;
		Netplay::RollbackMachine machine;

		explicit Match(std::function<std::vector<ReplayAction> (uint32_t)> script = [](uint32_t tick) { return scripted(tick, 0); }) :
			local(std::move(script)),
			inputs{&this->local, &this->remote},
			machine(this->sim, this->net, this->inputs, 0, 0, 50000)
		{
		}
	};

	std::optional<unsigned> objectIndex(const Player &player, const char *id)
	{
		for (const GameObject *object : player.state.myObjects)
			if (object->getId() == id)
				return object->index;
		return std::nullopt;
	}

	Vector2i objectPos(const Player &player, const char *id)
	{
		for (const GameObject *object : player.state.myObjects)
			if (object->getId() == id)
				return object->getPosition();
		return {};
	}
}

TEST(RollbackMachineTest, TickActionRoundTrip)
{
	std::vector<ReplayAction> actions{UI::SurrenderEvent{true}, UI::StopEvent{}};
	std::vector<uint8_t> bytes = ReplayData::encodeTickActions(actions);
	std::vector<ReplayAction> back = ReplayData::decodeTickActions(bytes.data(), bytes.size());

	ASSERT_EQ(back.size(), 2u);
	ASSERT_TRUE(std::holds_alternative<UI::SurrenderEvent>(back[0]));
	EXPECT_TRUE(std::get<UI::SurrenderEvent>(back[0]).left);
	EXPECT_TRUE(std::holds_alternative<UI::StopEvent>(back[1]));
}

TEST(RollbackMachineTest, DelayBufferPlaysEmptyTicksFirst)
{
	auto inner = std::make_unique<RemoteScript>();
	RemoteScript *remote = inner.get();
	Netplay::DelayInput delay(std::move(inner), 2);

	ASSERT_TRUE(delay.hasInputs());
	delay.update();
	EXPECT_TRUE(delay.getActions().empty());
	delay.update();
	EXPECT_TRUE(delay.getActions().empty());
	EXPECT_TRUE(remote->queued.empty());
	remote->queued.push_back({UI::SurrenderEvent{false}});
	remote->queued.push_back({UI::SurrenderEvent{true}});
	delay.topUp();
	delay.update();
	ASSERT_EQ(delay.getActions().size(), 1u);
	EXPECT_FALSE(std::get<UI::SurrenderEvent>(delay.getActions()[0]).left);
	delay.update();
	ASSERT_EQ(delay.getActions().size(), 1u);
	EXPECT_TRUE(std::get<UI::SurrenderEvent>(delay.getActions()[0]).left);
}

TEST(RollbackMachineTest, RaisingDelayRepeatsPreviousInput)
{
	auto inner = std::make_unique<RemoteScript>();
	RemoteScript *remote = inner.get();
	Netplay::DelayInput delay(std::move(inner), 1);

	remote->queued.push_back({UI::SurrenderEvent{false}});
	remote->queued.push_back({UI::SurrenderEvent{true}});
	remote->queued.push_back({UI::StopEvent{}});
	delay.topUp();
	delay.update();
	EXPECT_TRUE(delay.getActions().empty());
	delay.update();
	ASSERT_EQ(delay.getActions().size(), 1u);
	EXPECT_FALSE(std::get<UI::SurrenderEvent>(delay.getActions()[0]).left);

	delay.setDelay(2);
	delay.beginRepeat(1);
	delay.topUp();
	EXPECT_EQ(remote->queued.size(), 2u);
	delay.update();
	ASSERT_EQ(delay.getActions().size(), 1u);
	EXPECT_FALSE(std::get<UI::SurrenderEvent>(delay.getActions()[0]).left);
	EXPECT_EQ(remote->queued.size(), 2u);

	delay.topUp();
	delay.update();
	ASSERT_EQ(delay.getActions().size(), 1u);
	EXPECT_TRUE(std::get<UI::SurrenderEvent>(delay.getActions()[0]).left);
	EXPECT_EQ(delay.getDelay(), 2u);
}

TEST(RollbackMachineTest, LoweringDelayConsumesBufferedInputs)
{
	auto inner = std::make_unique<RemoteScript>();
	RemoteScript *remote = inner.get();
	Netplay::DelayInput delay(std::move(inner), 3);

	remote->queued.push_back({UI::SurrenderEvent{false}});
	remote->queued.push_back({UI::SurrenderEvent{true}});
	remote->queued.push_back({UI::StopEvent{}});
	remote->queued.push_back({UI::SurrenderEvent{false}});
	delay.topUp();
	EXPECT_EQ(delay.getBufferSize(), 4u);
	EXPECT_EQ(remote->queued.size(), 3u);

	delay.setDelay(1);
	delay.topUp();
	EXPECT_EQ(delay.getBufferSize(), 4u);
	EXPECT_EQ(remote->queued.size(), 3u);
	delay.update();
	EXPECT_TRUE(delay.getActions().empty());
	delay.update();
	EXPECT_TRUE(delay.getActions().empty());
	delay.update();
	EXPECT_TRUE(delay.getActions().empty());
	delay.update();
	ASSERT_EQ(delay.getActions().size(), 1u);
	EXPECT_FALSE(std::get<UI::SurrenderEvent>(delay.getActions()[0]).left);
	EXPECT_EQ(remote->queued.size(), 3u);
	EXPECT_EQ(delay.getDelay(), 1u);

	delay.topUp();
	EXPECT_EQ(delay.getBufferSize(), 2u);
	EXPECT_EQ(remote->queued.size(), 1u);
}

TEST(RollbackMachineTest, OnTimeInputsDoNotRollBack)
{
	Match match;
	FakeSim reference;

	for (uint32_t tick = 1; tick <= 30; tick++) {
		reference.step({scripted(tick, 0), scripted(tick, 1)});
		match.remote.queued.push_back(scripted(tick, 1));
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	}
	EXPECT_EQ(match.sim.loads, 0);
	EXPECT_EQ(match.sim.tick(), 30u);
	EXPECT_EQ(match.sim.state, reference.state);
}

TEST(RollbackMachineTest, RemoteRawKeyDoesNotRollBack)
{
	Match match;

	for (int i = 0; i < 8; i++)
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	for (uint32_t tick = 1; tick <= 8; tick++)
		match.remote.queued.push_back({KeyPressedEvent{tick * 20, 0}});
	ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.loads, 0);
}

TEST(RollbackMachineTest, RemoteScreenSizeDoesNotRollBack)
{
	Match match;

	for (int i = 0; i < 8; i++)
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	for (uint32_t tick = 1; tick <= 8; tick++)
		match.remote.queued.push_back({ScreenSizeChanged{{1280, 720}}, SettingsChanged{1.5f}});
	ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.loads, 0);
}

TEST(RollbackMachineTest, LateInputRollsBackOnce)
{
	Match match;

	for (int i = 0; i < 8; i++)
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	for (uint32_t tick = 1; tick <= 8; tick++)
		match.remote.queued.push_back(scripted(tick, 1));
	ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.loads, 1);
	while (match.sim.tick() < 30) {
		match.remote.queued.push_back(scripted(static_cast<uint32_t>(match.sim.tick()), 1));
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	}

	FakeSim reference;

	for (uint32_t tick = 1; tick <= 30; tick++)
		reference.step({scripted(tick, 0), scripted(tick, 1)});
	EXPECT_EQ(match.sim.tick(), 30u);
	EXPECT_EQ(match.sim.state, reference.state);
}

TEST(RollbackMachineTest, LateEmptyInputConfirmsWithoutLoading)
{
	Match match;

	for (int i = 0; i < 5; i++)
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	for (uint32_t tick = 1; tick <= 5; tick++)
		match.remote.queued.push_back({});
	ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.loads, 0);
	EXPECT_EQ(match.sim.tick(), 6u);
}

TEST(RollbackMachineTest, MissingInputsStallThenResume)
{
	Match match;

	for (uint32_t i = 0; i < Netplay::MAX_ROLLBACK; i++)
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::NoInputs);
	EXPECT_EQ(match.sim.tick(), Netplay::MAX_ROLLBACK);
	for (uint32_t tick = 1; tick <= Netplay::MAX_ROLLBACK; tick++)
		match.remote.queued.push_back({});
	ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.tick(), Netplay::MAX_ROLLBACK + 1);
}

TEST(RollbackMachineTest, ChecksumMismatchIsReported)
{
	Match match;
	int desyncs = 0;

	match.net.onDesync = [&](uint32_t, uint64_t, uint64_t) {
		desyncs++;
	};
	const uint32_t interval = Netplay::CHECKSUM_INTERVAL;

	for (uint32_t tick = 1; tick <= interval; tick++) {
		match.remote.queued.push_back({});
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	}
	ASSERT_EQ(match.net.checksums.size(), 1u);
	EXPECT_EQ(match.net.checksums[0].first, interval);
	EXPECT_EQ(match.net.checksums[0].second, match.sim.state);
	match.net.corrupt = true;
	for (uint32_t tick = interval + 1; tick <= interval * 2; tick++) {
		match.remote.queued.push_back({});
		match.machine.update(50000);
	}
	EXPECT_EQ(desyncs, 1);
}

TEST(RollbackMachineTest, QuitConfirmsLaterTicksEmpty)
{
	Match match;

	for (uint32_t tick = 1; tick <= 5; tick++) {
		match.remote.queued.push_back({});
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	}
	match.remote.quit = true;
	for (uint32_t tick = 6; tick <= 40; tick++)
		ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.tick(), 40u);

	std::vector<std::vector<RecordedAction>> log = match.machine.confirmedLog();

	EXPECT_TRUE(log[1].empty());
}

namespace {
	//! x2.5. A tick is 8 ms, and the 30 ms frame cap is 3.75 ticks.
	constexpr int64_t FAST_TICK_US = 8000;

	struct PacedMatch {
		FakeSim sim;
		FakeNet net;
		LocalScript local;
		RemoteScript remote;
		std::vector<Netplay::ITickInput *> inputs;
		Netplay::RollbackMachine machine;

		explicit PacedMatch(bool prioritizeFps) :
			local([](uint32_t) { return std::vector<ReplayAction>{}; }),
			inputs{&this->local, &this->remote},
			machine(this->sim, this->net, this->inputs, 0, 0, FAST_TICK_US, prioritizeFps)
		{
		}

		void feedRemote(uint32_t count)
		{
			for (uint32_t i = 0; i < count; i++)
				this->remote.queued.push_back({});
		}
	};
}

TEST(RollbackMachineTest, LongFrameIsCappedAndTheDroppedTimeIsNotRecovered)
{
	PacedMatch match(true);

	match.feedRemote(40);
	ASSERT_EQ(match.machine.update(250000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_LE(match.sim.tick(), 4u);
	EXPECT_GE(match.sim.tick(), 3u);

	uint64_t afterLongFrame = match.sim.tick();

	ASSERT_EQ(match.machine.update(FAST_TICK_US), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_LE(match.sim.tick() - afterLongFrame, 2u);
}

TEST(RollbackMachineTest, LongFrameStillCatchesUpWhenPrioritizeFpsIsOff)
{
	PacedMatch match(false);

	match.feedRemote(40);
	ASSERT_EQ(match.machine.update(250000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.tick(), 31u);
	EXPECT_FLOAT_EQ(match.machine.getPace(), 1.f);
}

TEST(RollbackMachineTest, MissingRemoteStopsAtTheLeadLimitThenResumes)
{
	PacedMatch match(true);
	// soft lead is 5 and the limit is 10 at x2.5.
	const size_t limit = 10;

	for (int i = 0; i < 80; i++)
		match.machine.update(FAST_TICK_US);
	EXPECT_EQ(match.sim.tick(), limit);
	EXPECT_EQ(match.machine.getBufferSize(), limit);
	EXPECT_FLOAT_EQ(match.machine.getPace(), 0.f);

	match.feedRemote(static_cast<uint32_t>(limit));
	ASSERT_EQ(match.machine.update(FAST_TICK_US), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_GT(match.sim.tick(), limit);
	EXPECT_LT(match.machine.getBufferSize(), limit);
}

TEST(RollbackMachineTest, OnTimeRemoteKeepsFullSpeed)
{
	PacedMatch match(true);

	for (int frame = 0; frame < 80; frame++) {
		match.feedRemote(4);
		ASSERT_EQ(match.machine.update(20000), Netplay::RollbackMachine::UpdateStatus::Ok);
		EXPECT_FLOAT_EQ(match.machine.getPace(), 1.f);
	}
	// 80 frames of 20 ms at 8 ms per tick is 200 ticks.
	EXPECT_GE(match.sim.tick(), 198u);
	EXPECT_LE(match.sim.tick(), 200u);
}

TEST(RollbackMachineTest, SlowRemoteInBurstsKeepsTheLeadUnderTheLimit)
{
	PacedMatch match(true);
	const size_t limit = 10;
	uint32_t delivered = 0;
	size_t worstLead = 0;
	// The remote produces 40% of the ticks this peer would run at full speed, and sends them in bursts of 4.
	const double remotePerFrame = 0.4 * 20000.0 / static_cast<double>(FAST_TICK_US);
	double remoteCredit = 0;

	for (int frame = 0; frame < 400; frame++) {
		remoteCredit += remotePerFrame;
		if (remoteCredit >= 4.0) {
			uint32_t burst = static_cast<uint32_t>(remoteCredit);

			match.feedRemote(burst);
			delivered += burst;
			remoteCredit -= burst;
		}
		match.machine.update(20000);
		worstLead = std::max(worstLead, match.machine.getBufferSize());
	}
	EXPECT_LE(worstLead, limit);
	// Local ticks stay near what the remote has produced, plus the lead the pacer allows.
	EXPECT_LE(match.sim.tick(), static_cast<uint64_t>(delivered) + limit);
	EXPECT_GE(match.sim.tick(), static_cast<uint64_t>(delivered) > limit ? delivered - limit : 0);
	EXPECT_LT(match.machine.getPace(), 1.f);
}

TEST(RollbackMachineTest, LatePeerClockSkipsATickAndIsClamped)
{
	Match match;

	for (int i = 0; i < 4; i++)
		match.remote.queued.push_back({});
	ASSERT_EQ(match.machine.update(100000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.tick(), 2u);
	match.net.onTimeSync(1, 1, -1000000000LL);
	ASSERT_EQ(match.machine.update(100000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(match.sim.tick(), 3u);
}

class RollbackGameTest : public GameFixture {
};

TEST_F(RollbackGameTest, RollbackMatchesReferenceUnderLag)
{
	std::vector<Faction> factions = this->manager->getFactions();

	this->manager.reset();
	this->manager = std::make_unique<GameManager>(factions, 2, GameManager::GameSettings{.shortGame = false}, [](const std::vector<Faction> &loaded, UIState *uiState, GameManager *manager, Player *owner, std::vector<MapState> &mapStates, size_t playerIndex) {
		return std::make_shared<RollbackCombinedUI>(loaded, uiState, manager, owner, mapStates, playerIndex);
	});
	this->manager->loadMap("d2k:maps/8PLAY1");

	const auto &areas = this->manager->getLoadedMap().startAreas;

	ASSERT_GE(areas.size(), 2u);
	this->manager->addPlayer(0, HSLColor{214, 375, 919}, areas[0].to<int>(), 0);
	this->manager->addPlayer(1, HSLColor{20, 700, 400}, areas[1].to<int>(), 1);
	this->player = &this->manager->getPlayers()[0];
	this->player->setEnabled(true);
	Player &second = this->manager->getPlayers()[1];

	second.setEnabled(false);

	std::optional<unsigned> mcv0 = objectIndex(*this->player, "d2k:mcv");
	std::optional<unsigned> mcv1 = objectIndex(second, "d2k:mcv");
	Vector2i pos0 = objectPos(*this->player, "d2k:mcv");
	Vector2i pos1 = objectPos(second, "d2k:mcv");

	ASSERT_TRUE(mcv0.has_value());
	ASSERT_TRUE(mcv1.has_value());

	auto script = [&](uint32_t tick, size_t player) -> std::vector<ReplayAction> {
		if (player == 0 && tick == 10)
			return {UI::MoveUnitEvent{{*mcv0}, Vector2u{static_cast<unsigned>(pos0.x + 160), static_cast<unsigned>(pos0.y)}}};
		if (player == 1 && tick == 15)
			return {UI::MoveUnitEvent{{*mcv1}, Vector2u{static_cast<unsigned>(pos1.x + 160), static_cast<unsigned>(pos1.y)}}};
		return {};
	};

	GameManager::GameStateSnapshot start;

	this->manager->saveState(start);

	auto &players = this->manager->getPlayers();

	for (uint32_t tick = 1; tick <= 300; tick++) {
		checked_cast(first, RollbackCombinedUI, &players[0].getCombinedUI());
		checked_cast(other, RollbackCombinedUI, &players[1].getCombinedUI());
		first->setActions(script(tick, 0));
		other->setActions(script(tick, 1));
		this->manager->update();
	}

	GameManager::GameStateSnapshot reference;

	this->manager->saveState(reference);

	auto started = std::chrono::steady_clock::now();
	GameManager::GameStateSnapshot timed;

	for (int i = 0; i < 20; i++)
		this->manager->saveState(timed);

	auto elapsed = std::chrono::steady_clock::now() - started;
	auto micros = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count() / 20;

	std::cout << "[ ROLLBACK ] saveState " << micros << " us/tick (" << timed.data.size() << " bytes)\n";
	game->logger.info("saveState " + std::to_string(micros) + " us/tick (" + std::to_string(timed.data.size()) + " bytes)");
	EXPECT_NE(reference.checksum, start.checksum);
	this->manager->loadState(start);

	FakeNet net;
	LocalScript local([&](uint32_t tick) { return script(tick, 0); });
	RemoteScript remote;
	std::vector<Netplay::ITickInput *> inputs{&local, &remote};
	Netplay::GameManagerSimulation simulation(*this->manager, 2);
	Netplay::RollbackMachine machine(simulation, net, inputs, 0, 0, 50000);
	uint32_t delivered = 0;
	auto deliver = [&](uint32_t upTo) {
		while (delivered < upTo) {
			delivered++;
			remote.queued.push_back(script(delivered, 1));
		}
	};

	for (int i = 0; i < 300; i++) {
		uint64_t tick = simulation.tick();

		deliver(tick > 5 ? static_cast<uint32_t>(tick - 5) : 0);
		ASSERT_EQ(machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	}
	deliver(300);

	GameManager::GameStateSnapshot end;

	this->manager->saveState(end);
	EXPECT_EQ(end.checksum, reference.checksum);
	EXPECT_EQ(this->manager->getTick(), 300u);
}

TEST_F(RollbackGameTest, SyncTestAgreesWithItself)
{
	std::vector<Faction> factions = this->manager->getFactions();

	this->manager.reset();
	this->manager = std::make_unique<GameManager>(factions, 2, GameManager::GameSettings{.shortGame = false}, [](const std::vector<Faction> &loaded, UIState *uiState, GameManager *manager, Player *owner, std::vector<MapState> &mapStates, size_t playerIndex) {
		return std::make_shared<RollbackCombinedUI>(loaded, uiState, manager, owner, mapStates, playerIndex);
	});
	this->manager->loadMap("d2k:maps/8PLAY1");

	const auto &areas = this->manager->getLoadedMap().startAreas;

	ASSERT_GE(areas.size(), 2u);
	this->manager->addPlayer(0, HSLColor{214, 375, 919}, areas[0].to<int>(), 0);
	this->manager->addPlayer(1, HSLColor{20, 700, 400}, areas[1].to<int>(), 1);

	class EmptyInput : public Netplay::ITickInput {
	public:
		bool hasInputs() override
		{
			return true;
		}

		void update() override
		{
		}

		std::vector<ReplayAction> getActions() const override
		{
			return {};
		}
	};

	FakeNet net;
	EmptyInput local;
	EmptyInput remote;
	std::vector<Netplay::ITickInput *> inputs{&local, &remote};
	Netplay::GameManagerSimulation simulation(*this->manager, 2);
	Netplay::RollbackMachine machine(simulation, net, inputs, 0, 0, 50000);

	for (int i = 0; i < 100; i++)
		ASSERT_EQ(machine.syncTestUpdate(), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_EQ(this->manager->getTick(), 100u);
}

TEST(RollbackMachineTest, ConfirmedCallbackIsOncePerTickInOrder)
{
	Match match;
	std::vector<uint64_t> seen;

	match.machine.onConfirmed = [&](uint64_t tick, const std::vector<std::vector<ReplayAction>> &actions, uint64_t) {
		seen.push_back(tick);
		EXPECT_EQ(actions.size(), 2u);
	};
	ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	EXPECT_TRUE(seen.empty());
	for (int i = 0; i < 30; i++)
		match.remote.queued.push_back({});
	ASSERT_EQ(match.machine.update(50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	ASSERT_FALSE(seen.empty());
	EXPECT_EQ(seen.front(), 1u);
	ASSERT_EQ(match.machine.update(500000), Netplay::RollbackMachine::UpdateStatus::Ok);
	ASSERT_EQ(seen.size(), match.sim.tick());
	for (size_t i = 0; i < seen.size(); i++)
		EXPECT_EQ(seen[i], static_cast<uint64_t>(i + 1));

	const GameManager::GameStateSnapshot *state = match.machine.confirmedState();

	ASSERT_NE(state, nullptr);
	EXPECT_EQ(state->tick, match.sim.tick());
}

TEST(RollbackMachineTest, ChecksumStateIsKeptAfterTheTickLeavesTheBuffer)
{
	Match match;
	const uint32_t interval = Netplay::CHECKSUM_INTERVAL;
	const int steps = static_cast<int>(interval * 40);

	for (int i = 0; i < steps; i++)
		match.remote.queued.push_back({});
	ASSERT_EQ(match.machine.update(static_cast<int64_t>(steps) * 50000), Netplay::RollbackMachine::UpdateStatus::Ok);
	ASSERT_GE(match.sim.tick(), interval * 20);
	ASSERT_FALSE(match.net.checksums.empty());

	const uint32_t newest = match.net.checksums.back().first;
	// The frame before a retained checksum tick stays available for a desync save.
	ASSERT_GE(newest, interval);
	EXPECT_NE(match.machine.checksumState(newest), nullptr);
	EXPECT_NE(match.machine.checksumState(newest - interval), nullptr);
	EXPECT_EQ(match.machine.checksumState(interval), nullptr);

	const GameManager::GameStateSnapshot *atNewest = match.machine.checksumState(newest);

	ASSERT_NE(atNewest, nullptr);
	EXPECT_EQ(atNewest->tick, newest);

	bool found = false;

	for (const auto &[tick, checksum] : match.net.checksums) {
		if (tick != newest)
			continue;
		EXPECT_EQ(atNewest->checksum, checksum);
		found = true;
	}
	EXPECT_TRUE(found);
	EXPECT_LT(match.machine.getBufferSize(), 20u);
}
