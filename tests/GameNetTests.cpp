//
// Created by PinkySmile on 29/11/2026.
//

#include <chrono>
#include <cstring>
#include <deque>
#include <optional>
#include <random>
#include <thread>
#include <vector>
#include <gtest/gtest.h>
#include "GameFixture.hpp"
#include "Network/Exceptions.hpp"
#include "Network/Game/Connection.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "Network/Lobby/ServerConnection.hpp"
#include "Network/Transport/ITransport.hpp"
#include "Network/Transport/MatchTransport.hpp"
#include "UI/UI.hpp"

namespace {
	class GameNetTest : public GameFixture {
	};

	bool pump(
		::Lobby::ServerConnection &server,
		const std::vector<::Lobby::ClientConnection *> &clients,
		const std::vector<Netplay::Connection *> &nets,
		const std::function<bool()> &done,
		std::chrono::milliseconds budget = std::chrono::seconds(5)
	)
	{
		auto start = std::chrono::steady_clock::now();

		while (!done()) {
			server.update();
			for (::Lobby::ClientConnection *client : clients)
				client->update();
			for (Netplay::Connection *net : nets)
				net->update();
			if (std::chrono::steady_clock::now() - start > budget)
				return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return true;
	}

	bool connectAndJoin(::Lobby::ServerConnection &server, std::vector<::Lobby::ClientConnection *> &clients, ::Lobby::ClientConnection &client, const char *name)
	{
		client.connect(sf::IpAddress::LocalHost, server.getPort(), name, HSLColor{214, 375, 919});
		clients.push_back(&client);
		return pump(server, clients, {}, [&] { return client.hasJoined(); });
	}
}

TEST_F(GameNetTest, ForwardReachesThePeerWithTheSenderId)
{
	::Lobby::ServerConnection server;
	::Lobby::ClientConnection alice;
	::Lobby::ClientConnection bob;
	std::vector<::Lobby::ClientConnection *> clients;

	server.host(0);
	ASSERT_TRUE(connectAndJoin(server, clients, alice, "Alice"));
	ASSERT_TRUE(connectAndJoin(server, clients, bob, "Bob"));

	auto toBob = alice.openForward(bob.myId());
	auto toAlice = bob.openForward(alice.myId());
	const char payload[] = "hello";

	toBob->send(payload, sizeof(payload) - 1);
	ASSERT_TRUE(pump(server, clients, {}, [&] {
		for (const std::vector<char> &item : toAlice->queue)
			if (std::string(item.begin(), item.end()) == "hello")
				return true;
		return false;
	}));
}

TEST_F(GameNetTest, ForwardToAnUnknownPlayerIsRejected)
{
	::Lobby::ServerConnection server;
	::Lobby::ClientConnection alice;
	::Lobby::ClientConnection bob;
	std::vector<::Lobby::ClientConnection *> clients;

	server.host(0);
	ASSERT_TRUE(connectAndJoin(server, clients, alice, "Alice"));
	ASSERT_TRUE(connectAndJoin(server, clients, bob, "Bob"));

	auto nowhere = alice.openForward(255);
	const char payload[] = "x";
	bool rejected = false;

	alice.onError = [&](::Lobby::Connection::Remote &, const ProtoCommon::PacketError &error) {
		EXPECT_EQ(error.code, static_cast<uint32_t>(ProtoCommon::ERROR_INVALID_DATA));
		rejected = true;
	};
	nowhere->send(payload, 1);

	for (int i = 0; i < 50 && !rejected; i++) {
		server.update();
		alice.update();
		bob.update();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	EXPECT_TRUE(rejected);
}

TEST_F(GameNetTest, HandshakeAgreesOnDelayAndAcksInputs)
{
	::Lobby::ServerConnection server;
	::Lobby::ClientConnection alice;
	::Lobby::ClientConnection bob;
	std::vector<::Lobby::ClientConnection *> clients;

	server.host(0);
	ASSERT_TRUE(connectAndJoin(server, clients, alice, "Alice"));
	ASSERT_TRUE(connectAndJoin(server, clients, bob, "Bob"));

	auto toBob = alice.openPeerLink(bob.myId());
	auto toAlice = bob.openPeerLink(alice.myId());
	Netplay::Connection aliceGame({Netplay::PeerEndpoint{bob.myId(), 1, toBob}}, 0, 1.f);
	Netplay::Connection bobGame({Netplay::PeerEndpoint{alice.myId(), 0, toAlice}}, 1, 1.f);
	std::vector<Netplay::Connection *> nets{&aliceGame, &bobGame};

	aliceGame.notifyLoaded();
	bobGame.notifyLoaded();
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.phase() == Netplay::Phase::Running && bobGame.phase() == Netplay::Phase::Running;
	}));
	EXPECT_EQ(aliceGame.delayTicks(), bobGame.delayTicks());
	EXPECT_GE(aliceGame.delayTicks(), 1u);
	EXPECT_LE(aliceGame.delayTicks(), static_cast<uint32_t>(Netplay::MAX_INPUT_DELAY));

	std::optional<std::vector<ReplayAction>> received;
	bool gotInput = false;

	bobGame.onInputReceived = [&](size_t player, uint32_t index) {
		EXPECT_EQ(player, 0u);
		EXPECT_EQ(index, 1u);
		gotInput = true;
	};
	TickInput sent;

	sent.actions.push_back(UI::SurrenderEvent{false});
	aliceGame.send(sent);
	ASSERT_TRUE(pump(server, clients, nets, [&] { return gotInput; }));
	received = [&]() -> std::optional<std::vector<ReplayAction>> {
		auto actions = bobGame.receive(0);

		if (actions.empty())
			return {};
		return actions.front().actions;
	}();
	ASSERT_TRUE(received.has_value());
	ASSERT_EQ(received->size(), 1u);
	EXPECT_TRUE(std::holds_alternative<UI::SurrenderEvent>(received->front()));

	bool synced = false;

	bobGame.onTimeSync = [&](size_t player, uint32_t tick, int64_t diff) {
		EXPECT_EQ(player, 0u);
		EXPECT_EQ(tick, 7u);
		EXPECT_EQ(diff, -1234);
		synced = true;
	};
	aliceGame.timeSync(1, -1234, 7);
	ASSERT_TRUE(pump(server, clients, nets, [&] { return synced; }));
}

TEST_F(GameNetTest, DelayStaysThroughShortSpikeThenAdapts)
{
	::Lobby::ServerConnection server;
	::Lobby::ClientConnection alice;
	::Lobby::ClientConnection bob;
	std::vector<::Lobby::ClientConnection *> clients;

	server.host(0);
	ASSERT_TRUE(connectAndJoin(server, clients, alice, "Alice"));
	ASSERT_TRUE(connectAndJoin(server, clients, bob, "Bob"));

	auto toBob = alice.openPeerLink(bob.myId());
	auto toAlice = bob.openPeerLink(alice.myId());
	Netplay::Connection aliceGame({Netplay::PeerEndpoint{bob.myId(), 1, toBob}}, 0, 1.f);
	Netplay::Connection bobGame({Netplay::PeerEndpoint{alice.myId(), 0, toAlice}}, 1, 1.f);
	std::vector<Netplay::Connection *> nets{&aliceGame, &bobGame};

	aliceGame.notifyLoaded();
	bobGame.notifyLoaded();
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.phase() == Netplay::Phase::Running && bobGame.phase() == Netplay::Phase::Running;
	}));

	uint32_t startDelay = aliceGame.delayTicks();

	EXPECT_EQ(startDelay, bobGame.delayTicks());

	uint32_t highRtt = (startDelay + 2) * 40;
	auto pumpFor = [&](std::chrono::milliseconds duration) {
		auto end = std::chrono::steady_clock::now() + duration;

		while (std::chrono::steady_clock::now() < end) {
			server.update();
			alice.update();
			bob.update();
			aliceGame.update();
			bobGame.update();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	};

	aliceGame.forceRtt(highRtt);
	bobGame.forceRtt(highRtt);
	pumpFor(std::chrono::milliseconds(800));
	EXPECT_EQ(aliceGame.delayTicks(), startDelay);
	EXPECT_EQ(bobGame.delayTicks(), startDelay);

	aliceGame.clearForcedRtt();
	bobGame.clearForcedRtt();
	pumpFor(std::chrono::milliseconds(2500));
	EXPECT_EQ(aliceGame.delayTicks(), startDelay);
	EXPECT_EQ(bobGame.delayTicks(), startDelay);

	aliceGame.forceRtt(highRtt);
	bobGame.forceRtt(highRtt);
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.delayTicks() != startDelay && bobGame.delayTicks() != startDelay;
	}, std::chrono::seconds(8)));
	EXPECT_EQ(aliceGame.delayTicks(), bobGame.delayTicks());
	EXPECT_GT(aliceGame.delayTicks(), startDelay);
	EXPECT_LE(aliceGame.delayTicks(), static_cast<uint32_t>(Netplay::MAX_INPUT_DELAY));
}

namespace {
	class LossyPipe : public ITransport {
	public:
		LossyPipe *other = nullptr;
		std::deque<std::vector<char>> inbox;
		std::mt19937 rng{11};

		size_t send(const void *packet, size_t size) override
		{
			if (!this->other)
				return 0;
			if (this->rng() % 100 < 30)
				return size;
			this->other->inbox.emplace_back(static_cast<const char *>(packet), static_cast<const char *>(packet) + size);
			if (this->other->inbox.size() >= 2 && this->rng() % 2 == 0)
				std::swap(this->other->inbox.back(), this->other->inbox[this->other->inbox.size() - 2]);
			return size;
		}

		size_t receive(void *packet, size_t size) override
		{
			if (this->inbox.empty())
				return 0;

			const std::vector<char> &front = this->inbox.front();

			if (front.size() > size)
				return 0;
			std::memcpy(packet, front.data(), front.size());

			size_t received = front.size();

			this->inbox.pop_front();
			return received;
		}
	};
}

TEST_F(GameNetTest, LossyPipeStillAgreesAndDeliversQuit)
{
	auto aliceToBob = std::make_shared<LossyPipe>();
	auto bobToAlice = std::make_shared<LossyPipe>();

	aliceToBob->other = bobToAlice.get();
	bobToAlice->other = aliceToBob.get();

	Netplay::Connection aliceGame({Netplay::PeerEndpoint{2, 1, aliceToBob}}, 0, 1.f);
	Netplay::Connection bobGame({Netplay::PeerEndpoint{1, 0, bobToAlice}}, 1, 1.f);
	std::vector<Netplay::Connection *> nets{&aliceGame, &bobGame};
	::Lobby::ServerConnection server;
	std::vector<::Lobby::ClientConnection *> clients;

	aliceGame.notifyLoaded();
	bobGame.notifyLoaded();
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.phase() == Netplay::Phase::Running && bobGame.phase() == Netplay::Phase::Running;
	}, std::chrono::seconds(8)));

	bool gotInput = false;

	bobGame.onInputReceived = [&](size_t, uint32_t) { gotInput = true; };
	TickInput sent;

	sent.actions.push_back(UI::SurrenderEvent{false});
	aliceGame.send(sent);
	ASSERT_TRUE(pump(server, clients, nets, [&] { return gotInput; }, std::chrono::seconds(8)));

	aliceGame.quit(4);
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return bobGame.quitIndex(0).has_value() && aliceGame.lingerDone();
	}, std::chrono::seconds(8)));
	EXPECT_EQ(*bobGame.quitIndex(0), 4u);
}

TEST_F(GameNetTest, PeerLeftSurrendersAndDoesNotAbort)
{
	auto aliceToBob = std::make_shared<LossyPipe>();
	auto bobToAlice = std::make_shared<LossyPipe>();

	aliceToBob->other = bobToAlice.get();
	bobToAlice->other = aliceToBob.get();

	Netplay::Connection aliceGame({Netplay::PeerEndpoint{2, 1, aliceToBob}}, 0, 1.f);
	Netplay::Connection bobGame({Netplay::PeerEndpoint{1, 0, bobToAlice}}, 1, 1.f);
	std::vector<Netplay::Connection *> nets{&aliceGame, &bobGame};
	::Lobby::ServerConnection server;
	std::vector<::Lobby::ClientConnection *> clients;

	aliceGame.notifyLoaded();
	bobGame.notifyLoaded();
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.phase() == Netplay::Phase::Running && bobGame.phase() == Netplay::Phase::Running;
	}, std::chrono::seconds(8)));

	bobGame.peerLeft(99);
	EXPECT_FALSE(bobGame.aborted());
	EXPECT_TRUE(bobGame.receive(0).empty());

	bobGame.peerLeft(1);
	bobGame.peerLeft(1);
	EXPECT_FALSE(bobGame.aborted());

	std::list<TickInput> actions = bobGame.receive(0);

	ASSERT_EQ(actions.size(), 1u);
	ASSERT_EQ(actions.front().actions.size(), 1u);
	ASSERT_TRUE(std::holds_alternative<UI::SurrenderEvent>(actions.front().actions.front()));
	EXPECT_FALSE(std::get<UI::SurrenderEvent>(actions.front().actions.front()).left);
	EXPECT_TRUE(bobGame.receive(0).empty());
}

namespace {
	class ReliablePipe : public ITransport {
	public:
		ReliablePipe *other = nullptr;
		std::deque<std::vector<char>> inbox;

		size_t send(const void *packet, size_t size) override
		{
			if (!this->other)
				return 0;
			this->other->inbox.emplace_back(static_cast<const char *>(packet), static_cast<const char *>(packet) + size);
			return size;
		}

		size_t receive(void *packet, size_t size) override
		{
			if (this->inbox.empty())
				return 0;

			const std::vector<char> &front = this->inbox.front();

			if (front.size() > size)
				return 0;
			std::memcpy(packet, front.data(), front.size());

			size_t received = front.size();

			this->inbox.pop_front();
			return received;
		}
	};
}

TEST_F(GameNetTest, RematchIgnoresPacketsLeftFromThePreviousMatch)
{
	auto aliceToBob = std::make_shared<ReliablePipe>();
	auto bobToAlice = std::make_shared<ReliablePipe>();

	aliceToBob->other = bobToAlice.get();
	bobToAlice->other = aliceToBob.get();

	auto aliceMatch1 = std::make_shared<Netplay::MatchTransport>(aliceToBob, 1);
	auto bobMatch1 = std::make_shared<Netplay::MatchTransport>(bobToAlice, 1);
	Netplay::Connection aliceGame({Netplay::PeerEndpoint{2, 1, aliceMatch1}}, 0, 1.f);
	Netplay::Connection bobGame({Netplay::PeerEndpoint{1, 0, bobMatch1}}, 1, 1.f);
	std::vector<Netplay::Connection *> nets{&aliceGame, &bobGame};
	::Lobby::ServerConnection server;
	std::vector<::Lobby::ClientConnection *> clients;

	aliceGame.notifyLoaded();
	bobGame.notifyLoaded();
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.phase() == Netplay::Phase::Running && bobGame.phase() == Netplay::Phase::Running;
	}, std::chrono::seconds(8)));

	aliceGame.quit(4);
	aliceGame.update();
	ASSERT_FALSE(bobToAlice->inbox.empty());

	auto aliceMatch2 = std::make_shared<Netplay::MatchTransport>(aliceToBob, 2);
	auto bobMatch2 = std::make_shared<Netplay::MatchTransport>(bobToAlice, 2);
	Netplay::Connection aliceRematch({Netplay::PeerEndpoint{2, 1, aliceMatch2}}, 0, 1.f);
	Netplay::Connection bobRematch({Netplay::PeerEndpoint{1, 0, bobMatch2}}, 1, 1.f);
	std::vector<Netplay::Connection *> rematch{&aliceRematch, &bobRematch};

	aliceRematch.notifyLoaded();
	bobRematch.notifyLoaded();
	ASSERT_TRUE(pump(server, clients, rematch, [&] {
		return aliceRematch.phase() == Netplay::Phase::Running && bobRematch.phase() == Netplay::Phase::Running;
	}, std::chrono::seconds(8)));
	EXPECT_FALSE(aliceRematch.aborted());
	EXPECT_FALSE(bobRematch.aborted());
}

TEST_F(GameNetTest, AbortBeforeRunningNotifiesTheOtherPeer)
{
	auto aliceToBob = std::make_shared<ReliablePipe>();
	auto bobToAlice = std::make_shared<ReliablePipe>();

	aliceToBob->other = bobToAlice.get();
	bobToAlice->other = aliceToBob.get();

	Netplay::Connection aliceGame({Netplay::PeerEndpoint{2, 1, aliceToBob}}, 0, 1.f);
	Netplay::Connection bobGame({Netplay::PeerEndpoint{1, 0, bobToAlice}}, 1, 1.f);
	std::vector<Netplay::Connection *> nets{&aliceGame, &bobGame};
	::Lobby::ServerConnection server;
	std::vector<::Lobby::ClientConnection *> clients;
	char bad = 0;

	aliceGame.notifyLoaded();
	bobGame.notifyLoaded();
	aliceToBob->send(&bad, 1);
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.aborted() && bobGame.aborted();
	}, std::chrono::seconds(8)));
	EXPECT_NE(aliceGame.phase(), Netplay::Phase::Running);
	EXPECT_NE(bobGame.phase(), Netplay::Phase::Running);
}

TEST_F(GameNetTest, DesyncNotifiesEveryPeerAndRestoresWhenChecksumsMatch)
{
	::Lobby::ServerConnection server;
	::Lobby::ClientConnection alice;
	::Lobby::ClientConnection bob;
	::Lobby::ClientConnection carol;
	std::vector<::Lobby::ClientConnection *> clients;

	server.host(0);
	ASSERT_TRUE(connectAndJoin(server, clients, alice, "Alice"));
	ASSERT_TRUE(connectAndJoin(server, clients, bob, "Bob"));
	ASSERT_TRUE(connectAndJoin(server, clients, carol, "Carol"));

	auto aliceToBob = alice.openPeerLink(bob.myId());
	auto aliceToCarol = alice.openPeerLink(carol.myId());
	auto bobToAlice = bob.openPeerLink(alice.myId());
	auto bobToCarol = bob.openPeerLink(carol.myId());
	auto carolToAlice = carol.openPeerLink(alice.myId());
	auto carolToBob = carol.openPeerLink(bob.myId());
	Netplay::Connection aliceGame({
		Netplay::PeerEndpoint{bob.myId(), 1, aliceToBob},
		Netplay::PeerEndpoint{carol.myId(), 2, aliceToCarol}
	}, 0, 1.f);
	Netplay::Connection bobGame({
		Netplay::PeerEndpoint{alice.myId(), 0, bobToAlice},
		Netplay::PeerEndpoint{carol.myId(), 2, bobToCarol}
	}, 1, 1.f);
	Netplay::Connection carolGame({
		Netplay::PeerEndpoint{alice.myId(), 0, carolToAlice},
		Netplay::PeerEndpoint{bob.myId(), 1, carolToBob}
	}, 2, 1.f);
	std::vector<Netplay::Connection *> nets{&aliceGame, &bobGame, &carolGame};
	int aliceDesyncs = 0;
	int bobDesyncs = 0;
	int carolDesyncs = 0;
	int restored = 0;

	aliceGame.onDesync = [&](uint32_t, uint64_t, uint64_t) { aliceDesyncs++; };
	bobGame.onDesync = [&](uint32_t, uint64_t, uint64_t) { bobDesyncs++; };
	carolGame.onDesync = [&](uint32_t, uint64_t, uint64_t) { carolDesyncs++; };
	aliceGame.onSyncRestored = [&] { restored++; };
	bobGame.onSyncRestored = [&] { restored++; };
	carolGame.onSyncRestored = [&] { restored++; };

	aliceGame.notifyLoaded();
	bobGame.notifyLoaded();
	carolGame.notifyLoaded();
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.phase() == Netplay::Phase::Running &&
			bobGame.phase() == Netplay::Phase::Running &&
			carolGame.phase() == Netplay::Phase::Running;
	}));

	aliceGame.reportChecksum(1, 100);
	bobGame.reportChecksum(1, 100);
	carolGame.reportChecksum(1, 100);
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.syncStatus().peers.size() == 2 &&
			aliceGame.syncStatus().peers[0].haveChecksum &&
			aliceGame.syncStatus().peers[1].haveChecksum;
	}));
	EXPECT_FALSE(aliceGame.desynced());
	EXPECT_FALSE(bobGame.desynced());
	EXPECT_FALSE(carolGame.desynced());

	aliceGame.reportChecksum(2, 1);
	bobGame.reportChecksum(2, 2);
	carolGame.reportChecksum(2, 2);
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return aliceGame.desynced() && bobGame.desynced() && carolGame.desynced();
	}));
	EXPECT_GT(aliceDesyncs, 0);
	EXPECT_GT(bobDesyncs, 0);
	EXPECT_GT(carolDesyncs, 0);
	EXPECT_FALSE(aliceGame.aborted());
	EXPECT_EQ(aliceGame.phase(), Netplay::Phase::Running);

	aliceGame.reportChecksum(3, 3);
	bobGame.reportChecksum(3, 3);
	carolGame.reportChecksum(3, 3);
	ASSERT_TRUE(pump(server, clients, nets, [&] {
		return !aliceGame.desynced() && !bobGame.desynced() && !carolGame.desynced();
	}));
	EXPECT_EQ(restored, 3);

	auto settle = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);

	while (std::chrono::steady_clock::now() < settle) {
		server.update();
		for (::Lobby::ClientConnection *client : clients)
			client->update();
		for (Netplay::Connection *net : nets)
			net->update();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	EXPECT_FALSE(aliceGame.desynced());
	EXPECT_FALSE(bobGame.desynced());
	EXPECT_FALSE(carolGame.desynced());
	EXPECT_EQ(restored, 3);
}
