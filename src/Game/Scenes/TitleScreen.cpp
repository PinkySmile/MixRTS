//
// Created by PinkySmile on 09/11/2026.
//

#include <cstdlib>
#include <TGUI/Widgets/Button.hpp>
#include <TGUI/Widgets/EditBox.hpp>
#include <TGUI/Widgets/Label.hpp>
#include <SFML/Network/Dns.hpp>
#include <SFML/Network/IpAddress.hpp>
#include "TitleScreen.hpp"
#include "../UI/ColorPlaneWidget.hpp"
#include "../UI/ColorSliderWidget.hpp"
#include "Data/Vector.hpp"
#include "Data/Map.hpp"
#include "Data/Upgrade.hpp"
#include "Data/Animation.hpp"
#include "Data/Effect.hpp"
#include "Data/Weapon.hpp"
#include "Data/Replay.hpp"
#include "Data/SaveState.hpp"
#include "Resources/Assert.hpp"
#include "Data/Spawns.hpp"
#include "Resources/Game.hpp"
#include "UI/BaseUI.hpp"
#include "Network/Exceptions.hpp"
#include "Network/Game/Connection.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "Network/Lobby/ServerConnection.hpp"
#include "Network/Transport/MatchTransport.hpp"

#define DEFAULT_MAP "d2k:maps/0PLAY0"

namespace {
	std::optional<unsigned short> parsePort(const std::string &text, bool allowZero)
	{
		if (text.empty())
			return std::nullopt;

		char *end = nullptr;
		unsigned long value = std::strtoul(text.c_str(), &end, 10);

		if (end == text.c_str() || *end || value > 65535)
			return std::nullopt;
		if (!allowZero && value == 0)
			return std::nullopt;
		return static_cast<unsigned short>(value);
	}

	std::optional<sf::IpAddress> resolveHost(const std::string &text)
	{
		auto resolved = sf::Dns::resolve(text);

		if (!resolved || resolved->empty())
			return std::nullopt;
		for (const sf::IpAddress &address : *resolved)
			if (!address.isV6())
				return address;
		return resolved->front();
	}
}

#define MAP_CHOOSE_SIZE 300

static void startNetworkMatch(Lobby::ClientConnection &conn, const GameStartParams &params, bool spectator)
{
	if (spectator) {
		auto *args = new SpectatorArguments();

		args->startParams = params;
		args->gameId = conn.startedGameId();
		game->scene.switchScene("spectator_in_game", args);
		return;
	}

	const std::vector<uint8_t> &order = conn.playerOrder();
	std::vector<Netplay::PeerEndpoint> peers;
	size_t local = 0;

	for (size_t i = 0; i < order.size(); i++) {
		if (order[i] == conn.myId())
			local = i;
		else
			peers.push_back(Netplay::PeerEndpoint{
				order[i],
				i,
				std::make_shared<Netplay::MatchTransport>(conn.openPeerLink(order[i]), conn.startedGameId())
			});
	}

	auto net = std::make_shared<Netplay::Connection>(std::move(peers), local, params.settings.speed);

	game->net = net;
	conn.onPlayerLeft = [net](uint8_t id) {
		net->peerLeft(id);
	};

	auto *args = new InGameArguments();

	args->startParams = params;
	for (size_t i = 0; i < args->startParams.players.size(); i++)
		args->startParams.players[i].control = i == local;
	args->net = std::move(net);
	game->scene.switchScene("in_game", args);
}

void TitleScreen::_joinLobby(sf::IpAddress addr, unsigned short port)
{
	auto lobby = std::make_shared<Lobby::ClientConnection>();

	this->_lobby = lobby;
	game->lobby = lobby;
	this->_bindLobby();
	lobby->connect(addr, port, game->settings.playerName, game->settings.playerColor);
	this->_initConnecting("Connecting to " + addr.toString() + ":" + std::to_string(port) + "...");
	game->logger.info("Joining lobby " + addr.toString() + ":" + std::to_string(port) + " as " + game->settings.playerName);
}

GameStartArgs &TitleScreen::_lobbyArgs()
{
	return this->_network ? this->_netArgs : game->lobbySettings;
}

void TitleScreen::_syncNetPlayers()
{
	this->_netArgs = game->lobby->lobby();
	this->_netPlayers.clear();

	const std::map<uint8_t, Lobby::LobbyPlayer> &players = game->lobby->players();

	for (uint8_t id : game->lobby->playerOrder())
		this->_netPlayers.push_back(players.at(id));
}

void TitleScreen::_commitNet(size_t index, const std::function<void (PlayerArg &)> &edit)
{
	if (!game->lobby || !game->lobby->hasJoined() || index >= this->_netPlayers.size())
		return;

	uint8_t id = this->_netPlayers[index].id;

	if (id != game->lobby->myId() && !game->lobby->isAdmin())
		return;

	PlayerArg arg = game->lobby->players().at(id).arg;

	edit(arg);
	if (id == game->lobby->myId())
		game->lobby->updateSelf(arg);
	else
		game->lobby->updatePlayer(id, arg);
}

void TitleScreen::_applyNetControls()
{
	if (!this->_network)
		return;
	assert_exp(game->lobby && game->lobby->hasJoined());

	auto start = this->_panel->get<tgui::Button>("Start");
	auto change = this->_panel->get<tgui::Button>("MapChange");
	bool admin = game->lobby->isAdmin();

	if (start)
		start->setEnabled(admin && !game->lobby->lobby().map.empty());
	if (change)
		change->setEnabled(admin);
}

void TitleScreen::_refreshNetLobby()
{
	if (!this->_network)
		return;
	assert_exp(game->lobby && game->lobby->hasJoined());

	auto players = this->_panel->get<tgui::Panel>("Players");
	auto start = this->_panel->get<tgui::Button>("Start");

	// Need to check this because in map selection they are removed
	this->_syncNetPlayers();
	if (!players || !start)
		return;
	this->_addPlayerPanels(players, start);
	this->_updatePlayerList(start);
}

void TitleScreen::_refreshNetSettings()
{
	auto settings = this->_panel->get<tgui::Panel>("Settings");
	if (!settings)
		return;
	auto mapPanel = this->_panel->get<tgui::Panel>("Map");
	auto size = this->_panel->get<tgui::Label>("MapSize");
	auto name = this->_panel->get<tgui::Label>("MapName");
	auto origin = this->_panel->get<tgui::Label>("MapOrigin");
	auto author = this->_panel->get<tgui::Label>("MapAuthor");
	auto objects = this->_panel->get<tgui::Label>("MapObjects");
	auto map = mapPanel->get<tgui::Picture>("MapPic");

	this->_updateSettings(settings);
	if (this->_map.preview.getSize().x != 0)
		this->_updateMapLobby(map, size, name, origin, author, objects, mapPanel->getSize());
}

void TitleScreen::_onNetSettings()
{
	assert_exp(game->lobby && game->lobby->hasJoined());

	std::string previous = this->_netArgs.map;

	this->_syncNetPlayers();
	if (this->_netArgs.map != previous && !this->_netArgs.map.empty())
		try {
			this->_map.load(this->_netArgs.map);
		} catch (const std::exception &error) {
			dispMsg(*this->_panel, "Error", std::string("Could not load the map: ") + error.what());
		}
	if (!this->_network)
		return;
	this->_refreshNetSettings();
}

void TitleScreen::_showNetLobby()
{
	this->_network = true;
	this->_syncNetPlayers();
	if (!this->_netArgs.map.empty()) {
		try {
			this->_map.load(this->_netArgs.map);
		} catch (const std::exception &error) {
			this->_leaveNetLobby(std::string("Could not load the map: ") + error.what());
			return;
		}
	} else {
		this->_map = MapInfo{};
		if (game->lobby->isAdmin())
			game->lobby->changeSettings(DEFAULT_MAP, this->_netArgs.settings);
	}
	this->_initLobby();
}

void TitleScreen::_initConnecting(const std::string &text)
{
	auto label = tgui::Label::create(text);
	auto cancel = tgui::Button::create("Cancel");

	this->_network = false;
	this->_playerPanels.clear();
	this->_mapPanels.clear();
	this->_mapContainer.reset();
	this->_panel->removeAllWidgets();
	label->setTextSize(20);
	label->setPosition("(&.w - w) / 2", "(&.h - h) / 2 - 24");
	cancel->setSize(120, 30);
	cancel->setPosition("(&.w - w) / 2", "(&.h - h) / 2 + 16");
	cancel->onClick([this] {
		this->_leaveNetLobby();
	});
	this->_panel->add(label);
	this->_panel->add(cancel);
}

void TitleScreen::_bindLobby()
{
	assert_exp(game->lobby);

	auto lobby = game->lobby;

	lobby->onJoined = [this] {
		this->_showNetLobby();
	};
	lobby->onPlayerJoin = [this](const Lobby::LobbyPlayer &) {
		this->_refreshNetLobby();
	};
	lobby->onPlayerUpdate = [this](const Lobby::LobbyPlayer &) {
		this->_refreshNetLobby();
	};
	lobby->onPlayerLeft = [this](uint8_t) {
		this->_refreshNetLobby();
	};
	lobby->onSettingsChanged = [this] {
		this->_onNetSettings();
	};
	lobby->onGameStart = [lobby](const GameStartParams &params, bool spectator) {
		startNetworkMatch(*lobby, params, spectator);
	};
	lobby->onConnectFailed = [this](const std::string &why) {
		this->_leaveNetLobby("Could not connect: " + why);
	};
	lobby->onError = [this](Lobby::Connection::Remote &, const ProtoCommon::PacketError &error) {
		// A relay packet for someone who just left is rejected. That is not a lobby error.
		if (error.offendingPacket == ProtoLobby::OPCODE_FORWARD)
			return;

		std::string reason = error.code < ProtoCommon::errorStrings.size() ? ProtoCommon::errorStrings[error.code] : "Unknown error";

		game->logger.error("Leaving lobby: " + reason);
		if (!game->lobby || !game->lobby->hasJoined())
			this->_leaveNetLobby(reason);
		else
			dispMsg(*this->_panel, "Error", reason);
	};
	lobby->onDisconnect = [this](Lobby::Connection::Remote &) {
		this->_leaveNetLobby("Disconnected from the lobby");
	};
}

void TitleScreen::_unbindLobby()
{
	if (!game->lobby)
		return;

	Lobby::ClientConnection &lobby = *game->lobby;

	lobby.onJoined = nullptr;
	lobby.onPlayerJoin = nullptr;
	lobby.onPlayerUpdate = nullptr;
	lobby.onPlayerLeft = nullptr;
	lobby.onSettingsChanged = nullptr;
	lobby.onGameStart = nullptr;
	lobby.onConnectFailed = nullptr;
	lobby.onError = nullptr;
	lobby.onDisconnect = nullptr;
}

void TitleScreen::_leaveNetLobby(std::optional<std::string> message)
{
	if (this->_leavePending)
		return;
	this->_leavePending = true;
	this->_leaveMessage = std::move(message);
	if (message)
		game->logger.info("Leave lobby: " + *message);
	if (game->lobby) {
		this->_unbindLobby();
		game->lobby->leave();
	}
}

void TitleScreen::_openPlayDialog()
{
	auto win = openWindowWithFocus(*this->_panel, 280, 130);
	auto create = tgui::Button::create("Create a lobby");
	auto join = tgui::Button::create("Join a lobby");

	win->setTitle("Play");
	create->setSize({240, 30});
	create->setPosition({20, 16});
	join->setSize({240, 30});
	join->setPosition({20, 56});
	create->onClick([this, win] {
		win->close();
		this->_openHostDialog();
	});
	join->onClick([this, win] {
		win->close();
		this->_openJoinDialog();
	});
	win->add(create);
	win->add(join);
}

void TitleScreen::_openHostDialog()
{
	auto win = openWindowWithFocus(*this->_panel, 320, 180);
	auto tcpLabel = tgui::Label::create("TCP port");
	auto udpLabel = tgui::Label::create("UDP port (empty = same as TCP)");
	auto tcp = tgui::EditBox::create();
	auto udp = tgui::EditBox::create();
	auto create = tgui::Button::create("Create");

	win->setTitle("Create a lobby");
	tcp->setInputValidator("[0-9]*");
	udp->setInputValidator("[0-9]*");
	if (game->lastPort)
		tcp->setText(std::to_string(game->lastPort));
	tcpLabel->setPosition({16, 12});
	tcp->setPosition({16, 32});
	tcp->setSize({288, 24});
	udpLabel->setPosition({16, 64});
	udp->setPosition({16, 84});
	udp->setSize({288, 24});
	create->setPosition({16, 122});
	create->setSize({288, 28});
	create->onClick([this, win, tcp, udp] {
		std::optional<unsigned short> tcpPort = parsePort(tcp->getText().toStdString(), true);

		if (!tcpPort) {
			dispMsg(*this->_panel, "Error", "Enter a TCP port between 0 and 65535.");
			return;
		}

		unsigned short udpPort = *tcpPort;

		if (!udp->getText().empty()) {
			std::optional<unsigned short> parsed = parsePort(udp->getText().toStdString(), true);

			if (!parsed) {
				dispMsg(*this->_panel, "Error", "Enter a UDP port between 0 and 65535.");
				return;
			}
			udpPort = *parsed;
		}
		win->close();
		this->_hostLobby(*tcpPort, udpPort);
	});
	win->add(tcpLabel);
	win->add(tcp);
	win->add(udpLabel);
	win->add(udp);
	win->add(create);
}

void TitleScreen::_openJoinDialog()
{
	auto win = openWindowWithFocus(*this->_panel, 320, 180);
	auto addrLabel = tgui::Label::create("Address");
	auto portLabel = tgui::Label::create("TCP port");
	auto addr = tgui::EditBox::create();
	auto port = tgui::EditBox::create();
	auto join = tgui::Button::create("Join");

	win->setTitle("Join a lobby");
	port->setInputValidator("[0-9]*");
	addr->setText(game->lastIp);
	if (game->lastPort)
		port->setText(std::to_string(game->lastPort));
	addrLabel->setPosition({16, 12});
	addr->setPosition({16, 32});
	addr->setSize({288, 24});
	portLabel->setPosition({16, 64});
	port->setPosition({16, 84});
	port->setSize({288, 24});
	join->setPosition({16, 122});
	join->setSize({288, 28});
	join->onClick([this, win, addr, port] {
		std::string host = addr->getText().toStdString();
		std::optional<sf::IpAddress> resolved = resolveHost(host);

		if (!resolved) {
			dispMsg(*this->_panel, "Error", "Could not resolve \"" + host + "\".");
			return;
		}

		std::optional<unsigned short> tcpPort = parsePort(port->getText().toStdString(), false);

		if (!tcpPort) {
			dispMsg(*this->_panel, "Error", "Enter a TCP port between 1 and 65535.");
			return;
		}
		game->lastIp = host;
		game->lastPort = *tcpPort;
		win->close();
		this->_joinLobby(*resolved, *tcpPort);
	});
	win->add(addrLabel);
	win->add(addr);
	win->add(portLabel);
	win->add(port);
	win->add(join);
}

void TitleScreen::_hostLobby(unsigned short tcp, unsigned short udp)
{
	try {
		auto server = std::make_shared<Lobby::ServerConnection>();

		server->host(tcp, udp);
		game->lobbyServer = server;
		game->hosting = true;
		game->lastPort = server->getPort();
		this->_joinLobby(sf::IpAddress::LocalHost, server->getPort());
	} catch (const NetworkException &error) {
		game->lobbyServer.reset();
		game->hosting = false;
		dispMsg(*this->_panel, "Error", error.what());
	}
}

void TitleScreen::_initTitle()
{
	this->_network = false;
	this->_panel->loadWidgetsFromFile("assets/gui/title.gui");

	auto play = this->_panel->get<tgui::Button>("Play");
	auto replay = this->_panel->get<tgui::Button>("Replay");
	auto load = this->_panel->get<tgui::Button>("Load");
	auto settings = this->_panel->get<tgui::Button>("Settings");
	auto debug = this->_panel->get<tgui::Button>("Debug");
	auto syncTest = this->_panel->get<tgui::Button>("SyncTest");
	auto quit = this->_panel->get<tgui::Button>("Quit");

#ifndef _DEBUG
	debug->setVisible(false);
	syncTest->setVisible(false);
#endif
	play->onClick([this] {
		this->_openPlayDialog();
	});
	replay->onClick([this] {
		this->_openReplayDialog("replay_in_game");
	});
	syncTest->onClick([this] {
		this->_openReplayDialog("sync_test_in_game");
	});
	load->onClick([this] {
		this->_openLoadDialog();
	});
	settings->onClick([] {

	});
	debug->onClick([this] {
		this->_playerPanels.clear();
		game->lobbySettings.players.clear();
		game->lobbySettingsValid = true;
		if (game->lobbySettings.map.empty())
			game->lobbySettings.map = DEFAULT_MAP;
		this->_map.load(game->lobbySettings.map);
		this->_initLobby();
	});
	quit->onClick([] {
		game->screen->close();
	});
}

void TitleScreen::_updateMapLobby(
	tgui::Picture::Ptr map,
	tgui::Label::Ptr size,
	tgui::Label::Ptr name,
	tgui::Label::Ptr origin,
	tgui::Label::Ptr author,
	tgui::Label::Ptr objects,
	Vector2u maxSize
)
{
	tgui::Texture tt;
	tt.loadFromPixelData(this->_map.preview.getSize(), this->_map.preview.getPixelsPtr(), {}, {}, false);

	Vector2f imgSize = tt.getImageSize();
	map->getRenderer()->setTexture(tt);
	assert_eq(maxSize.x, maxSize.y);
	if (imgSize.x > imgSize.y) {
		imgSize.y *= maxSize.x / imgSize.x;
		imgSize.x = maxSize.x;
	} else {
		imgSize.x *= maxSize.y / imgSize.y;
		imgSize.y = maxSize.y;
	}
	map->setSize(static_cast<tgui::Vector2f>(imgSize));
	size->setText(
		std::to_string(this->_map.gridSize.x) + "x" + std::to_string(this->_map.gridSize.y) +
		" (" + std::to_string(this->_map.tileSize.x * this->_map.gridSize.x) +
		"x" + std::to_string(this->_map.tileSize.y * this->_map.gridSize.y) + ")"
	);
	name->setText(this->_map.name);
	origin->setText("From " + this->_map.origin);
	author->setText("Made by " + this->_map.author);
	objects->setText(""); // TODO:
}

void TitleScreen::_addPlayerPanels(tgui::Panel::Ptr players, tgui::Button::Ptr start)
{
	const std::vector<tgui::Widget::Ptr> &w = players->getWidgets();
	size_t count = this->_lobbyArgs().players.size();

	// Dropping the last row would keep a leaver's widgets and throw the indices off.
	if (this->_network && this->_playerPanels.size() != count) {
		this->_refreshing = true;
		while (!this->_playerPanels.empty()) {
			players->remove(w[w.size() - 1]);
			this->_playerPanels.pop_back();
		}
		this->_refreshing = false;
	}
	while (w.size() > count + 1) {
		players->remove(w[w.size() - 1]);
		this->_playerPanels.pop_back();
	}
	while (w.size() < count + 1) {
		char characters[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz@&$~'^¨*";
		static_assert(sizeof(characters) - 1 >= MAX_TEAM_COUNT);
		size_t index = this->_playerPanels.size();
		this->_playerPanels.emplace_back();
		PlayerUI &p = this->_playerPanels.back();
		p.panel = tgui::Panel::create({"100%", 30});
		p.panel->loadWidgetsFromFile("assets/gui/player_entry.gui");

		p.player = p.panel->get<tgui::Button>("Player");
		p.faction = p.panel->get<tgui::ComboBox>("Faction");
		p.color = p.panel->get<tgui::Button>("Color");
		p.team = p.panel->get<tgui::ComboBox>("Team");
		p.spawn = p.panel->get<tgui::ComboBox>("Spawn");

		for (auto &key : game->modManager.getFactionList())
			if (game->modManager.getFaction(key).isSelectable())
				p.faction->addItem(key, key);
		for (size_t i = 0; i < MAX_TEAM_COUNT; i++)
			p.team->addItem(characters[i]);
		p.spawn->addItem("-");
		for (size_t i = 0; i < this->_map.startAreas.size(); i++)
			p.spawn->addItem(characters[i]);
		p.spawn->addItem("Custom");

		p.player->onClick([this, players, start, index] {
			if (this->_network)
				return;
			game->lobbySettings.players.erase(game->lobbySettings.players.begin() + index);
			game->lobbySettings.players[0].control = true;
			this->_addPlayerPanels(players, start);
			this->_updatePlayerList(start);
		});
		p.color->onClick([this, index] {
			if (this->_network && (index >= this->_netPlayers.size() || (this->_netPlayers[index].id != game->lobby->myId() && !game->lobby->isAdmin())))
				return;
			this->_openColorWindow(index);
		});
		p.faction->onItemSelect([index, this](const tgui::String &, const tgui::String &id) {
			if (this->_refreshing)
				return;
			if (this->_network) {
				this->_commitNet(index, [&](PlayerArg &arg) {
					arg.faction = id.toStdString();
				});
				return;
			}
			game->lobbySettings.players[index].faction = id.toStdString();
			this->_anim = 0;
		});
		p.team->onItemSelect([index, this](int i) {
			if (this->_refreshing || i < 0)
				return;
			if (this->_network) {
				this->_commitNet(index, [&](PlayerArg &arg) {
					arg.team = static_cast<char>(i);
				});
				return;
			}
			game->lobbySettings.players[index].team = i;
		});
		p.spawn->onItemSelect([this, index](int i) {
			if (this->_refreshing || i < 0)
				return;

			auto apply = [&](PlayerArg &arg) {
				if (i == 0) {
					arg.spawnPoint.reset();
					arg.spawnPointIndex.reset();
				} else if (static_cast<size_t>(i) == this->_map.startAreas.size() + 1) {
					arg.spawnPoint = this->_map.startAreas.empty() ? Vector2u{0, 0} : this->_map.startAreas[0];
					arg.spawnPointIndex.reset();
				} else {
					arg.spawnPoint.reset();
					arg.spawnPointIndex = i - 1;
				}
			};

			if (this->_network) {
				this->_commitNet(index, apply);
				return;
			}
			apply(game->lobbySettings.players[index]);
		});

		if (index == 0)
			p.panel->setPosition(0, 10);
		else
			p.panel->setPosition(0, tgui::Layout{"Player" + std::to_string(index) + ".y + Player" + std::to_string(index) + ".h"});
		players->add(p.panel, "Player" + std::to_string(index + 1));
	}

	if (count == 0)
		players->get<tgui::Panel>("AddPlayer")->setPosition(0, 10);
	else
		players->get<tgui::Panel>("AddPlayer")->setPosition(
			0, tgui::Layout{
				"Player" + std::to_string(count) + ".y + "
				"Player" + std::to_string(count) + ".h"
			}
		);
}

void TitleScreen::_updatePlayerList(tgui::Button::Ptr start)
{
	GameStartArgs &args = this->_lobbyArgs();

	if (start && !this->_network)
		start->setEnabled(!args.players.empty());
	this->_refreshing = true;
	for (size_t i = 0; i < this->_playerPanels.size() && i < args.players.size(); i++) {
		auto &p = this->_playerPanels[i];
		auto &pl = args.players[i];
		HSLColor c = pl.color;
		c.l /= 2;
		Color color = c.toRGB();
		bool editable = true;

		p.color->getRenderer()->setBackgroundColor(color);
		p.color->getRenderer()->setBackgroundColorDisabled(color);
		p.color->getRenderer()->setBackgroundColorDown(color);
		p.color->getRenderer()->setBackgroundColorDownDisabled(color);
		p.color->getRenderer()->setBackgroundColorDownFocused(color);
		p.color->getRenderer()->setBackgroundColorDownHover(color);
		p.color->getRenderer()->setBackgroundColorFocused(color);
		p.color->getRenderer()->setBackgroundColorHover(color);
		if (this->_network && i < this->_netPlayers.size()) {
			const Lobby::LobbyPlayer &slot = this->_netPlayers[i];
			std::string text = slot.name;

			if (slot.admin)
				text += " (admin)";
			if (game->lobby && slot.id == game->lobby->myId())
				text += " (you)";
			p.player->setText(text);
			editable = game->lobby && (slot.id == game->lobby->myId() || game->lobby->isAdmin());
		} else
			p.player->setText("Player " + std::to_string(i + 1));
		p.player->setEnabled(!this->_network);
		p.faction->setEnabled(editable);
		p.color->setEnabled(editable);
		p.team->setEnabled(editable);
		p.spawn->setEnabled(editable);
		p.faction->setSelectedItemById(pl.faction);
		p.team->setSelectedItemByIndex(pl.team);
		if (pl.spawnPoint)
			p.spawn->setSelectedItemByIndex(this->_map.startAreas.size() + 1);
		else if (pl.spawnPointIndex)
			p.spawn->setSelectedItemByIndex(*pl.spawnPointIndex + 1);
		else
			p.spawn->setSelectedItemByIndex(0);
	}
	this->_refreshing = false;
	if (this->_network)
		this->_applyNetControls();
}

void TitleScreen::_updateSettings(tgui::Panel::Ptr panel)
{
	auto &args = this->_lobbyArgs();
	auto shortGame = panel->get<tgui::CheckBox>("ShortGame");
	auto randomSpawn = panel->get<tgui::CheckBox>("RandomSpawn");
	auto prioritizeFps = panel->get<tgui::CheckBox>("PrioritizeFps");
	auto speed = panel->get<tgui::EditBoxSlider>("Speed");

	this->_refreshing = true;
	speed->setValue(args.settings.speed);
	shortGame->setChecked(args.settings.shortGame);
	randomSpawn->setChecked(args.settings.randomSpawn);
	prioritizeFps->setChecked(args.settings.prioritizeFps);
	this->_refreshing = false;
}

void TitleScreen::_placeMapsInPanel()
{
	if (!this->_mapContainer)
		return;

	Vector2f size = this->_mapContainer->getInnerSize();
	if (size.x == 0)
		return;

	unsigned nbPerLine = (size.x - 15) / (MAP_CHOOSE_SIZE + 10);
	float width = std::floor((size.x - 15) / nbPerLine - 10);

	for (size_t i = 0; i < this->_mapPanels.size(); i++) {
		const auto &panel = this->_mapPanels[i];

		panel->setSize({ width, (MAP_CHOOSE_SIZE + 50) });
		panel->setPosition({
			10 + i % nbPerLine * (width + 10),
			10 + i / nbPerLine * (MAP_CHOOSE_SIZE + 50)
		});
	}
}

void TitleScreen::_initMapSelect()
{
	this->_mapPanels.clear();
	this->_panel->removeAllWidgets();
	auto panel = tgui::ScrollablePanel::create();
	auto &maps = game->modManager.getMaps();

	this->_mapContainer = panel;
	this->_panel->add(this->_mapContainer);
	for (const auto &map : maps) {
		auto mapPanel = tgui::ScrollablePanel::create();
		auto name = tgui::Button::create(map.name);
		auto size = tgui::Label::create(
			std::to_string(map.gridSize.x) + "x" + std::to_string(map.gridSize.y) +
			" (" + std::to_string(map.tileSize.x * map.gridSize.x) +
			"x" + std::to_string(map.tileSize.y * map.gridSize.y) + ")"
		);
		tgui::Texture tt;
		tt.loadFromPixelData(map.preview.getSize(), map.preview.getPixelsPtr(), {}, {}, false);
		auto preview = tgui::Picture::create(tt);
		Vector2f imgSize = tt.getImageSize();

		if (imgSize.x > imgSize.y) {
			imgSize.y *= MAP_CHOOSE_SIZE / imgSize.x;
			imgSize.x = MAP_CHOOSE_SIZE;
		} else {
			imgSize.x *= MAP_CHOOSE_SIZE / imgSize.y;
			imgSize.y = MAP_CHOOSE_SIZE;
		}
		preview->setPosition({ "(&.w - w) / 2", "(&.w - h) / 2" });
		preview->setSize(imgSize.operator tgui::Vector2f());
		name->setPosition({ "(&.w - w) / 2", "&.h - h - 25" });
		name->setSize({ "100% - 20", 20});
		name->onClick([this, &map] {
			game->lobbySettings.map = map.path;
			if (this->_network) {
				if (game->lobby && game->lobby->hasJoined())
					game->lobby->changeSettings(map.path, game->lobby->lobby().settings);
				this->_initLobby();
				return;
			}
			this->_map.load(game->lobbySettings.map);
			this->_initLobby();
		});
		size->setPosition({ "(&.w - w) / 2", "&.h - h - 5" });
		mapPanel->getRenderer()->setBorders({1, 1, 1, 1});
		mapPanel->add(preview);
		mapPanel->add(name);
		mapPanel->add(size);
		panel->add(mapPanel);
		this->_mapPanels.push_back(mapPanel);
	}
	this->_placeMapsInPanel();
}

void TitleScreen::_initLobby()
{
	this->_panel->loadWidgetsFromFile("assets/gui/lobby.gui");
	this->_mapPanels.clear();
	this->_playerPanels.clear();
	this->_mapContainer.reset();

	auto leave = this->_panel->get<tgui::Button>("Leave");
	auto start = this->_panel->get<tgui::Button>("Start");
	auto change = this->_panel->get<tgui::Button>("MapChange");
	auto zoom = this->_panel->get<tgui::Button>("MapZoom");
	auto chat = this->_panel->get<tgui::ChatBox>("ChatBox");
	auto players = this->_panel->get<tgui::Panel>("Players");
	auto settings = this->_panel->get<tgui::Panel>("Settings");
	auto mapPanel = this->_panel->get<tgui::Panel>("Map");
	auto size = this->_panel->get<tgui::Label>("MapSize");
	auto name = this->_panel->get<tgui::Label>("MapName");
	auto origin = this->_panel->get<tgui::Label>("MapOrigin");
	auto author = this->_panel->get<tgui::Label>("MapAuthor");
	auto objects = this->_panel->get<tgui::Label>("MapObjects");
	auto map = mapPanel->get<tgui::Picture>("MapPic");
	auto shortGame = settings->get<tgui::CheckBox>("ShortGame");
	auto randomSpawn = settings->get<tgui::CheckBox>("RandomSpawn");
	auto prioritizeFps = settings->get<tgui::CheckBox>("PrioritizeFps");
	auto speed = settings->get<tgui::EditBoxSlider>("Speed");
	auto panel = tgui::Panel::create({"100%", 30});
	auto addPlayer = tgui::Button::create("+");

	addPlayer->setPosition(10, 0);
	addPlayer->setSize("&.w - 362", 20);
	panel->add(addPlayer);
	panel->setPosition(0, 10);
	players->add(panel, "AddPlayer");
	if (this->_network)
		panel->setVisible(false);
	this->_addPlayerPanels(players, start);
	this->_updateSettings(settings);
	addPlayer->onClick([this, players, start] {
		if (this->_network)
			return;
		auto list = game->modManager.getFactionList();
		auto it = std::ranges::find_if(list, [] (const std::string &id){
			return game->modManager.getFaction(id).isSelectable();
		});
		HSLColor color = game->settings.playerColor;

		if (!game->lobbySettings.players.empty())
			color = HSLColor(
				random_distrib(game->random, 0, 360),
				random_distrib(game->random, 0, 1000),
				random_distrib(game->random, 0, 1000)
			);

		game->lobbySettings.players.push_back(PlayerArg{
			*it,
			{},
			{},
			color,
			static_cast<char>(game->lobbySettings.players.size()),
			game->lobbySettings.players.empty()
		});
		this->_addPlayerPanels(players, start);
		this->_updatePlayerList(start);
	});
	start->onClick([this] {
		if (this->_network) {
			if (game->lobby && game->lobby->isAdmin())
				game->lobby->requestStart();
			return;
		}

		auto params = new InGameArguments();

		params->reportProgressA = [](const std::string &){};
		params->startParams.map = game->lobbySettings.map;
		params->startParams.seed = game->random();
		params->startParams.settings = game->lobbySettings.settings;
		genSpawns(game->lobbySettings.players, params->startParams);
		game->scene.switchScene("in_game", params);
	});
	leave->onClick([this] {
		if (this->_network) {
			this->_leaveNetLobby();
			return;
		}
		game->lobbySettingsValid = false;
		this->_initTitle();
	});
	change->onClick([this] {
		this->_initMapSelect();
	});

	shortGame->onChange([this](bool v) {
		if (this->_refreshing)
			return;

		auto &args = this->_lobbyArgs();

		args.settings.shortGame = v;
		game->lobbySettings.settings.shortGame = v;
		if (game->lobby)
			game->lobby->changeSettings(game->lobby->lobby().map, args.settings);
	});
	randomSpawn->onChange([this](bool v) {
		if (this->_refreshing)
			return;

		auto &args = this->_lobbyArgs();

		args.settings.randomSpawn = v;
		game->lobbySettings.settings.randomSpawn = v;
		if (game->lobby)
			game->lobby->changeSettings(game->lobby->lobby().map, args.settings);
	});
	prioritizeFps->onChange([this](bool v) {
		if (this->_refreshing)
			return;

		auto &args = this->_lobbyArgs();

		args.settings.prioritizeFps = v;
		game->lobbySettings.settings.prioritizeFps = v;
		if (game->lobby)
			game->lobby->changeSettings(game->lobby->lobby().map, args.settings);
	});
	speed->onValueChange([this] (float v){
		if (this->_refreshing)
			return;

		auto &args = this->_lobbyArgs();

		args.settings.speed = v;
		game->lobbySettings.settings.speed = v;
		if (game->lobby)
			game->lobby->changeSettings(game->lobby->lobby().map, args.settings);
	});

	this->_updatePlayerList(start);
	if (this->_map.preview.getSize().x != 0)
		this->_updateMapLobby(map, size, name, origin, author, objects, mapPanel->getSize());
}

void TitleScreen::_openReplayDialog(const std::string &scene)
{
	auto window = openFileDialog("Open replay", game->data/ "replays");

	window->setFileTypeFilters({ {"Replay file (*.replay)", {"*.replay"}}, {"All files", {}} }, 0);
	window->onFileSelect([this, scene](const std::vector<tgui::Filesystem::Path> &arr){
		try {
			this->_loadReplay(arr[0], scene);
		} catch (std::exception &e) {
			dispMsg(game->gui, "Replay loading failed", "This replay is invalid, corrupted or was created for a different version of the game: " + std::string(e.what()));
		}
	});
}

void TitleScreen::_updateImage()
{
	auto &anim = this->_animShowing->first.getPreview()[this->_anim];
	Vector2f offset = anim.getOffset() - this->_animShowing->first.getPreviewSize() / 2;
	tgui::Texture t;
	sf::Image img = anim.getSprite(game->screen->getRenderTarget(), {0, 0}).sprite.getTexture().copyToImage();

	t.loadFromPixelData(img.getSize(), img.getPixelsPtr());
	this->_animShowing->second->setPosition({
		tgui::Layout("&.w / 2 + " + std::to_string(offset.x)),
		tgui::Layout("&.h / 2 + " + std::to_string(offset.y))
	});
	this->_animShowing->second->getRenderer()->setTexture(t);
	this->_animShowing->second->setSize({
		t.getImageSize().x,
		t.getImageSize().y
	});
}

void TitleScreen::_openColorWindow(size_t i)
{
	auto win = openWindowWithFocus(*this->_panel, 650, 390);
	auto plane = ColorPlaneWidget::create();
	auto slider = ColorSliderWidget::create(true);
	auto picture = tgui::Picture::create();
	auto panel = tgui::Panel::create();
	const PlayerArg &current = this->_lobbyArgs().players[i];
	auto pending = std::make_shared<HSLColor>(current.color);
	auto sent = std::make_shared<bool>(false);
	auto c = [this, i, pending, sent] {
		if (this->_network && !*sent) {
			*sent = true;
			this->_commitNet(i, [&](PlayerArg &arg) {
				arg.color = *pending;
			});
		}
		this->_anim = 0;
		this->_animTimer = 0;
		this->_plane.reset();
		this->_slider.reset();
		this->_animShowing.reset();
	};

	win->setTitle("Edit color");
	panel->getRenderer()->setBackgroundColor(tgui::Color{0x80, 0x80, 0x80});
	this->_animShowing.emplace(
		game->modManager.getFaction(current.faction),
		picture
	);
	for (auto &anim : this->_animShowing->first.getPreview())
		anim.setColor(current.color);
	win->add(plane);
	win->add(slider);
	win->add(panel);
	win->onClose(c);
	win->onEscapeKeyPress(c);
	this->_panel->get<tgui::Panel>("BackPanel")->onClick(c);
	panel->add(picture);
	this->_updateImage();
	this->_slider = slider;
	this->_plane = plane;

	plane->setPosition({10, 10});
	plane->setSize({ 350, 350});
	plane->setColor(current.color);
	slider->setPosition({370, 10});
	slider->setSize({ 20, 350});
	slider->setColor(current.color);
	panel->setPosition({410, 10});
	panel->setSize({"&.w - x - 10", 350});

	plane->onChanged([this, i, pending, s = std::weak_ptr(slider)](const HSLColor &hcolor){
		for (auto &anim : this->_animShowing->first.getPreview())
			anim.setColor(hcolor);
		s.lock()->setColor(hcolor);
		this->_updateImage();

		auto &p = this->_playerPanels[i];
		HSLColor c = hcolor;
		c.l /= 2;
		Color color = c.toRGB();

		p.color->getRenderer()->setBackgroundColor(color);
		p.color->getRenderer()->setBackgroundColorDisabled(color);
		p.color->getRenderer()->setBackgroundColorDown(color);
		p.color->getRenderer()->setBackgroundColorDownDisabled(color);
		p.color->getRenderer()->setBackgroundColorDownFocused(color);
		p.color->getRenderer()->setBackgroundColorDownHover(color);
		p.color->getRenderer()->setBackgroundColorFocused(color);
		p.color->getRenderer()->setBackgroundColorHover(color);
		*pending = hcolor;
		if (!this->_network) {
			game->lobbySettings.players[i].color = hcolor;
			if (i == 0) {
				game->settings.playerColor = hcolor;
				game->settings.save();
			}
		} else if (i < this->_netPlayers.size() && this->_netPlayers[i].id == game->lobby->myId()) {
			game->settings.playerColor = hcolor;
			game->settings.save();
		}
	});
	slider->onChanged([this, i, pending, s = std::weak_ptr(plane)](const HSLColor &hcolor){
		for (auto &anim : this->_animShowing->first.getPreview())
			anim.setColor(hcolor);
		s.lock()->setColor(hcolor);
		this->_updateImage();

		auto &p = this->_playerPanels[i];
		HSLColor c = hcolor;
		c.l /= 2;
		Color color = c.toRGB();

		p.color->getRenderer()->setBackgroundColor(color);
		p.color->getRenderer()->setBackgroundColorDisabled(color);
		p.color->getRenderer()->setBackgroundColorDown(color);
		p.color->getRenderer()->setBackgroundColorDownDisabled(color);
		p.color->getRenderer()->setBackgroundColorDownFocused(color);
		p.color->getRenderer()->setBackgroundColorDownHover(color);
		p.color->getRenderer()->setBackgroundColorFocused(color);
		p.color->getRenderer()->setBackgroundColorHover(color);
		*pending = hcolor;
		if (!this->_network)
			game->lobbySettings.players[i].color = hcolor;
	});
}

void TitleScreen::_openLoadDialog()
{
	auto window = openFileDialog("Open state", game->data / "saves");

	window->setFileTypeFilters({ {"State file (*.state)", {"*.state"}}, {"All files", {}} }, 0);
	window->onFileSelect([this](const std::vector<tgui::Filesystem::Path> &arr){
		try {
			this->_loadState(arr[0]);
		} catch (std::exception &e) {
			dispMsg(game->gui, "State loading failed", "This state is invalid, corrupted or was created for a different version of the game: " + std::string(e.what()));
		}
	});
}

void TitleScreen::_loadState(const std::filesystem::path &path)
{
	auto file = std::make_shared<SaveStateFile>(SaveStateFile::load(path));
	// TODO: Check CRCs before starting loading
	auto args = new InGameArguments();

	args->startParams = file->start;
	args->state = std::move(file);
	game->scene.switchScene("in_game", args);
}

void TitleScreen::_loadReplay(const std::filesystem::path &path, const std::string &scene)
{
	ReplayData replay = ReplayData::load(path);
	// TODO: Check CRCs before starting loading
	auto args = new ReplayArguments();

	args->replay = std::move(replay);
	game->scene.switchScene(scene, args);
}

TitleScreen::TitleScreen(std::optional<std::string> message, std::optional<std::pair<sf::IpAddress, unsigned short>> connect)
{
	this->_panel = tgui::Panel::create({"100%", "100%"});
	this->_panel->getRenderer()->setBackgroundColor(tgui::Color::Black);
	if (game->lobby && game->lobby->wasDropped()) {
		game->lobby.reset();
		game->lobbyServer.reset();
		game->hosting = false;
		this->_initTitle();
		if (!message)
			message = "Disconnected from the lobby";
	} else if (game->lobby && game->lobby->hasJoined()) {
		this->_bindLobby();
		this->_showNetLobby();
	} else if (game->lobby) {
		this->_bindLobby();
		this->_initConnecting(game->lobby->spectating() ? "Waiting for the match to end" : "Connecting...");
	} else if (game->lobbySettingsValid && !connect) {
		if (game->lobbySettings.map.empty())
			game->lobbySettings.map = DEFAULT_MAP;
		this->_map.load(game->lobbySettings.map);
		this->_initLobby();
	} else
		this->_initTitle();
	if (message)
		dispMsg(*this->_panel, "Error", *message);
	if (connect)
		this->_joinLobby(connect->first, connect->second);
}

TitleScreen::~TitleScreen()
{
	if (this->_leavePending) {
		this->_unbindLobby();
		this->_lobby.reset();
		game->lobby.reset();
		game->lobbyServer.reset();
		game->hosting = false;
		return;
	}

	std::function<void (uint8_t)> peerLeft;

	if (game && game->net && game->lobby) {
		auto net = game->net;

		peerLeft = [net](uint8_t id) {
			net->peerLeft(id);
		};
	}
	this->_unbindLobby();
	if (peerLeft && game && game->lobby)
		game->lobby->onPlayerLeft = std::move(peerLeft);
}

void TitleScreen::render() const
{
}

void TitleScreen::renderAbove() const
{
}

void TitleScreen::update()
{
	if (this->_leavePending) {
		std::optional<std::string> message = std::move(this->_leaveMessage);

		this->_leavePending = false;
		this->_leaveMessage.reset();
		this->_network = false;
		this->_lobby.reset();
		if (game->lobby)
			game->lobby.reset();
		game->lobbyServer.reset();
		game->hosting = false;
		this->_initTitle();
		if (message && !message->empty())
			dispMsg(*this->_panel, "Error", *message);
		return;
	}
	if (this->_network)
		this->_applyNetControls();
	game->cursorHidden = false;
	game->screen->setMouseCursorGrabbed(false);
	if (this->_animShowing) {
		this->_animTimer++;
		if (this->_animTimer >= 10) {
			this->_animTimer = 0;
			this->_anim++;
			if (this->_anim >= this->_animShowing->first.getPreview().size())
				this->_anim = 0;
			this->_updateImage();
		}
	}
}

void TitleScreen::consumeEvent(const sf::Event &event)
{
	if (event.is<sf::Event::Resized>())
		this->_placeMapsInPanel();
	if (auto mouse = event.getIf<sf::Event::MouseMoved>()) {
		if (this->_slider)
			this->_slider->mouseMovedAbs(Vector2f(mouse->position) - Vector2f(this->_slider->getAbsolutePosition()));
		if (this->_plane)
			this->_plane->mouseMovedAbs(Vector2f(mouse->position) - Vector2f(this->_plane->getAbsolutePosition()));
	}
}

tgui::Panel::Ptr TitleScreen::getPanel() const
{
	return this->_panel;
}

TitleScreen *TitleScreen::create(SceneArguments *args)
{
	if (!args)
		return new TitleScreen();

	checked_cast(params, TitleScreenArguments, args);
	return new TitleScreen(std::move(params->message), std::move(params->connect));
}
