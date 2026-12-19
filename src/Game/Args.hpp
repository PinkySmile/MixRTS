//
// Created by PinkySmile on 10/11/2026.
//

#ifndef MIXRTS_ARGS_HPP
#define MIXRTS_ARGS_HPP


#include <optional>
#include <string>
#include <vector>
#include "Utils.hpp"
#include "Resources/SceneArgument.hpp"

struct Args {
	bool loadingOnly = false;
	bool preload = false;
	bool noLazyLoad = false;
	std::optional<float> speed;
	std::string locale = "en";
	std::string replay;
	std::string syncTest;
	std::optional<std::string> map;
	std::vector<PlayerArg> players;
	std::optional<unsigned short> lobbyServer;
	std::optional<unsigned short> lobbyUdp;
	std::string lobbyHost;
	std::optional<unsigned short> lobbyConnectPort;
	std::optional<unsigned> lobbyAutostart;

	bool parse(int argc, char **argv);
};


#endif //MIXRTS_ARGS_HPP
