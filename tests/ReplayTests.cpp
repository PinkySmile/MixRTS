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
#include "Data/ReplayInputSimulator.hpp"
#include "Network/Game/IGameConnection.hpp"
#include "Network/Inputs/LocalInput.hpp"
#include "Mock/MockedUI.hpp"
#include "Resources/Game.hpp"
#include "Resources/SceneArgument.hpp"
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

TEST(ReplayTest, FromGameSaveKeepsRecordedInputs)
{
	GameStartParams params;

	params.seed = 3;
	params.map = "fromgame";
	params.settings.speed = 1;
	params.settings.shortGame = true;
	params.settings.randomSpawn = false;
	params.players.push_back(PlayerParams{"atreides", {1, 2}, HSLColor{10, 20, 30}, 1, true});

	ReplayInput sample;

	sample.mouse = {100, 200};
	sample.cameraPos = Vector2u{12, 34};
	sample.cameraSize = Vector2u{800, 600};

	std::vector<std::vector<RecordedAction>> actions(1);
	std::vector<std::vector<ReplayInput>> inputs(1);

	inputs[0].push_back(sample);
	inputs[0].push_back(sample);

	ReplayData data = ReplayData::fromGame(params, 9, {4}, 2, std::move(actions), std::move(inputs), {16, 40});

	ASSERT_EQ(data.players.size(), 1u);
	ASSERT_EQ(data.inputs.size(), 1u);
	ASSERT_EQ(data.inputs[0].size(), 2u);
	EXPECT_EQ(data.inputs[0][0].mouse.x, 100u);
	ASSERT_TRUE(data.inputs[0][0].cameraPos.has_value());
	EXPECT_EQ(data.inputs[0][0].cameraPos->x, 12u);

	auto path = tempReplay("mixrts-replay-fromgame.replay");

	data.save(path);

	ReplayData loaded = ReplayData::load(path);

	EXPECT_TRUE(loaded.flags & ReplayData::FLAG_INPUTS);
	ASSERT_EQ(loaded.inputs.size(), 1u);
	ASSERT_EQ(loaded.inputs[0].size(), 2u);
	EXPECT_EQ(loaded.inputs[0][1].mouse.y, 200u);
	ASSERT_TRUE(loaded.inputs[0][1].cameraSize.has_value());
	EXPECT_EQ(loaded.inputs[0][1].cameraSize->y, 600u);
	std::filesystem::remove(path);
}

TEST(ReplayTest, UnchangedFrameFieldsAreOmittedAndRebuilt)
{
	ReplayData data;

	data.seed = 3;
	data.map = "delta";
	data.mapCrc = 9;
	data.speed = 1;
	data.frameCount = 3;
	data.players.push_back(ReplayPlayerInfo{"P1", "atreides", 4, {1, 2}, HSLColor{10, 20, 30}, 1});
	data.players.push_back(ReplayPlayerInfo{"P2", "harkonnen", 5, {3, 4}, HSLColor{40, 50, 60}, 2});
	data.actions.resize(2);
	data.inputs.resize(2);
	data.timestamps = {16, 32, 48};

	ReplayInput held;

	held.mouse = {100, 200};
	held.keys[0] = true;
	held.cameraPos = Vector2u{12, 34};
	held.cameraSize = Vector2u{800, 600};
	data.inputs[0].push_back(held);
	data.inputs[0].push_back(held);

	ReplayInput released = held;

	released.keys.reset();
	data.inputs[0].push_back(released);

	ReplayInput idle;

	idle.mouse = {0, 0};
	data.inputs[1].push_back(idle);
	data.inputs[1].push_back(idle);
	data.inputs[1].push_back(idle);

	auto path = tempReplay("mixrts-replay-delta.replay");

	data.save(path);

	auto size = std::filesystem::file_size(path);
	ReplayData loaded = ReplayData::load(path);

	// Three full snapshots for two players would be well above this once idle fields are omitted.
	EXPECT_LT(size, 220u);
	ASSERT_EQ(loaded.inputs.size(), 2u);
	ASSERT_EQ(loaded.inputs[0].size(), 3u);
	EXPECT_EQ(loaded.inputs[0][1].mouse.x, 100u);
	EXPECT_TRUE(loaded.inputs[0][1].keys[0]);
	ASSERT_TRUE(loaded.inputs[0][1].cameraPos.has_value());
	EXPECT_EQ(loaded.inputs[0][1].cameraPos->y, 34u);
	EXPECT_FALSE(loaded.inputs[0][2].keys[0]);
	EXPECT_EQ(loaded.inputs[0][2].mouse.y, 200u);
	ASSERT_EQ(loaded.inputs[1].size(), 3u);
	EXPECT_EQ(loaded.inputs[1][2].mouse.x, 0u);
	EXPECT_FALSE(loaded.inputs[1][2].cameraPos.has_value());
	std::filesystem::remove(path);
}

TEST(ReplayTest, Version2StillLoadsFullInputBlocks)
{
	auto path = tempReplay("mixrts-replay-v2-full.replay");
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
	u8(2);
	u32(7);
	str("map");
	u32(1);
	float speed = 1.f;
	uint32_t bits = 0;

	static_assert(sizeof(float) == 4);
	std::memcpy(&bits, &speed, 4);
	u32(bits);
	u8(ReplayData::FLAG_INPUTS);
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
	u32(1);
	u32(16);
	u16(100);
	u16(200);
	u8(1);
	for (int i = 1; i < 15; i++)
		u8(0);
	u8(0xC0);
	u16(12);
	u16(34);
	u16(800);
	u16(600);
	u8(0);
	out.close();

	ReplayData loaded = ReplayData::load(path);

	ASSERT_EQ(loaded.frameCount, 1u);
	ASSERT_EQ(loaded.timestamps.size(), 1u);
	EXPECT_EQ(loaded.timestamps[0], 16u);
	ASSERT_EQ(loaded.inputs.size(), 1u);
	ASSERT_EQ(loaded.inputs[0].size(), 1u);
	EXPECT_EQ(loaded.inputs[0][0].mouse.x, 100u);
	EXPECT_TRUE(loaded.inputs[0][0].keys[0]);
	ASSERT_TRUE(loaded.inputs[0][0].cameraPos.has_value());
	EXPECT_EQ(loaded.inputs[0][0].cameraPos->x, 12u);
	ASSERT_TRUE(loaded.inputs[0][0].cameraSize.has_value());
	EXPECT_EQ(loaded.inputs[0][0].cameraSize->y, 600u);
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
	// The first tick also carries the screen size and the UI scale.
	EXPECT_EQ(input.getActions().size(), 255u);
	EXPECT_EQ(ui->orderQueue.size(), 47u);
	input.update();
	EXPECT_EQ(input.getActions().size(), 47u);
	EXPECT_TRUE(ui->orderQueue.empty());

	this->manager = std::move(game->game);
	game->game = std::move(previous);
}

TEST(ReplayTest, SimulatorTapPressesThenReleasesWithShift)
{
	std::vector<ReplayInput> inputs(2);
	std::vector<RecordedAction> actions;
	ReplayInputSimulator sim(inputs, actions);
	size_t shift = static_cast<size_t>(sf::Keyboard::Key::LShift);
	size_t key = static_cast<size_t>(sf::Keyboard::Key::A);

	inputs[0].keys[shift] = true;
	inputs[0].keys[key] = true;
	inputs[1].keys[shift] = true;

	std::vector<sf::Event> first = sim.step(0, {800, 600});
	bool sawShift = false;
	bool sawPress = false;

	for (const sf::Event &event : first) {
		if (auto *pressed = event.getIf<sf::Event::KeyPressed>()) {
			if (pressed->code == sf::Keyboard::Key::LShift)
				sawShift = true;
			if (pressed->code == sf::Keyboard::Key::A) {
				sawPress = true;
				EXPECT_TRUE(pressed->shift);
			}
		}
	}
	EXPECT_TRUE(sawShift);
	EXPECT_TRUE(sawPress);

	std::vector<sf::Event> second = sim.step(1, {800, 600});
	bool sawRelease = false;

	for (const sf::Event &event : second) {
		if (auto *released = event.getIf<sf::Event::KeyReleased>()) {
			if (released->code == sf::Keyboard::Key::A) {
				sawRelease = true;
				EXPECT_TRUE(released->shift);
			}
		}
	}
	EXPECT_TRUE(sawRelease);
	EXPECT_FALSE(sim.keys()[key]);
	EXPECT_TRUE(sim.keys()[shift]);
}

TEST(ReplayTest, SimulatorMouseBitMovesThenPresses)
{
	std::vector<ReplayInput> inputs(1);
	std::vector<RecordedAction> actions;
	ReplayInputSimulator sim(inputs, actions);

	inputs[0].mouse = {65535, 0};
	inputs[0].keys[101] = true;

	std::vector<sf::Event> events = sim.step(0, {800, 600});

	ASSERT_GE(events.size(), 2u);
	ASSERT_TRUE(events[0].is<sf::Event::MouseMoved>());
	EXPECT_EQ(events[0].getIf<sf::Event::MouseMoved>()->position.x, 800);
	EXPECT_EQ(events[0].getIf<sf::Event::MouseMoved>()->position.y, 0);
	ASSERT_TRUE(events[1].is<sf::Event::MouseButtonPressed>());
	EXPECT_EQ(events[1].getIf<sf::Event::MouseButtonPressed>()->button, sf::Mouse::Button::Left);
	EXPECT_EQ(events[1].getIf<sf::Event::MouseButtonPressed>()->position.x, 800);
}

TEST(ReplayTest, SimulatorRawTapIsNotDuplicated)
{
	std::vector<ReplayInput> inputs(1);
	std::vector<RecordedAction> actions;
	ReplayInputSimulator sim(inputs, actions);
	size_t key = static_cast<size_t>(sf::Keyboard::Key::B);

	inputs[0].keys[key] = true;
	actions.push_back(RecordedAction{1, KeyPressedEvent{4, static_cast<uint8_t>(key)}});
	actions.push_back(RecordedAction{1, KeyReleasedEvent{8, static_cast<uint8_t>(key)}});

	std::vector<sf::Event> events = sim.step(0, {640, 480});
	int presses = 0;
	int releases = 0;

	for (const sf::Event &event : events) {
		if (auto *pressed = event.getIf<sf::Event::KeyPressed>())
			if (pressed->code == sf::Keyboard::Key::B)
				presses++;
		if (auto *released = event.getIf<sf::Event::KeyReleased>())
			if (released->code == sf::Keyboard::Key::B)
				releases++;
	}
	EXPECT_EQ(presses, 1);
	EXPECT_EQ(releases, 1);
	EXPECT_FALSE(sim.keys()[key]);
}

TEST(ReplayTest, SimulatorSnapEmitsNothingAndKeepsEnvironment)
{
	std::vector<ReplayInput> inputs(2);
	std::vector<RecordedAction> actions;
	ReplayInputSimulator sim(inputs, actions);

	inputs[1].mouse = {1000, 2000};
	inputs[1].keys[3] = true;
	actions.push_back(RecordedAction{1, ScreenSizeChanged{{1280, 720}}});
	actions.push_back(RecordedAction{1, SettingsChanged{1.25f}});
	actions.push_back(RecordedAction{2, ScreenSizeChanged{{800, 600}}});
	actions.push_back(RecordedAction{2, SettingsChanged{2.f}});

	sim.snap(1, {640, 480});
	ASSERT_TRUE(sim.screenSize().has_value());
	EXPECT_EQ(sim.screenSize()->x, 800u);
	EXPECT_EQ(sim.screenSize()->y, 600u);
	ASSERT_TRUE(sim.scale().has_value());
	EXPECT_FLOAT_EQ(*sim.scale(), 2.f);
	EXPECT_TRUE(sim.keys()[3]);
	EXPECT_EQ(sim.mouse().x, static_cast<int>((1000ull * 800u) / 65535u));

	std::vector<sf::Event> events = sim.step(1, {640, 480});

	EXPECT_TRUE(events.empty());
}

TEST_F(GameFixture, ForcedDisplayLetterboxesAndRestoresScale)
{
	float before = guiScale;
	Vector2u window = game->screen->getSize();

	ASSERT_GT(window.x, 1u);
	ASSERT_GT(window.y, 1u);
	this->manager->setForcedDisplay(GameManager::ForcedDisplay{{window.x / 2, window.y}, 2.f});
	EXPECT_EQ(this->manager->getScreenSize().x, window.x / 2);
	EXPECT_EQ(this->manager->getScreenSize().y, window.y);
	EXPECT_FLOAT_EQ(guiScale, 2.f);

	sf::FloatRect viewport = this->manager->getScreenViewportSf();

	EXPECT_NEAR(viewport.size.x, 0.5f, 0.02f);
	EXPECT_NEAR(viewport.size.y, 1.f, 0.02f);
	EXPECT_NEAR(viewport.position.x, 0.25f, 0.02f);
	EXPECT_NEAR(viewport.position.y, 0.f, 0.02f);

	this->manager->setForcedDisplay(std::nullopt);
	EXPECT_FLOAT_EQ(guiScale, before);
	EXPECT_EQ(this->manager->getScreenSize().x, window.x);
	sf::FloatRect full = this->manager->getScreenViewportSf();

	EXPECT_FLOAT_EQ(full.position.x, 0.f);
	EXPECT_FLOAT_EQ(full.size.x, 1.f);
}

TEST_F(GameFixture, SimulatedInputDrivesMouseAndKeys)
{
	GameManager::SimulatedInput simulated;

	simulated.mouse = {12, 34};
	simulated.keys[static_cast<size_t>(sf::Keyboard::Key::C)] = true;
	this->manager->setSimulatedInput(simulated);
	EXPECT_TRUE(this->manager->isInputSimulated());
	EXPECT_EQ(this->manager->getMousePosition().x, 12);
	EXPECT_EQ(this->manager->getMousePosition().y, 34);
	EXPECT_TRUE(this->manager->isKeyPressed(sf::Keyboard::Key::C));

	sf::Event::KeyReleased released;

	released.code = sf::Keyboard::Key::C;
	this->manager->consumeSimulatedEvent(released);
	EXPECT_FALSE(this->manager->isKeyPressed(sf::Keyboard::Key::C));

	sf::Event::MouseMoved moved;

	moved.position = {50, 60};
	this->manager->consumeSimulatedEvent(moved);
	EXPECT_EQ(this->manager->getMousePosition().x, 50);
	EXPECT_EQ(this->manager->getMousePosition().y, 60);
	this->manager->setSimulatedInput(std::nullopt);
	EXPECT_FALSE(this->manager->isInputSimulated());
}

TEST_F(GameFixture, LiveTicksRecordCameraInputs)
{
	this->player->setEnabled(true);
	this->tick(3);

	const std::vector<ReplayInput> &inputs = this->player->getCombinedUI().getRecordedInputs();

	ASSERT_EQ(inputs.size(), 3u);
	EXPECT_TRUE(inputs.back().cameraPos.has_value());
	EXPECT_TRUE(inputs.back().cameraSize.has_value());
}

TEST_F(GameFixture, LocalInputSendsEnvironmentOnFirstTick)
{
	std::unique_ptr<GameManager> previous = std::move(game->game);

	game->game = std::move(this->manager);
	game->game->startInputMatch();

	NullNet net;
	Netplay::LocalInput input(game->game->getPlayers()[0].getCombinedUI(), net);

	input.update();
	ASSERT_GE(input.getActions().size(), 2u);
	EXPECT_TRUE(std::holds_alternative<ScreenSizeChanged>(input.getActions()[0]));
	EXPECT_TRUE(std::holds_alternative<SettingsChanged>(input.getActions()[1]));
	input.update();
	for (const ReplayAction &action : input.getActions()) {
		EXPECT_FALSE(std::holds_alternative<ScreenSizeChanged>(action));
		EXPECT_FALSE(std::holds_alternative<SettingsChanged>(action));
	}

	this->manager = std::move(game->game);
	game->game = std::move(previous);
}
