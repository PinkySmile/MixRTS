//
// Replay input, timestamp and raw-event tests.
//

#include <chrono>
#include <cstring>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <list>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <gtest/gtest.h>
#include "GameFixture.hpp"
#include "Data/GameManager.hpp"
#include "Data/InputTracker.hpp"
#include "Data/Player.hpp"
#include "Data/Replay.hpp"
#include "Network/Game/IGameConnection.hpp"
#include "Network/Inputs/LocalInput.hpp"
#include "Mock/MockedUI.hpp"
#include "Resources/Game.hpp"
#include "TestHelpers.hpp"
#include "UI/CombinedUI.hpp"
#include "UI/UI.hpp"

namespace {
	std::filesystem::path tempReplay(const char *name)
	{
		return std::filesystem::temp_directory_path() / name;
	}

	void writeV1Replay(const std::filesystem::path &path)
	{
		std::ofstream out{path, std::ios::binary};
		auto u8 = [&](uint8_t v) { out.put(static_cast<char>(v)); };
		auto u16 = [&](uint16_t v) {
			u8(static_cast<uint8_t>(v));
			u8(static_cast<uint8_t>(v >> 8));
		};
		auto u32 = [&](uint32_t v) {
			u8(static_cast<uint8_t>(v));
			u8(static_cast<uint8_t>(v >> 8));
			u8(static_cast<uint8_t>(v >> 16));
			u8(static_cast<uint8_t>(v >> 24));
		};
		auto str = [&](const char *text) {
			size_t n = std::char_traits<char>::length(text);

			u8(static_cast<uint8_t>(n));
			out.write(text, static_cast<std::streamsize>(n));
		};

		u32(ReplayData::MAGIC);
		u8(1);
		u32(7);
		str("map");
		u32(1);
		float speed = 1.f;
		uint32_t bits = 0;

		static_assert(sizeof(float) == 4);
		std::memcpy(&bits, &speed, 4);
		u32(bits);
		u8(0);
		u8(1);
		str("P1");
		str("faction");
		u32(2);
		u32(0);
		u32(0);
		u16(0);
		u16(0);
		u16(0);
		u8(0);
		u32(2);
		u8(0);
		u8(0);
	}

	class NullNet : public Netplay::IGameConnection {
	public:
		TickInput last;

		void send(const TickInput &tick) override
		{
			this->last = tick;
		}

		std::list<TickInput> receive(size_t) override
		{
			return {};
		}

		std::optional<uint32_t> quitIndex(size_t) const override
		{
			return std::nullopt;
		}

		void timeSync(size_t, int64_t, uint32_t) override
		{
		}

		void reportChecksum(uint32_t, uint64_t) override
		{
		}

		void quit(uint32_t) override
		{
		}
	};
}

TEST(ReplayTest, Version2RoundTripKeepsInputsTimestampsAndRawEvents)
{
	ReplayData data;

	data.seed = 3;
	data.map = "roundtrip";
	data.mapCrc = 9;
	data.speed = 1;
	data.frameCount = 2;
	data.players.push_back(ReplayPlayerInfo{"P1", "atreides", 4, {1, 2}, HSLColor{10, 20, 30}, 1});
	data.actions.resize(1);
	data.inputs.resize(1);
	data.timestamps = {16, 40};

	ReplayInput first;

	first.mouse = {100, 200};
	first.keys[0] = true;
	first.keys[101] = true;
	first.cameraPos = Vector2u{12, 34};
	first.cameraSize = Vector2u{800, 600};
	data.inputs[0].push_back(first);
	data.inputs[0].push_back(first);
	data.actions[0].push_back(RecordedAction{1, KeyPressedEvent{12, 4}});
	data.actions[0].push_back(RecordedAction{2, MouseWheelScrolledEvent{30, 0, 1.5f, Vector2u{9, 8}}});
	data.actions[0].push_back(RecordedAction{2, ControllerAxisMovedEvent{31, 1, 2, -40.f}});

	auto path = tempReplay("mixrts-replay-v2.replay");

	data.save(path);

	ReplayData loaded = ReplayData::load(path);

	ASSERT_EQ(loaded.frameCount, 2u);
	ASSERT_EQ(loaded.timestamps.size(), 2u);
	EXPECT_EQ(loaded.timestamps[0], 16u);
	EXPECT_EQ(loaded.timestamps[1], 40u);
	ASSERT_EQ(loaded.inputs.size(), 1u);
	ASSERT_EQ(loaded.inputs[0].size(), 2u);
	EXPECT_EQ(loaded.inputs[0][0].mouse.x, 100u);
	EXPECT_EQ(loaded.inputs[0][0].mouse.y, 200u);
	EXPECT_TRUE(loaded.inputs[0][0].keys[0]);
	EXPECT_TRUE(loaded.inputs[0][0].keys[101]);
	ASSERT_TRUE(loaded.inputs[0][0].cameraPos.has_value());
	EXPECT_EQ(loaded.inputs[0][0].cameraPos->x, 12u);
	ASSERT_TRUE(loaded.inputs[0][0].cameraSize.has_value());
	EXPECT_EQ(loaded.inputs[0][0].cameraSize->y, 600u);
	ASSERT_EQ(loaded.actions[0].size(), 3u);
	ASSERT_TRUE(std::holds_alternative<KeyPressedEvent>(loaded.actions[0][0].action));
	EXPECT_EQ(std::get<KeyPressedEvent>(loaded.actions[0][0].action).time, 12u);
	EXPECT_EQ(std::get<KeyPressedEvent>(loaded.actions[0][0].action).key, 4);
	ASSERT_TRUE(std::holds_alternative<MouseWheelScrolledEvent>(loaded.actions[0][1].action));
	EXPECT_FLOAT_EQ(std::get<MouseWheelScrolledEvent>(loaded.actions[0][1].action).delta, 1.5f);
	ASSERT_TRUE(std::holds_alternative<ControllerAxisMovedEvent>(loaded.actions[0][2].action));
	EXPECT_FLOAT_EQ(std::get<ControllerAxisMovedEvent>(loaded.actions[0][2].action).position, -40.f);
	std::filesystem::remove(path);
}

TEST(ReplayTest, Version1StillLoadsWithEstimatedTimestamps)
{
	auto path = tempReplay("mixrts-replay-v1.replay");

	writeV1Replay(path);

	ReplayData loaded = ReplayData::load(path);

	EXPECT_EQ(loaded.seed, 7u);
	EXPECT_EQ(loaded.frameCount, 2u);
	ASSERT_EQ(loaded.timestamps.size(), 2u);
	EXPECT_EQ(loaded.timestamps[0], 20u);
	EXPECT_EQ(loaded.timestamps[1], 40u);
	EXPECT_TRUE(loaded.inputs.empty());
	std::filesystem::remove(path);
}

TEST(ReplayTest, TickInputRoundTrip)
{
	TickInput tick;

	tick.input.mouse = {1, 2};
	tick.input.keys[5] = true;
	tick.input.cameraPos = Vector2u{3, 4};
	tick.actions.push_back(KeyReleasedEvent{8, 5});
	tick.actions.push_back(UI::SurrenderEvent{true});

	std::vector<uint8_t> bytes = ReplayData::encodeTickInput(tick);
	TickInput back = ReplayData::decodeTickInput(bytes.data(), bytes.size());

	EXPECT_EQ(back.input.mouse.x, 1u);
	EXPECT_TRUE(back.input.keys[5]);
	ASSERT_TRUE(back.input.cameraPos.has_value());
	EXPECT_EQ(back.input.cameraPos->y, 4u);
	ASSERT_EQ(back.actions.size(), 2u);
	EXPECT_TRUE(std::holds_alternative<KeyReleasedEvent>(back.actions[0]));
	EXPECT_TRUE(std::get<UI::SurrenderEvent>(back.actions[1]).left);
}

TEST_F(GameFixture, InputTrackerFoldsTapAndGatesEvents)
{
	InputTracker tracker;
	sf::Event::KeyPressed press;
	sf::Event::KeyReleased release;

	press.code = sf::Keyboard::Key::A;
	release.code = sf::Keyboard::Key::A;
	game->settings.extraInputEvents = false;
	tracker.startMatch();
	tracker.handle(press);
	tracker.handle(release);

	std::bitset<128> keys = tracker.sampleKeys();

	EXPECT_TRUE(keys[0]);
	EXPECT_TRUE(tracker.takeEvents(255).empty());
	EXPECT_FALSE(tracker.sampleKeys()[0]);

	game->settings.extraInputEvents = true;
	tracker.startMatch();
	tracker.handle(press);
	std::this_thread::sleep_for(std::chrono::milliseconds(5));

	uint32_t before = tracker.now();
	std::vector<ReplayAction> events = tracker.takeEvents(255);

	ASSERT_EQ(events.size(), 1u);
	ASSERT_TRUE(std::holds_alternative<KeyPressedEvent>(events[0]));
	EXPECT_LE(std::get<KeyPressedEvent>(events[0]).time, before);
	EXPECT_GE(tracker.now(), before);

	tracker.handle(release);
	tracker.startMatch();
	EXPECT_TRUE(tracker.takeEvents(255).empty());
	EXPECT_EQ(tracker.now(), 0u);
	game->settings.extraInputEvents = false;
}

TEST_F(GameFixture, InputTrackerSpillsPast255)
{
	InputTracker tracker;

	game->settings.extraInputEvents = true;
	tracker.startMatch();
	for (int i = 0; i < 300; i++) {
		sf::Event::KeyPressed press;

		press.code = sf::Keyboard::Key::B;
		tracker.handle(press);
	}

	std::vector<ReplayAction> first = tracker.takeEvents(255);
	std::vector<ReplayAction> second = tracker.takeEvents(255);

	ASSERT_EQ(first.size(), 255u);
	ASSERT_EQ(second.size(), 45u);
	for (size_t i = 1; i < first.size(); i++)
		EXPECT_LE(std::get<KeyPressedEvent>(first[i - 1]).time, std::get<KeyPressedEvent>(first[i]).time);
	EXPECT_LE(std::get<KeyPressedEvent>(first.back()).time, std::get<KeyPressedEvent>(second.front()).time);
	EXPECT_EQ(tracker.pendingEvents(), 0u);
	game->settings.extraInputEvents = false;
}

TEST_F(GameFixture, LocalInputCapsOneTickAt255)
{
	std::unique_ptr<GameManager> previous = std::move(game->game);
	MockedUI *ui = installMockedUI(*this->player);

	for (int i = 0; i < 300; i++)
		ui->orderQueue.push_back(UI::SurrenderEvent{false});

	game->game = std::move(this->manager);
	game->game->startInputMatch();

	NullNet net;
	Netplay::LocalInput input(game->game->getPlayers()[0].getCombinedUI(), net);

	input.update();
	EXPECT_EQ(input.getActions().size(), 255u);
	EXPECT_EQ(ui->orderQueue.size(), 45u);
	input.update();
	EXPECT_EQ(input.getActions().size(), 45u);
	EXPECT_TRUE(ui->orderQueue.empty());

	this->manager = std::move(game->game);
	game->game = std::move(previous);
}
