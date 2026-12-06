//
// Created by PinkySmile on 29/11/2026.
//

#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <optional>
#include <vector>
#include <gtest/gtest.h>
#include "GameFixture.hpp"
#include "Data/Objects/GameObject.hpp"
#include "Data/Replay.hpp"
#include "Network/Game/GameManagerSimulation.hpp"
#include "Network/RollbackMachine.hpp"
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
	};

	class FakeNet : public Netplay::IGameConnection {
	public:
		bool corrupt = false;
		std::vector<std::pair<uint32_t, uint64_t>> checksums;

		void sendInputs(uint32_t tick, const std::vector<ReplayAction> &) override
		{
			if (this->onAck)
				this->onAck(1, tick);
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

	std::vector<ReplayAction> scripted(uint32_t tick, size_t player)
	{
		if (player == 0 && tick == 3)
			return {UI::SurrenderEvent{false}};
		if (player == 1 && tick == 4)
			return {UI::SurrenderEvent{true}};
		return {};
	}

	void runOnTime(FakeSim &sim, FakeNet &net, Netplay::RollbackMachine &machine, uint32_t ticks)
	{
		for (uint32_t tick = 1; tick <= ticks; tick++) {
			net.onInputs(1, tick, scripted(tick, 1));
			ASSERT_EQ(machine.advance(), Netplay::AdvanceResult::Stepped);
		}
		EXPECT_EQ(sim.tick(), ticks);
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

TEST(RollbackMachineTest, OnTimeInputsDoNotRollBack)
{
	FakeSim sim;
	FakeNet net;
	Netplay::RollbackMachine machine(sim, net, 2, 0, 0);
	uint32_t next = 1;

	machine.pollLocal = [&] {
		return scripted(next++, 0);
	};

	FakeSim reference;

	for (uint32_t tick = 1; tick <= 30; tick++)
		reference.step({scripted(tick, 0), scripted(tick, 1)});
	runOnTime(sim, net, machine, 30);
	EXPECT_EQ(sim.loads, 0);
	EXPECT_EQ(sim.state, reference.state);
}

TEST(RollbackMachineTest, LateInputRollsBackOnce)
{
	FakeSim sim;
	FakeNet net;
	Netplay::RollbackMachine machine(sim, net, 2, 0, 0);
	uint32_t next = 1;

	machine.pollLocal = [&] {
		return scripted(next++, 0);
	};
	for (int i = 0; i < 8; i++)
		ASSERT_EQ(machine.advance(), Netplay::AdvanceResult::Stepped);
	net.onInputs(1, 4, scripted(4, 1));
	EXPECT_EQ(sim.loads, 1);

	for (uint32_t tick = 1; tick <= 8; tick++)
		if (tick != 4)
			net.onInputs(1, tick, {});
	EXPECT_EQ(sim.loads, 1);
	while (sim.tick() < 30) {
		uint32_t upcoming = static_cast<uint32_t>(sim.tick()) + 1;

		net.onInputs(1, upcoming, scripted(upcoming, 1));
		ASSERT_EQ(machine.advance(), Netplay::AdvanceResult::Stepped);
	}

	FakeSim reference;

	for (uint32_t tick = 1; tick <= 30; tick++)
		reference.step({scripted(tick, 0), scripted(tick, 1)});
	EXPECT_EQ(sim.tick(), 30u);
	EXPECT_EQ(sim.state, reference.state);
}

TEST(RollbackMachineTest, LateEmptyInputConfirmsWithoutLoading)
{
	FakeSim sim;
	FakeNet net;
	Netplay::RollbackMachine machine(sim, net, 2, 0, 0);

	machine.pollLocal = [] { return std::vector<ReplayAction>{}; };
	for (int i = 0; i < 5; i++)
		ASSERT_EQ(machine.advance(), Netplay::AdvanceResult::Stepped);
	for (uint32_t tick = 1; tick <= 5; tick++)
		net.onInputs(1, tick, {});
	EXPECT_EQ(sim.loads, 0);
	EXPECT_EQ(sim.tick(), 5u);
}

TEST(RollbackMachineTest, MissingInputsStallThenResume)
{
	FakeSim sim;
	FakeNet net;
	Netplay::RollbackMachine machine(sim, net, 2, 0, 0);

	machine.pollLocal = [] { return std::vector<ReplayAction>{}; };
	for (uint32_t i = 0; i < Netplay::MAX_ROLLBACK; i++)
		ASSERT_EQ(machine.advance(), Netplay::AdvanceResult::Stepped);
	EXPECT_EQ(machine.advance(), Netplay::AdvanceResult::Stalled);
	EXPECT_EQ(sim.tick(), Netplay::MAX_ROLLBACK);
	for (uint32_t tick = 1; tick <= Netplay::MAX_ROLLBACK; tick++)
		net.onInputs(1, tick, {});
	ASSERT_EQ(machine.advance(), Netplay::AdvanceResult::Stepped);
	EXPECT_EQ(sim.tick(), Netplay::MAX_ROLLBACK + 1);
}

TEST(RollbackMachineTest, ChecksumMismatchStopsTheMatch)
{
	FakeSim sim;
	FakeNet net;
	Netplay::RollbackMachine machine(sim, net, 2, 0, 0);
	int desyncs = 0;

	machine.pollLocal = [] { return std::vector<ReplayAction>{}; };
	net.onDesync = [&](uint32_t, uint64_t, uint64_t) {
		desyncs++;
		machine.stop();
	};
	for (uint32_t tick = 1; tick <= 20; tick++) {
		net.onInputs(1, tick, {});
		ASSERT_EQ(machine.advance(), Netplay::AdvanceResult::Stepped);
	}
	ASSERT_EQ(net.checksums.size(), 1u);
	EXPECT_EQ(net.checksums[0].first, 20u);
	EXPECT_EQ(net.checksums[0].second, sim.state);
	net.corrupt = true;
	for (uint32_t tick = 21; tick <= 40 && !machine.stopped(); tick++) {
		net.onInputs(1, tick, {});
		machine.advance();
	}
	EXPECT_EQ(desyncs, 1);
	uint64_t stoppedAt = sim.tick();

	EXPECT_EQ(machine.advance(), Netplay::AdvanceResult::Stopped);
	EXPECT_EQ(sim.tick(), stoppedAt);
}

TEST(RollbackMachineTest, QuitConfirmsLaterTicksEmpty)
{
	FakeSim sim;
	FakeNet net;
	Netplay::RollbackMachine machine(sim, net, 2, 0, 0);

	machine.pollLocal = [] { return std::vector<ReplayAction>{}; };
	for (uint32_t tick = 1; tick <= 5; tick++) {
		net.onInputs(1, tick, {});
		ASSERT_EQ(machine.advance(), Netplay::AdvanceResult::Stepped);
	}
	net.onPeerQuit(1, 5);
	for (uint32_t tick = 6; tick <= 40; tick++) {
		Netplay::AdvanceResult result = machine.advance();

		EXPECT_NE(result, Netplay::AdvanceResult::Stalled);
		ASSERT_EQ(result, Netplay::AdvanceResult::Stepped);
	}
	EXPECT_EQ(sim.tick(), 40u);

	std::vector<std::vector<RecordedAction>> log = machine.confirmedLog();

	EXPECT_TRUE(log[1].empty());
}

namespace {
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

class RollbackGameTest : public GameFixture {
};

TEST_F(RollbackGameTest, RollbackMatchesReferenceUnderLag)
{
	const auto &areas = this->manager->getLoadedMap().startAreas;

	ASSERT_GE(areas.size(), 2u);
	this->manager->addPlayer(1, HSLColor{20, 700, 400}, areas[1].to<int>(), 1);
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
		players[0].getCombinedUI().setTickActions(script(tick, 0));
		players[1].getCombinedUI().setTickActions(script(tick, 1));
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

	struct LateNet : Netplay::IGameConnection {
		std::map<uint32_t, std::vector<ReplayAction>> remote;
		uint32_t delivered = 0;

		void sendInputs(uint32_t tick, const std::vector<ReplayAction> &) override
		{
			if (this->onAck)
				this->onAck(1, tick);
		}

		void reportChecksum(uint32_t, uint64_t) override
		{
		}

		void quit(uint32_t) override
		{
		}

		void deliverThrough(uint32_t simTick)
		{
			uint32_t upTo = simTick > 5 ? simTick - 5 : 0;

			while (this->delivered < upTo) {
				this->delivered++;
				if (this->onInputs)
					this->onInputs(1, this->delivered, this->remote[this->delivered]);
			}
		}
	};

	LateNet net;
	Netplay::GameManagerSimulation simulation(*this->manager, 2);
	Netplay::RollbackMachine machine(simulation, net, 2, 0, 0);
	uint32_t next = 1;

	for (uint32_t tick = 1; tick <= 300; tick++)
		net.remote[tick] = script(tick, 1);
	machine.pollLocal = [&] {
		return script(next++, 0);
	};
	for (int i = 0; i < 300; i++) {
		Netplay::AdvanceResult result = machine.advance();

		ASSERT_NE(result, Netplay::AdvanceResult::Stalled);
		ASSERT_EQ(result, Netplay::AdvanceResult::Stepped);
		net.deliverThrough(static_cast<uint32_t>(simulation.tick()));
	}
	while (net.delivered < 300) {
		net.delivered++;
		net.onInputs(1, net.delivered, net.remote[net.delivered]);
	}

	GameManager::GameStateSnapshot end;

	this->manager->saveState(end);
	EXPECT_EQ(end.checksum, reference.checksum);
	EXPECT_EQ(this->manager->getTick(), 300u);
}
