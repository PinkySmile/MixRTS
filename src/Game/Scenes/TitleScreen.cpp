//
// Created by PinkySmile on 09/11/2026.
//

#include <TGUI/Widgets/Button.hpp>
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
#include "Network/Game/Connection.hpp"
#include "Network/Lobby/ClientConnection.hpp"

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
			peers.push_back(Netplay::PeerEndpoint{order[i], i, conn.openPeerLink(order[i])});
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
	game->lobby->onGameStart = [lobby](const GameStartParams &params, bool spectator) {
		startNetworkMatch(*lobby, params, spectator);
	};
	game->lobby->connect(addr, port, game->settings.playerName, game->settings.playerColor);
	// TODO: Display "connecting" in UI
	game->logger.info("Joining lobby " + addr.toString() + ":" + std::to_string(port) + " as " + game->settings.playerName);
}

void TitleScreen::_initTitle()
{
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
	play->onClick([] {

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
		game->lobbySettings.players.clear();
		this->_playerPanels.clear();
		game->lobbySettingsValid = true;
		if (game->lobbySettings.map.empty())
			game->lobbySettings.map = "d2k:maps/0PLAY0";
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

	Vector2u imgSize = tt.getImageSize();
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

	while (w.size() > game->lobbySettings.players.size() + 1) {
		players->remove(w[w.size() - 1]);
		this->_playerPanels.pop_back();
	}
	while (w.size() < game->lobbySettings.players.size() + 1) {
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
			game->lobbySettings.players.erase(game->lobbySettings.players.begin() + index);
			game->lobbySettings.players[0].control = true,
			this->_addPlayerPanels(players, start);
			this->_updatePlayerList(start);
		});
		p.color->onClick([this, index] {
			this->_openColorWindow(index);
		});
		p.faction->onItemSelect([index, this](const tgui::String &, const tgui::String &id) {
			game->lobbySettings.players[index].faction = id.toStdString();
			this->_anim = 0;
		});
		p.team->onItemSelect([index](int i) {
			game->lobbySettings.players[index].team = i;
		});
		p.spawn->onItemSelect([this, index](int i) {
			if (i == 0) {
				game->lobbySettings.players[index].spawnPoint.reset();
				game->lobbySettings.players[index].spawnPointIndex.reset();
			} else if (i == this->_map.startAreas.size() + 1) {
				game->lobbySettings.players[index].spawnPoint = this->_map.startAreas[0];
				game->lobbySettings.players[index].spawnPointIndex.reset();
			} else {
				game->lobbySettings.players[index].spawnPoint.reset();
				game->lobbySettings.players[index].spawnPointIndex = i - 1;
			}
		});

		if (index == 0)
			p.panel->setPosition(0, 10);
		else
			p.panel->setPosition(0, tgui::Layout{"Player" + std::to_string(index) + ".y + Player" + std::to_string(index) + ".h"});
		players->add(p.panel, "Player" + std::to_string(index + 1));
	}

	if (game->lobbySettings.players.empty())
		players->get<tgui::Panel>("AddPlayer")->setPosition(0, 10);
	else
		players->get<tgui::Panel>("AddPlayer")->setPosition(
			0, tgui::Layout{
				"Player" + std::to_string(game->lobbySettings.players.size()) + ".y + "
				"Player" + std::to_string(game->lobbySettings.players.size()) + ".h"
			}
		);
}

void TitleScreen::_updatePlayerList(tgui::Button::Ptr start)
{
	if (start)
		start->setEnabled(!game->lobbySettings.players.empty());
	for (size_t i = 0; i < this->_playerPanels.size(); i++) {
		auto &p = this->_playerPanels[i];
		auto &pl = game->lobbySettings.players[i];
		HSLColor c = pl.color;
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
		p.player->setText("Player " + std::to_string(i + 1));
		p.faction->setSelectedItemById(pl.faction);
		p.team->setSelectedItemByIndex(pl.team);
		if (pl.spawnPoint)
			p.spawn->setSelectedItemByIndex(this->_map.startAreas.size() + 1);
		else if (pl.spawnPointIndex)
			p.spawn->setSelectedItemByIndex(*pl.spawnPointIndex + 1);
		else
			p.spawn->setSelectedItemByIndex(0);
	}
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
	auto panel = tgui::Panel::create({"100%", 30});
	auto addPlayer = tgui::Button::create("+");

	addPlayer->setPosition(10, 0);
	addPlayer->setSize("&.w - 362", 20);
	panel->add(addPlayer);
	panel->setPosition(0, 10);
	players->add(panel, "AddPlayer");
	this->_addPlayerPanels(players, start);
	addPlayer->onClick([this, players, start] {
		auto list = game->modManager.getFactionList();
		auto it = std::ranges::find_if(list, [] (const std::string &id){
			return game->modManager.getFaction(id).isSelectable();
		});

		game->lobbySettings.players.push_back(PlayerArg{
			*it,
			{},
			{},
			HSLColor(
				random_distrib(game->random, 0, 360),
				random_distrib(game->random, 0, 1000),
				random_distrib(game->random, 0, 1000)
			),
			static_cast<char>(game->lobbySettings.players.size()),
			game->lobbySettings.players.empty()
		});
		this->_addPlayerPanels(players, start);
		this->_updatePlayerList(start);
	});
	start->onClick([] {
		auto params = new InGameArguments();

		params->reportProgressA = [](const std::string &){};
		params->startParams.map = game->lobbySettings.map;
		params->startParams.seed = game->random();
		params->startParams.settings = game->lobbySettings.settings;
		genSpawns(game->lobbySettings.players, params->startParams);
		game->scene.switchScene("in_game", params);
	});
	leave->onClick([this] {
		game->lobbySettingsValid = false;
		this->_initTitle();
	});
	change->onClick([this] {
		this->_initMapSelect();
	});

	this->_updatePlayerList(start);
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
	sf::Image img = anim.getSprite().getTexture().copyToImage();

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
	auto c = [this] {
		this->_anim = 0;
		this->_animTimer = 0;
		this->_plane.reset();
		this->_slider.reset();
		this->_animShowing.reset();
	};

	win->setTitle("Edit color");
	panel->getRenderer()->setBackgroundColor(tgui::Color{0x80, 0x80, 0x80});
	this->_animShowing.emplace(
		game->modManager.getFaction(game->lobbySettings.players[i].faction),
		picture
	);
	for (auto &anim : this->_animShowing->first.getPreview())
		anim.setColor(game->lobbySettings.players[i].color);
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
	plane->setColor(game->lobbySettings.players[i].color);
	slider->setPosition({370, 10});
	slider->setSize({ 20, 350});
	slider->setColor(game->lobbySettings.players[i].color);
	panel->setPosition({410, 10});
	panel->setSize({"&.w - x - 10", 350});

	plane->onChanged([this, i, s = std::weak_ptr(slider)](const HSLColor &hcolor){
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
		game->lobbySettings.players[i].color = hcolor;
	});
	slider->onChanged([this, i, s = std::weak_ptr(plane)](const HSLColor &hcolor){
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
	if (game->lobbySettingsValid) {
		if (game->lobbySettings.map.empty())
			game->lobbySettings.map = "d2k:maps/0PLAY0";
		this->_map.load(game->lobbySettings.map);
		this->_initLobby();
	} else
		this->_initTitle();
	if (message)
		dispMsg(*this->_panel, "Error", *message);
	if (connect)
		this->_joinLobby(connect->first, connect->second);
}

TitleScreen::~TitleScreen() = default;

void TitleScreen::render() const
{
	reloadViews(*game->screen, game->gui, game->screen->getSize(), {0, 0}, 1);
}

void TitleScreen::renderAbove() const
{
}

void TitleScreen::update()
{
	game->screen->setMouseCursorVisible(true);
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
