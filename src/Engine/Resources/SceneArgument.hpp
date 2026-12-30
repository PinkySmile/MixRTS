//
// Created by PinkySmile on 11/02/23.
//

#ifndef MIXRTS_SCENEARGUMENT_HPP
#define MIXRTS_SCENEARGUMENT_HPP


#include <functional>
#include <memory>
#include <string>
#include <SFML/Network/IpAddress.hpp>

#include "Utils.hpp"
#include "Data/GameManager.hpp"
#include "Data/Replay.hpp"

namespace Netplay {
	class Connection;
}

struct SceneArguments {
	std::function<void (const std::string &)> reportProgressA;
	std::function<void (const std::wstring &)> reportProgressW;

	virtual ~SceneArguments() = default;
};

struct LobbySettings {
	float speed;
	bool shortGame;
	bool randomSpawn;
	//! Cap ticks per frame and slow down for a lagging peer, so framerate drops last. Flip the default later.
	bool prioritizeFps = true;
};

struct PlayerArg {
	std::string faction;
	std::optional<Vector2f> spawnPoint;
	std::optional<unsigned> spawnPointIndex;
	HSLColor color;
	char team;
	bool control;
};

struct PlayerParams {
	std::string faction;
	Vector2f spawnPoint;
	HSLColor color;
	char team;
	bool control;
};

struct GameStartArgs {
	std::string map;
	std::vector<PlayerArg> players;
	LobbySettings settings;
};

struct GameStartParams {
	unsigned seed;
	std::string map;
	std::vector<PlayerParams> players;
	LobbySettings settings;
};

struct TitleScreenArguments : public SceneArguments {
	std::optional<std::string> message;
	std::optional<GameStartArgs> gameParams;
	std::optional<std::pair<sf::IpAddress, unsigned short>> connect;
};

struct InGameArguments : public SceneArguments {
	GameStartParams startParams;
	//! When set, the match is rebuilt from this file and paused on the saved tick.
	std::shared_ptr<const SaveStateFile> state;
	//! When set, the match is played over this connection instead of locally.
	std::shared_ptr<Netplay::Connection> net;

	~InGameArguments() override;
};
struct ReplayArguments : public SceneArguments {
	ReplayData replay;
};
struct SpectatorArguments : public SceneArguments {
	GameStartParams startParams;
	uint32_t gameId = 0;
};


#endif //MIXRTS_SCENEARGUMENT_HPP
