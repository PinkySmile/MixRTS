//
// Created by PinkySmile on 18/09/2021.
//

#include <filesystem>
#include <SFML/Graphics/Image.hpp>
#include <SFML/Graphics/RectangleShape.hpp>
#include <SFML/Graphics/Sprite.hpp>
#include <SFML/Graphics/Texture.hpp>
#include <TGUI/Texture.hpp>
#include <memory>
#include "Game.hpp"
#include "Assert.hpp"
#include "version.h"
#include "Data/Logger.hpp"
#include "UI/UI.hpp"
#include "UI/LuaUI.hpp"
#include "UI/TGUILua.hpp"
#include "Data/Warhead.hpp"
#include "Data/Effect.hpp"
#include "Data/Upgrade.hpp"
#include "Data/Weapon.hpp"
#include "Data/Animation.hpp"
#include "Data/ConditionalAnim.hpp"
#include "Data/Extra.hpp"
#include "Data/Faction.hpp"
#include "../Data/Objects/GameObject.hpp"
#include "Data/Player.hpp"
#include "Data/GameManager.hpp"
#include "Data/Projectile.hpp"
#include "Data/Mod.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "Network/Lobby/ServerConnection.hpp"
#include "Network/Game/Connection.hpp"
#include "Data/CursorAnimation.hpp"
#include "SFML/Sound.hpp"

MYDLL_API Game *game = nullptr;
MYDLL_API float guiScale = 1.5f;
#ifdef _DEBUG
MYDLL_API bool DEBUG_MODE = false;
#endif


Settings::Settings(const std::filesystem::path &path, std::random_device &rng) :
	_path(path)
{
	this->locale = "en";
	this->loading = LOADING_LAZY;
	this->playerName = "Commander";
	this->extraInputEvents = false;
	this->playerColor.h = rng() % 360;
	this->playerColor.s = rng() % 1001;
	this->playerColor.l = rng() % 1001;
	this->playerColor.a = 255;

	// The test build passes "." (the config directory, not a file). Opening a
	// directory succeeds on Linux and then fails when the stream is read.
	if (std::filesystem::is_regular_file(path)) {
		std::ifstream stream{path};
		nlohmann::json json;

		if (!stream.fail()) {
			stream >> json;
			try {
				if (json.contains("locale"))
					this->locale = json["locale"];
				if (json.contains("loading"))
					this->loading = json["loading"];
				if (json.contains("player_name"))
					this->playerName = json["player_name"];
				if (json.contains("extra_input_events"))
					this->extraInputEvents = json["extra_input_events"];
				if (json.contains("player_color")) {
					this->playerColor.h = json["player_color"]["h"];
					this->playerColor.s = json["player_color"]["s"];
					this->playerColor.l = json["player_color"]["l"];
					this->playerColor.a = 255;
				}
				return;
			} catch (...) {}
		} else if (errno != ENOENT)
			throw std::runtime_error("Cannot open settings file: " + this->_path.string() + ": " + std::string(strerror(errno)));
	}
}

Settings::~Settings()
{
	this->save();
}

void Settings::save()
{
	if (std::filesystem::is_directory(this->_path))
		return;

	nlohmann::json json = {
		{ "locale", this->locale },
		{ "loading", this->loading },
		{ "player_name", this->playerName },
		{ "extra_input_events", this->extraInputEvents },
		{ "player_color", {
			{ "h", this->playerColor.h },
			{ "s", this->playerColor.s },
			{ "l", this->playerColor.l }
		} }
	};

	std::ofstream stream{this->_path};

	if (!stream)
		throw std::runtime_error("Cannot open settings file: " + this->_path.string() + ": " + std::string(strerror(errno)));
	stream << json.dump(4);
}


void Game::pushUserType(sol::state &state)
{
	sol::usertype<Game> type = state.new_usertype<Game>("Game");

	//type["locale"] = &Game::locale;
	type["paused"] = &Game::paused;
	// Minimal immediate-mode drawing API for UI scripts (e.g. drawing a
	// health bar). Deliberately NOT real methods on Game (no "self" of type
	// Game is taken), so they're called as game.render_rect(...) /
	// game.render_sprite(...) rather than game:render_rect(...).
	type["render_rect"] = [](
		Vector2f position, Vector2f size, Color fillColor,
		sol::optional<Color> outlineColor, sol::optional<float> outlineThickness
	) {
		sf::RectangleShape rect;

		rect.setPosition(position);
		rect.setSize(size);
		rect.setFillColor(fillColor);
		if (outlineColor)
			rect.setOutlineColor(*outlineColor);
		if (outlineThickness)
			rect.setOutlineThickness(*outlineThickness);
		::game->screen->draw(rect);
	};
	type["render_sprite"] = [](
		const tgui::Texture &texture, Vector2f position, sol::optional<Color> tint
	) {
		auto data = texture.getData();

		if (!data || !data->backendTexture)
			return;

		auto &backendTexture = *data->backendTexture;
		sf::Image image{backendTexture.getSize(), backendTexture.getPixels()};
		sf::Texture sfTexture;

		if (!sfTexture.loadFromImage(image))
			return;

		sf::Sprite sprite{sfTexture};

		sprite.setPosition(position);
		if (tint)
			sprite.setColor(*tint);
		::game->screen->draw(sprite);
	};
	// Lists the direct (non-recursive) contents of a directory. Returns an
	// array of {name = <filename stem, no extension>, path = <full path>}.
	// Used by UI scripts to enumerate things like per-faction cameo images,
	// mirroring what the engine itself does with std::filesystem::directory_iterator
	// (which has no Lua binding of its own).
	type["list_directory"] = [&state](const std::string &path) {
		sol::table entries = state.create_table();
		int i = 1;

		if (!std::filesystem::exists(path))
			return entries;
		for (auto &entry : std::filesystem::directory_iterator(path)) {
			entries[i++] = state.create_table_with(
				"name", entry.path().filename().stem().string(),
				"path", entry.path().string()
			);
		}
		return entries;
	};
}

void Game::init()
{
	std::filesystem::path statePath = this->state / "lastState.json";

	if (std::filesystem::exists(statePath)) {
		std::ifstream stream{statePath};

		try {
			nlohmann::json json;

			stream >> json;
			if (json.contains("lastIp") && json["lastIp"].is_string())
				this->lastIp = json["lastIp"];
			if (json.contains("lastPort") && json["lastPort"].is_number())
				this->lastPort = json["lastPort"];
			if (json.contains("speed") && json["speed"].is_number())
				this->lobbySettings.settings.speed = json["speed"];
			if (json.contains("shortGame") && json["shortGame"].is_boolean())
				this->lobbySettings.settings.shortGame = json["shortGame"];
			if (json.contains("randomSpawn") && json["randomSpawn"].is_boolean())
				this->lobbySettings.settings.randomSpawn = json["randomSpawn"];
			if (json.contains("prioritizeFps") && json["prioritizeFps"].is_boolean())
				this->lobbySettings.settings.prioritizeFps = json["prioritizeFps"];
			if (json.contains("lastMap") && json["lastMap"].is_string())
				this->lobbySettings.map = json["lastMap"];
		} catch (...) {}
	}

	// TODO: Remove dangerous libraries/functions such as os.execute or arbitrary file write functions
	this->lua.open_libraries(
		sol::lib::base,
		sol::lib::package,
		sol::lib::coroutine,
		sol::lib::string,
		sol::lib::os,
		sol::lib::math,
		sol::lib::table,
		sol::lib::debug,
		sol::lib::bit32,
		sol::lib::io,
		sol::lib::utf8
	);
	// Order doesn't matter for sol2 usertype registration (each new_usertype
	// call is independent), but types are registered roughly leaf-first for
	// readability.
	Warhead::pushUserType(this->lua);
	Effect::pushUserType(this->lua);
	Upgrade::pushUserType(this->lua);
	Weapon::pushUserType(this->lua);
	Animation::pushUserType(this->lua);
	ConditionalAnim::pushUserType(this->lua);
	Position::pushUserType(this->lua);
	ExtraSpawn::pushUserType(this->lua);
	Mod::pushUserType(this->lua);
	Faction::pushUserType(this->lua);
	GameObject::pushUserType(this->lua);
	Projectile::pushUserType(this->lua);
	Player::pushUserType(this->lua);
	GameManager::pushUserType(this->lua);
	CursorAnimation::pushUserType(this->lua);
	Sound::pushUserType(this->lua);
	UI::pushUserType(this->lua);
	pushTGUIUserTypes(this->lua);
	Game::pushUserType(this->lua);
	if (this->screen) {
		this->screen->setFramerateLimit(50);
		this->screen->setFont(this->font);
	#ifdef _WIN32
		ShowWindow(this->screen->getNativeHandle(), SW_MAXIMIZE);
	#endif
	}
	assert_exp(!::game);
	::game = this;
	this->lua["game"] = this;
}

#ifdef MOCK
Game::Game(
	const std::filesystem::path &fontPath,
	MockMode mode,
	const std::filesystem::path &video,
	Vector2u size,
	const std::filesystem::path &loggerPath
) :
	config("."),
	data("."),
	state("."),
	gameRandom(this->random()),
	settings(".", this->random),
	logger(loggerPath),
	font(fontPath),
	screen(new ScreenImpl("MixRTS", mode, video, size)),
	gui(this->screen->getRenderTarget()),
	textureMgr(mode),
	soundMgr(mode, video)
{
	this->init();
}
#else
Game::Game(
	const std::filesystem::path &config,
	const std::filesystem::path &data,
	const std::filesystem::path &state,
	const std::filesystem::path &fontPath,
	bool openWindow
) :
	config(config),
	data(data),
	state(state),
	gameRandom(this->random()),
	settings(config / "settings.json", this->random),
	logger(state / "latest.log"),
	font(fontPath)
{
	if (openWindow) {
		this->screen = std::make_unique<ScreenImpl>("MixRTS - " REAL_VERSION_STR);
		this->gui.setTarget(this->screen->getRenderTarget());
	}
	this->init();
}
#endif
Game::~Game()
{
	// The scene ends the match and tells the lobby. That has to happen before the lobby connection is destroyed.
	this->scene.reset();
	this->gui.removeAllWidgets();

	std::filesystem::path statePath = this->state / "lastState.json";
	std::ofstream stream{statePath};
	nlohmann::json json{
		{ "lastIp", this->lastIp },
		{ "lastPort", this->lastPort },
		{ "lastMap", this->lobbySettings.map },
		{ "speed", this->lobbySettings.settings.speed },
		{ "shortGame", this->lobbySettings.settings.shortGame },
		{ "randomSpawn", this->lobbySettings.settings.randomSpawn },
	};

	// Written only when it differs from the default, so flipping that default later takes effect
	// for anyone who never changed the box.
	if (this->lobbySettings.settings.prioritizeFps != LobbySettings{}.prioritizeFps)
		json["prioritizeFps"] = this->lobbySettings.settings.prioritizeFps;

	stream << json;
	stream.close();
}
