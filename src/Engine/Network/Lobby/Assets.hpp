//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_LOBBY_ASSETS_HPP
#define MIXRTS_LOBBY_ASSETS_HPP


#include <cstdint>
#include <string>
#include <unordered_map>
#include "Resources/MSVCMacros.hpp"

struct MYDLL_API LobbyAssetChecksums {
	std::unordered_map<std::string, uint32_t> factions;
	std::unordered_map<std::string, uint32_t> maps;
};

//! Faction and map checksums of the assets loaded in this process.
//! Computed once, from the same files the match uses.
MYDLL_API const LobbyAssetChecksums &lobbyAssetChecksums();


#endif //MIXRTS_LOBBY_ASSETS_HPP
