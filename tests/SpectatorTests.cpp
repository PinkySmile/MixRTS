//
// Created by PinkySmile on 11/12/2026.
//

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>
#include <gtest/gtest.h>
#include "Data/Replay.hpp"
#include "Network/Game/Packet.hpp"
#include "Network/Spectator/SpectatorClient.hpp"
#include "Network/Spectator/SpectatorFeed.hpp"
#include "Network/Transport/ForwardTransport.hpp"
#include "UI/UI.hpp"

namespace {
	std::shared_ptr<ForwardTransport> loopback(std::vector<std::vector<char>> &requests)
	{
		return std::make_shared<ForwardTransport>([&requests](const void *data, size_t size) {
			auto bytes = static_cast<const char *>(data);

			requests.emplace_back(bytes, bytes + size);
		});
	}

	void deliver(Netplay::SpectatorFeed &feed, std::vector<std::vector<char>> &requests, const std::shared_ptr<ForwardTransport> &transport)
	{
		std::vector<std::vector<char>> pending = std::move(requests);

		requests.clear();
		for (const std::vector<char> &request : pending)
			feed.receive(3, request.data(), request.size(), [&](const void *data, size_t size) {
				auto bytes = static_cast<const char *>(data);

				transport->queue.emplace_back(bytes, bytes + size);
			});
	}

	std::vector<std::vector<ReplayAction>> tickWith(ReplayAction action)
	{
		return {{std::move(action)}};
	}
}

TEST(SpectatorTest, RoundTripTicksDuplicatesDoneAndChecksums)
{
	std::vector<std::vector<char>> requests;
	auto transport = loopback(requests);
	Netplay::SpectatorFeed feed;
	Netplay::SpectatorClient client(transport, 7);

	feed.addGame(7, 1);
	feed.addTick(7, 1, tickWith(UI::SurrenderEvent{true}), 1);
	for (uint32_t tick = 2; tick <= 20; tick++)
		feed.addTick(7, tick, {{}}, tick * 10);
	feed.finish(7);
	ASSERT_FALSE(requests.empty());
	deliver(feed, requests, transport);

	std::deque<std::vector<char>> copy = transport->queue;

	transport->queue.insert(transport->queue.end(), copy.begin(), copy.end());
	client.update();
	deliver(feed, requests, transport);
	client.update();

	std::vector<std::vector<ReplayAction>> actions;

	ASSERT_TRUE(client.next(actions));
	ASSERT_EQ(actions.size(), 1u);
	ASSERT_EQ(actions[0].size(), 1u);
	ASSERT_TRUE(std::holds_alternative<UI::SurrenderEvent>(actions[0][0]));
	EXPECT_TRUE(std::get<UI::SurrenderEvent>(actions[0][0]).left);
	for (int i = 0; i < 19; i++) {
		ASSERT_TRUE(client.next(actions));
		EXPECT_TRUE(actions[0].empty());
	}
	EXPECT_FALSE(client.next(actions));
	EXPECT_EQ(client.buffered(), 0u);
	EXPECT_EQ(client.lastReceived(), 20u);
	ASSERT_TRUE(client.checksumFor(20));
	EXPECT_EQ(*client.checksumFor(20), 200u);
	EXPECT_FALSE(client.checksumFor(19));
	EXPECT_TRUE(client.sourceDone());

	deliver(feed, requests, transport);
	client.update();
	EXPECT_FALSE(client.next(actions));
	EXPECT_EQ(client.lastReceived(), 20u);
}

TEST(SpectatorTest, LargeReplayIsSplit)
{
	std::vector<std::vector<char>> requests;
	auto transport = loopback(requests);
	Netplay::SpectatorFeed feed;
	Netplay::SpectatorClient client(transport, 4);

	feed.addGame(4, 1);
	for (uint32_t tick = 1; tick <= 600; tick++)
		feed.addTick(4, tick, {{}}, tick);
	ASSERT_FALSE(requests.empty());
	deliver(feed, requests, transport);
	client.update();
	EXPECT_EQ(client.buffered(), 500u);
	EXPECT_EQ(client.lastReceived(), 500u);
	while (client.buffered() > 0) {
		std::vector<std::vector<ReplayAction>> actions;

		ASSERT_TRUE(client.next(actions));
	}
	client.update();
	ASSERT_FALSE(requests.empty());
	deliver(feed, requests, transport);
	client.update();
	EXPECT_EQ(client.buffered(), 100u);
	EXPECT_EQ(client.lastReceived(), 600u);
}

TEST(SpectatorTest, SnapshotIsSentOnlyPastTheThresholdAndReassembled)
{
	auto ask = [](Netplay::SpectatorFeed &feed, uint32_t gameId, uint32_t firstTick, bool allowState) {
		ProtoGame::PacketReplayRequest request{};
		std::vector<char> reply;

		request.opcode = ProtoGame::OPCODE_REPLAY_REQUEST;
		request.gameId = gameId;
		request.firstTick = firstTick;
		request.allowState = allowState ? 1 : 0;
		feed.receive(1, &request, sizeof(request), [&](const void *data, size_t size) {
			if (reply.empty())
				reply.assign(static_cast<const char *>(data), static_cast<const char *>(data) + size);
		});
		return reply;
	};

	Netplay::SpectatorFeed young;
	GameManager::GameStateSnapshot early;

	young.addGame(1, 1);
	for (uint32_t tick = 1; tick <= 100; tick++)
		young.addTick(1, tick, {{}}, tick);
	early.tick = 100;
	early.checksum = 5;
	early.data.assign(8, 1);
	young.setStateProvider(1, [&] { return &early; });

	std::vector<char> youngReply = ask(young, 1, 1, true);

	ASSERT_FALSE(youngReply.empty());
	EXPECT_EQ(static_cast<uint8_t>(youngReply[0]), ProtoGame::OPCODE_REPLAY);

	std::vector<std::vector<char>> requests;
	auto transport = loopback(requests);
	Netplay::SpectatorFeed feed;
	GameManager::GameStateSnapshot snapshot;

	snapshot.tick = Netplay::SPECTATOR_STATE_TICKS;
	snapshot.checksum = 42;
	snapshot.data.assign(100000, 0xAB);
	feed.addGame(2, 1);
	for (uint32_t tick = 1; tick <= Netplay::SPECTATOR_STATE_TICKS; tick++)
		feed.addTick(2, tick, {{}}, tick);
	feed.setStateProvider(2, [&] { return &snapshot; });

	Netplay::SpectatorClient client(transport, 2);

	ASSERT_FALSE(requests.empty());
	deliver(feed, requests, transport);
	client.update();

	std::optional<GameManager::GameStateSnapshot> loaded = client.takeState();

	ASSERT_TRUE(loaded);
	EXPECT_EQ(loaded->tick, static_cast<uint64_t>(Netplay::SPECTATOR_STATE_TICKS));
	EXPECT_EQ(loaded->checksum, 42u);
	ASSERT_EQ(loaded->data.size(), 100000u);
	EXPECT_EQ(loaded->data.front(), 0xAB);
	EXPECT_EQ(loaded->data.back(), 0xAB);
	EXPECT_EQ(client.lastReceived(), Netplay::SPECTATOR_STATE_TICKS);
	EXPECT_EQ(client.buffered(), 0u);

	std::vector<char> plain = ask(feed, 2, Netplay::SPECTATOR_STATE_TICKS + 1, false);

	ASSERT_FALSE(plain.empty());
	EXPECT_EQ(static_cast<uint8_t>(plain[0]), ProtoGame::OPCODE_REPLAY);
}
