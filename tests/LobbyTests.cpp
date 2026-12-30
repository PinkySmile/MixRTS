//
// Created by PinkySmile on 29/11/2026.
//

#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <gtest/gtest.h>
#include <SFML/Network.hpp>
#include "GameFixture.hpp"
#include "Data/Map.hpp"
#include "Network/Common/Packet.hpp"
#include "Network/Exceptions.hpp"
#include "Network/Lobby/Assets.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "Network/Lobby/ServerConnection.hpp"
#include "Network/Spectator/SpectatorClient.hpp"
#include "Network/Transport/TCPTransport.hpp"
#include "UI/UI.hpp"
#include "version.h"

namespace {
	class LobbyTest : public GameFixture {
	};

	bool pump(::Lobby::ServerConnection &server, const std::vector<::Lobby::ClientConnection *> &clients, const std::function<bool()> &done)
	{
		auto start = std::chrono::steady_clock::now();

		while (!done()) {
			server.update();
			for (::Lobby::ClientConnection *client : clients)
				client->update();
			if (std::chrono::steady_clock::now() - start > std::chrono::seconds(5))
				return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return true;
	}

	bool connectAndJoin(
		::Lobby::ServerConnection &server,
		std::vector<::Lobby::ClientConnection *> &clients,
		::Lobby::ClientConnection &client,
		const char *name,
		HSLColor color
	)
	{
		client.connect(sf::IpAddress::LocalHost, server.getPort(), name, color);
		clients.push_back(&client);
		return pump(server, clients, [&] { return client.hasJoined(); });
	}

	std::string mapForPlayers(size_t players)
	{
		for (const MapInfo &map : game->modManager.getMaps())
			if (map.startAreas.size() >= players && map.path.find("8PLAY1") != std::string::npos)
				return map.path;
		for (const MapInfo &map : game->modManager.getMaps())
			if (map.startAreas.size() >= players)
				return map.path;
		return {};
	}

	void expectSameMatch(const GameStartParams &left, const GameStartParams &right)
	{
		EXPECT_EQ(left.seed, right.seed);
		EXPECT_EQ(left.map, right.map);
		EXPECT_FLOAT_EQ(left.settings.speed, right.settings.speed);
		EXPECT_EQ(left.settings.shortGame, right.settings.shortGame);
		EXPECT_EQ(left.settings.randomSpawn, right.settings.randomSpawn);
		EXPECT_EQ(left.settings.prioritizeFps, right.settings.prioritizeFps);
		ASSERT_EQ(left.players.size(), right.players.size());
		for (size_t i = 0; i < left.players.size(); i++) {
			EXPECT_EQ(left.players[i].faction, right.players[i].faction);
			EXPECT_FLOAT_EQ(left.players[i].spawnPoint.x, right.players[i].spawnPoint.x);
			EXPECT_FLOAT_EQ(left.players[i].spawnPoint.y, right.players[i].spawnPoint.y);
			EXPECT_EQ(left.players[i].color.h, right.players[i].color.h);
			EXPECT_EQ(left.players[i].color.s, right.players[i].color.s);
			EXPECT_EQ(left.players[i].color.l, right.players[i].color.l);
			EXPECT_EQ(left.players[i].team, right.players[i].team);
		}
	}
}

TEST_F(LobbyTest, FramingRoundTrip)
{
	sf::TcpListener listener;
	std::atomic<bool> release{false};
	std::exception_ptr error;

	listener.setBlocking(false);
	ASSERT_EQ(listener.listen(sf::Socket::AnyPort), sf::Socket::Status::Done);

	std::thread worker([&] {
		try {
			TCPTransport client(sf::IpAddress::LocalHost, listener.getLocalPort());

			client.send("A", 1);
			client.send("BB", 2);
			client.send("CCC", 3);
			while (!release.load())
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
		} catch (...) {
			error = std::current_exception();
		}
	});

	auto finish = [&] {
		release = true;
		if (worker.joinable())
			worker.join();
	};
	auto *accepted = new sf::TcpSocket();
	auto start = std::chrono::steady_clock::now();
	sf::Socket::Status status = sf::Socket::Status::NotReady;

	while (status != sf::Socket::Status::Done) {
		status = listener.accept(*accepted);
		if (std::chrono::steady_clock::now() - start > std::chrono::seconds(5) || error)
			break;
		if (status != sf::Socket::Status::Done)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (status != sf::Socket::Status::Done) {
		delete accepted;
		finish();
		if (error)
			std::rethrow_exception(error);
		FAIL() << "client never connected";
	}

	TCPTransport server(accepted);
	std::vector<std::string> got;

	start = std::chrono::steady_clock::now();
	while (got.size() < 3 && std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) {
		char buffer[16];
		size_t size = 0;

		try {
			size = server.receive(buffer, sizeof(buffer));
		} catch (...) {
			error = std::current_exception();
			break;
		}
		if (size == 0) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			continue;
		}
		got.emplace_back(buffer, size);
	}
	finish();
	if (error)
		std::rethrow_exception(error);
	ASSERT_EQ(got.size(), 3u);
	EXPECT_EQ(got[0], "A");
	EXPECT_EQ(got[1], "BB");
	EXPECT_EQ(got[2], "CCC");
}

TEST_F(LobbyTest, FirstPlayerIsAdminAndSecondJoins)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	std::string failure;

	server.host(sf::Socket::AnyPort);
	admin.onError = [&](Lobby::Connection::Remote &, const ProtoCommon::PacketError &error) { failure = error.toString(); };
	other.onError = admin.onError;
	admin.connect(sf::IpAddress::LocalHost, server.getPort(), "Ada", HSLColor{10, 20, 30});
	ASSERT_TRUE(pump(server, {&admin}, [&] { return admin.hasJoined() || !failure.empty(); })) << failure;
	ASSERT_TRUE(failure.empty()) << failure;
	EXPECT_TRUE(admin.isAdmin());
	EXPECT_EQ(admin.players().size(), 1u);

	std::vector<uint8_t> joins;

	admin.onPlayerJoin = [&](const Lobby::LobbyPlayer &player) { joins.push_back(player.id); };
	other.connect(sf::IpAddress::LocalHost, server.getPort(), "Bea", HSLColor{40, 50, 60});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] {
		return other.hasJoined() && admin.players().size() == 2 && !admin.players().at(other.myId()).arg.faction.empty();
	})) << failure;
	ASSERT_TRUE(failure.empty()) << failure;
	EXPECT_FALSE(other.isAdmin());
	EXPECT_EQ(other.players().size(), 2u);
	ASSERT_EQ(joins.size(), 1u);
	EXPECT_EQ(joins[0], other.myId());
	EXPECT_EQ(admin.players().at(other.myId()).name, "Bea");
	EXPECT_EQ(admin.players().at(other.myId()).arg.color.h, 40);
	EXPECT_EQ(admin.players().at(other.myId()).arg.color.s, 50);
	EXPECT_EQ(admin.players().at(other.myId()).arg.color.l, 60);
	EXPECT_EQ(other.players().at(admin.myId()).name, "Ada");
	EXPECT_EQ(other.players().at(admin.myId()).arg.color.h, 10);
	EXPECT_EQ(admin.players().at(other.myId()).arg.faction, "d2k:atreides");
}

TEST_F(LobbyTest, PlayerUpdateIsRelayed)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;

	server.host(sf::Socket::AnyPort);
	admin.connect(sf::IpAddress::LocalHost, server.getPort(), "Ada", HSLColor{10, 20, 30});
	other.connect(sf::IpAddress::LocalHost, server.getPort(), "Bea", HSLColor{40, 50, 60});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.hasJoined() && other.hasJoined() && admin.players().size() == 2; }));

	PlayerArg arg = other.players().at(other.myId()).arg;

	arg.color = HSLColor{1, 2, 3};
	arg.team = 4;
	other.updateSelf(arg);
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] {
		const Lobby::LobbyPlayer &seen = admin.players().at(other.myId());

		return seen.arg.color.h == 1 && seen.arg.color.s == 2 && seen.arg.color.l == 3 && seen.arg.team == 4;
	}));
}

TEST_F(LobbyTest, SettingChangeFromNonAdminIsRejected)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	std::optional<uint32_t> code;

	std::vector<Lobby::ClientConnection *> clients;

	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	EXPECT_TRUE(admin.isAdmin());
	other.onError = [&](Lobby::Connection::Remote &, const ProtoCommon::PacketError &error) { code = error.code; };
	other.changeSettings(mapForPlayers(2), LobbySettings{1.f, false, false});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return code.has_value(); }));
	EXPECT_EQ(*code, ProtoCommon::ERROR_UNEXPECTED_OPCODE);
	EXPECT_TRUE(admin.lobby().map.empty());
}

TEST_F(LobbyTest, AdminStartReachesBothClients)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	std::string map = mapForPlayers(2);
	LobbySettings settings{2.f, true, false};

	std::vector<Lobby::ClientConnection *> clients;

	ASSERT_FALSE(map.empty());
	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	admin.changeSettings(map, settings);
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.lobby().map == map && other.lobby().map == map; }));
	admin.requestStart();
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.startedGame() && other.startedGame(); }));
	expectSameMatch(*admin.startedGame(), *other.startedGame());
	EXPECT_EQ(admin.startedGame()->map, map);
	EXPECT_FLOAT_EQ(admin.startedGame()->settings.speed, 2.f);
	EXPECT_TRUE(admin.startedGame()->settings.shortGame);
	EXPECT_FALSE(admin.startedGame()->settings.randomSpawn);
	EXPECT_TRUE(admin.startedGame()->settings.prioritizeFps);
	ASSERT_EQ(admin.startedGame()->players.size(), 2u);
	EXPECT_FALSE(std::isnan(admin.startedGame()->players[0].spawnPoint.x));
	EXPECT_TRUE(admin.startedGame()->players[0].control);
	EXPECT_FALSE(admin.startedGame()->players[1].control);
	EXPECT_FALSE(other.startedGame()->players[0].control);
	EXPECT_TRUE(other.startedGame()->players[1].control);
}

TEST_F(LobbyTest, PrioritizeFpsOffReachesBothClients)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	std::string map = mapForPlayers(2);
	LobbySettings settings{1.f, false, false, false};

	std::vector<Lobby::ClientConnection *> clients;

	ASSERT_FALSE(map.empty());
	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	admin.changeSettings(map, settings);
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.lobby().map == map && other.lobby().map == map; }));
	EXPECT_FALSE(admin.lobby().settings.prioritizeFps);
	EXPECT_FALSE(other.lobby().settings.prioritizeFps);
	admin.requestStart();
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.startedGame() && other.startedGame(); }));
	expectSameMatch(*admin.startedGame(), *other.startedGame());
	EXPECT_FALSE(admin.startedGame()->settings.prioritizeFps);
	EXPECT_FALSE(other.startedGame()->settings.prioritizeFps);
}

TEST_F(LobbyTest, JoiningAfterStartSpectates)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	Lobby::ClientConnection spectator;
	std::string map = mapForPlayers(2);

	std::vector<Lobby::ClientConnection *> clients;

	ASSERT_FALSE(map.empty());
	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	admin.changeSettings(map, LobbySettings{1.f, false, false});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return other.lobby().map == map; }));
	admin.requestStart();
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.startedGame() && other.startedGame(); }));
	spectator.connect(sf::IpAddress::LocalHost, server.getPort(), "Cyd", HSLColor{7, 8, 9});
	ASSERT_TRUE(pump(server, {&admin, &other, &spectator}, [&] { return spectator.spectating(); }));
	EXPECT_FALSE(spectator.hasJoined());
	ASSERT_TRUE(spectator.startedGame());
	EXPECT_EQ(spectator.startedGame()->seed, admin.startedGame()->seed);
	EXPECT_EQ(spectator.startedGame()->map, map);
	EXPECT_FALSE(spectator.startedGame()->players[0].control);
}

TEST_F(LobbyTest, AdminLeavePromotesNextPlayer)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	std::optional<uint8_t> left;

	std::vector<Lobby::ClientConnection *> clients;

	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	ASSERT_TRUE(admin.isAdmin());

	uint8_t adminId = admin.myId();

	other.onPlayerLeft = [&](uint8_t id) { left = id; };
	admin.leave();
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return left && other.isAdmin() && other.players().size() == 1; }));
	EXPECT_EQ(*left, adminId);
	EXPECT_FALSE(other.players().contains(adminId));
	EXPECT_TRUE(server.hostLeft());
}

TEST_F(LobbyTest, GameEndUnlocksLobby)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	Lobby::ClientConnection during;
	Lobby::ClientConnection after;
	std::string map = mapForPlayers(2);

	std::vector<Lobby::ClientConnection *> clients;

	ASSERT_FALSE(map.empty());
	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	admin.changeSettings(map, LobbySettings{1.f, true, true});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return other.lobby().map == map; }));
	admin.requestStart();
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.startedGame() && other.startedGame(); }));
	admin.notifyGameEnd();
	during.connect(sf::IpAddress::LocalHost, server.getPort(), "Cyd", HSLColor{7, 8, 9});
	ASSERT_TRUE(pump(server, {&admin, &other, &during}, [&] { return during.spectating(); }));
	EXPECT_FALSE(during.hasJoined());
	other.notifyGameEnd();
	after.connect(sf::IpAddress::LocalHost, server.getPort(), "Dee", HSLColor{11, 12, 13});
	ASSERT_TRUE(pump(server, {&admin, &other, &during, &after}, [&] { return after.hasJoined(); }));
	EXPECT_FALSE(after.spectating());
	EXPECT_TRUE(after.isAdmin() || admin.isAdmin() || other.isAdmin());
}

TEST_F(LobbyTest, WrongMagic)
{
	Lobby::ServerConnection server;

	server.host(sf::Socket::AnyPort);

	TCPTransport client(sf::IpAddress::LocalHost, server.getPort());
	ProtoCommon::PacketHello hello("not-the-real-version", sf::IpAddress::Any, 0);
	std::vector<char> buffer(256);
	auto start = std::chrono::steady_clock::now();
	size_t got = 0;

	client.send(&hello, sizeof(hello));
	while (got == 0 && std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) {
		server.update();
		got = client.receive(buffer.data(), buffer.size());
		if (got == 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	ASSERT_EQ(got, sizeof(ProtoCommon::PacketError));

	auto *error = reinterpret_cast<const ProtoCommon::PacketError *>(buffer.data());

	EXPECT_EQ(error->code, ProtoCommon::ERROR_VERSION_MISMATCH);
	EXPECT_NE(hello.getMagic(), ProtoCommon::PacketHello::computeMagic(REAL_VERSION_STR));
}

TEST_F(LobbyTest, MismatchedFactionChecksum)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection client;
	std::optional<uint32_t> code;
	LobbyAssetChecksums assets = lobbyAssetChecksums();

	ASSERT_FALSE(assets.factions.empty());
	assets.factions.begin()->second ^= 1u;
	server.host(sf::Socket::AnyPort);
	client.setAdvertisedChecksums(std::move(assets.factions), std::move(assets.maps));
	client.onError = [&](Lobby::Connection::Remote &, const ProtoCommon::PacketError &error) { code = error.code; };
	client.connect(sf::IpAddress::LocalHost, server.getPort(), "Ada", HSLColor{10, 20, 30});
	ASSERT_TRUE(pump(server, {&client}, [&] { return code.has_value(); }));
	EXPECT_EQ(*code, ProtoCommon::ERROR_ASSETS_MISMATCH);
	EXPECT_FALSE(client.hasJoined());
}

TEST_F(LobbyTest, MismatchedMapChecksum)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection client;
	std::optional<uint32_t> code;
	LobbyAssetChecksums assets = lobbyAssetChecksums();

	ASSERT_FALSE(assets.maps.empty());
	assets.maps.begin()->second ^= 1u;
	server.host(sf::Socket::AnyPort);
	client.setAdvertisedChecksums(std::move(assets.factions), std::move(assets.maps));
	client.onError = [&](Lobby::Connection::Remote &, const ProtoCommon::PacketError &error) { code = error.code; };
	client.connect(sf::IpAddress::LocalHost, server.getPort(), "Ada", HSLColor{10, 20, 30});
	ASSERT_TRUE(pump(server, {&client}, [&] { return code.has_value(); }));
	EXPECT_EQ(*code, ProtoCommon::ERROR_ASSETS_MISMATCH);
}

TEST_F(LobbyTest, MissingCurrentMap)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection client;
	std::optional<uint32_t> code;
	std::string map = mapForPlayers(1);
	LobbyAssetChecksums assets = lobbyAssetChecksums();

	ASSERT_FALSE(map.empty());
	ASSERT_TRUE(assets.maps.contains(map));
	server.host(sf::Socket::AnyPort);
	admin.connect(sf::IpAddress::LocalHost, server.getPort(), "Ada", HSLColor{10, 20, 30});
	ASSERT_TRUE(pump(server, {&admin}, [&] { return admin.hasJoined(); }));
	admin.changeSettings(map, LobbySettings{1.f, false, false});
	ASSERT_TRUE(pump(server, {&admin}, [&] { return admin.lobby().map == map; }));
	assets.maps.erase(map);
	client.setAdvertisedChecksums(std::move(assets.factions), std::move(assets.maps));
	client.onError = [&](Lobby::Connection::Remote &, const ProtoCommon::PacketError &error) { code = error.code; };
	client.connect(sf::IpAddress::LocalHost, server.getPort(), "Bea", HSLColor{40, 50, 60});
	ASSERT_TRUE(pump(server, {&admin, &client}, [&] { return code.has_value(); }));
	EXPECT_EQ(*code, ProtoCommon::ERROR_ASSETS_MISMATCH);
	EXPECT_FALSE(client.hasJoined());
}

TEST_F(LobbyTest, SettingChangeRejectedWhenPlayerLacksMap)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	std::optional<uint32_t> code;
	std::string current = mapForPlayers(2);
	std::string otherMap;
	LobbyAssetChecksums assets = lobbyAssetChecksums();

	ASSERT_FALSE(current.empty());
	for (const auto &[path, _] : assets.maps) {
		if (path != current) {
			otherMap = path;
			break;
		}
	}
	std::vector<Lobby::ClientConnection *> clients;

	ASSERT_FALSE(otherMap.empty());
	assets.maps.erase(otherMap);
	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	other.setAdvertisedChecksums(assets.factions, assets.maps);
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	admin.changeSettings(current, LobbySettings{1.f, false, false});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.lobby().map == current && other.lobby().map == current; }));
	admin.onError = [&](Lobby::Connection::Remote &, const ProtoCommon::PacketError &error) { code = error.code; };
	admin.changeSettings(otherMap, LobbySettings{1.f, false, false});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return code.has_value(); }));
	EXPECT_EQ(*code, ProtoCommon::ERROR_ASSETS_MISMATCH);
	EXPECT_EQ(admin.lobby().map, current);
}

TEST_F(LobbyTest, LocalhostOpensDirectV4AndUdpRelay)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection alice;
	Lobby::ClientConnection bob;
	std::vector<Lobby::ClientConnection *> clients;

	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, alice, "Alice", HSLColor{1, 2, 3}));
	ASSERT_TRUE(connectAndJoin(server, clients, bob, "Bob", HSLColor{4, 5, 6}));

	std::shared_ptr<Netplay::PeerLink> toBob = alice.openPeerLink(bob.myId());
	std::shared_ptr<Netplay::PeerLink> toAlice = bob.openPeerLink(alice.myId());

	ASSERT_TRUE(pump(server, {&alice, &bob}, [&] {
		return toBob->alive(Netplay::PeerLink::Kind::P2P4) &&
			toBob->alive(Netplay::PeerLink::Kind::UdpRelay) &&
			toAlice->alive(Netplay::PeerLink::Kind::P2P4) &&
			toAlice->alive(Netplay::PeerLink::Kind::UdpRelay);
	}));
}

TEST_F(LobbyTest, LocalhostOpensDirectV6)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection alice;
	Lobby::ClientConnection bob;
	std::vector<Lobby::ClientConnection *> clients;

	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, alice, "Alice", HSLColor{1, 2, 3}));
	ASSERT_TRUE(connectAndJoin(server, clients, bob, "Bob", HSLColor{4, 5, 6}));
	if (!alice.hasIpv6() || !bob.hasIpv6())
		GTEST_SKIP() << "IPv6 socket did not bind";

	std::shared_ptr<Netplay::PeerLink> toBob = alice.openPeerLink(bob.myId());
	std::shared_ptr<Netplay::PeerLink> toAlice = bob.openPeerLink(alice.myId());

	ASSERT_TRUE(pump(server, {&alice, &bob}, [&] {
		return toBob->alive(Netplay::PeerLink::Kind::P2P6) && toAlice->alive(Netplay::PeerLink::Kind::P2P6);
	}));
}

TEST_F(LobbyTest, SpectatorFollowsTheFirstPlayerThenIsPromoted)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	Lobby::ClientConnection spectator;
	std::string map = mapForPlayers(2);
	std::vector<Lobby::ClientConnection *> clients;

	ASSERT_FALSE(map.empty());
	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	admin.changeSettings(map, LobbySettings{1.f, false, false});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return other.lobby().map == map; }));
	admin.requestStart();
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.startedGame() && other.startedGame(); }));
	spectator.connect(sf::IpAddress::LocalHost, server.getPort(), "Cyd", HSLColor{7, 8, 9});
	ASSERT_TRUE(pump(server, {&admin, &other, &spectator}, [&] { return spectator.spectating() && spectator.spectateSource(); }));
	EXPECT_FALSE(spectator.hasJoined());
	EXPECT_EQ(*spectator.spectateSource(), admin.myId());
	EXPECT_EQ(spectator.startedGameId(), admin.startedGameId());
	EXPECT_NE(admin.startedGameId(), 0u);

	admin.spectatorFeed().addGame(admin.startedGameId(), 1);
	admin.spectatorFeed().addTick(admin.startedGameId(), 1, {{UI::SurrenderEvent{true}}}, 99);

	Netplay::SpectatorClient viewer;

	viewer.open(spectator, *spectator.spectateSource(), spectator.startedGameId());
	ASSERT_TRUE(pump(server, {&admin, &other, &spectator}, [&] {
		viewer.update();
		return viewer.buffered() > 0;
	}));

	std::vector<std::vector<ReplayAction>> actions;

	ASSERT_TRUE(viewer.next(actions));
	ASSERT_EQ(actions.size(), 1u);
	ASSERT_TRUE(std::holds_alternative<UI::SurrenderEvent>(actions[0][0]));
	admin.notifyGameEnd();
	ASSERT_TRUE(pump(server, {&admin, &other, &spectator}, [&] {
		return spectator.spectateSource() && *spectator.spectateSource() == other.myId();
	}));
	other.notifyGameEnd();
	ASSERT_TRUE(pump(server, {&admin, &other, &spectator}, [&] {
		return spectator.hasJoined() && !spectator.spectating();
	}));
	ASSERT_TRUE(spectator.players().contains(spectator.myId()));
	EXPECT_EQ(spectator.players().at(spectator.myId()).name, "Cyd");
}

TEST_F(LobbyTest, SpectatorToSpectatorForwardIsRejected)
{
	Lobby::ServerConnection server;
	Lobby::ClientConnection admin;
	Lobby::ClientConnection other;
	Lobby::ClientConnection first;
	Lobby::ClientConnection second;
	std::string map = mapForPlayers(2);
	std::vector<Lobby::ClientConnection *> clients;

	ASSERT_FALSE(map.empty());
	server.host(sf::Socket::AnyPort);
	ASSERT_TRUE(connectAndJoin(server, clients, admin, "Ada", HSLColor{10, 20, 30}));
	ASSERT_TRUE(connectAndJoin(server, clients, other, "Bea", HSLColor{40, 50, 60}));
	admin.changeSettings(map, LobbySettings{1.f, false, false});
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return other.lobby().map == map; }));
	admin.requestStart();
	ASSERT_TRUE(pump(server, {&admin, &other}, [&] { return admin.startedGame() && other.startedGame(); }));
	first.connect(sf::IpAddress::LocalHost, server.getPort(), "Cyd", HSLColor{7, 8, 9});
	second.connect(sf::IpAddress::LocalHost, server.getPort(), "Dee", HSLColor{11, 12, 13});
	ASSERT_TRUE(pump(server, {&admin, &other, &first, &second}, [&] { return first.spectating() && second.spectating(); }));
	ASSERT_EQ(admin.myId(), 1u);
	ASSERT_EQ(other.myId(), 2u);

	auto dropped = second.openForward(3);

	first.openForward(4)->send("nope", 4);
	for (int i = 0; i < 30; i++) {
		server.update();
		first.update();
		second.update();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	EXPECT_TRUE(dropped->queue.empty());
}

TEST_F(LobbyTest, ConnectToClosedPortFails)
{
	unsigned short port;
	{
		sf::TcpListener listener;

		ASSERT_EQ(listener.listen(sf::Socket::AnyPort), sf::Socket::Status::Done);
		port = listener.getLocalPort();
	}

	Lobby::ClientConnection client;
	std::string reason;

	client.onConnectFailed = [&](const std::string &why) {
		reason = why;
	};
	client.connect(sf::IpAddress::LocalHost, port, "Ada", HSLColor{1, 2, 3});

	auto start = std::chrono::steady_clock::now();

	while (reason.empty()) {
		client.update();
		if (std::chrono::steady_clock::now() - start > std::chrono::seconds(12))
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	EXPECT_FALSE(reason.empty());
	EXPECT_FALSE(client.hasJoined());
	EXPECT_FALSE(client.isConnecting());
}

TEST_F(LobbyTest, PortCanBeReboundAfterTheLobbyCloses)
{
	unsigned short port;

	{
		Lobby::ServerConnection server;
		Lobby::ClientConnection client;
		std::vector<Lobby::ClientConnection *> clients;

		server.host(0);
		port = server.getPort();
		ASSERT_TRUE(connectAndJoin(server, clients, client, "Ada", HSLColor{1, 2, 3}));
		client.leave();
		ASSERT_TRUE(pump(server, clients, [&] { return server.releaseWhenEmpty(); }));
	}

	Lobby::ServerConnection again;

	EXPECT_NO_THROW(again.host(port));
	EXPECT_EQ(again.getPort(), port);
}
