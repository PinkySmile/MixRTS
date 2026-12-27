//
// Created by PinkySmile on 18/09/2021.
//

#ifndef MIXRTS_GAME_HPP
#define MIXRTS_GAME_HPP


#include <mutex>
#include <memory>
#include <random>
#include <sol/sol.hpp>
#include <TGUI/Backend/SFML-Graphics.hpp>
#include "MSVCMacros.hpp"
#include "SoundManager.hpp"
#include "SceneManager.hpp"
#include "Data/Logger.hpp"
#include "Resources/RandomWrapper.hpp"
#include "Screen.hpp"
#include "TextureManager.hpp"
#include "Data/ModManager.hpp"

#ifdef MOCK
#include "Mock/MockType.hpp"
#include "Mock/MockedScreen.hpp"
#include "Mock/MockedTextureManager.hpp"
#include "Mock/MockedSoundManager.hpp"
typedef MockedScreen ScreenImpl;
typedef MockedTextureManager TextureManagerImpl;
typedef MockedSoundManager SoundManagerImpl;
#else
typedef Screen ScreenImpl;
typedef TextureManager TextureManagerImpl;
typedef SoundManager SoundManagerImpl;
#endif

//! Random from r, between mi and ma (included)
#define random_distrib(r, mi, ma) ((((int64_t)(r)() - (int64_t)(r).min()) * (int64_t)((ma) + 1 - (mi))) / ((int64_t)(r).max() - (int64_t)(r).min() + 1ULL) + (int64_t)(mi))

enum LoadingStrategy {
	LOADING_LAZY,
	LOADING_BASE_SPRITES,
	LOADING_ALL
};

struct MYDLL_API Settings {
private:
	std::filesystem::path _path;

public:
	std::string locale;
	HSLColor playerColor;
	std::string playerName;
	LoadingStrategy loading;
	//! When true, replays also store timestamped raw keyboard, mouse and controller events.
	bool extraInputEvents = false;

	Settings(const std::filesystem::path &path, std::random_device &rng);
	~Settings();
	void save();
};

struct MYDLL_API Game {
	bool hosting = false;
	bool paused = false;
	bool lobbySettingsValid = false;
	bool cursorHidden = false;
	GameStartArgs lobbySettings;
	std::filesystem::path config;
	std::filesystem::path data;
	std::filesystem::path state;
	std::random_device random;
	RandomWrapper gameRandom;
	Settings settings;
	Logger logger;
	sf::Font font;
	std::string lastIp = "127.0.0.1";
	unsigned short lastPort = 0;
	std::unique_ptr<ScreenImpl> screen;
	tgui::Gui *gameUi = nullptr;
	tgui::Gui gui;
	TextureManagerImpl textureMgr;
	SoundManagerImpl soundMgr;
	std::unique_ptr<GameManager> game;
	SceneManager scene;
	ModManager modManager;
	std::shared_ptr<Lobby::ClientConnection> lobby;
	//! In-process lobby server started from the title screen. Updated from the main loop so it keeps running during a match.
	std::shared_ptr<Lobby::ServerConnection> lobbyServer;
	std::shared_ptr<Netplay::Connection> net;
	Vector2u mousePos;
	sol::state lua;

	static void pushUserType(sol::state &state);

#ifdef MOCK
	Game(
		const std::filesystem::path &fontPath,
		MockMode mode, const std::filesystem::path &video,
		Vector2u size = {1280, 1024},
		const std::filesystem::path &loggerPath = "./latest.log"
	);
#else
	Game(
		const std::filesystem::path &config,
		const std::filesystem::path &data,
		const std::filesystem::path &state,
		const std::filesystem::path &fontPath,
		bool openWindow = true
	);
#endif
	~Game();
	void init();
};

#ifdef _DEBUG
MYDLL_API extern bool DEBUG_MODE;
#else
#define DEBUG_MODE false
#endif

//! UI/window scale factor. Owned here (rather than in main.cpp) so that it is
//! available to every target that links the engine sources, including the
//! MixRTSTests target which has no main.cpp of its own.
extern float guiScale;

#endif //MIXRTS_GAME_HPP
