//
// Created by PinkySmile on 09/11/2026.
//

#ifndef MIXRTS_SPAWNS_HPP
#define MIXRTS_SPAWNS_HPP


#include <vector>
#include "Resources/MSVCMacros.hpp"
#include "Resources/SceneArgument.hpp"

MYDLL_API void genSpawnsFurthest(size_t size, std::vector<size_t> &array, const std::vector<char> &teams, const std::vector<Vector2u> &areas);
MYDLL_API void genSpawnsRandom(size_t size, std::vector<size_t> &array, const std::vector<char> &teams, const std::vector<Vector2u> &areas);

//! Fills `params.players` from `arg`. When `random` is false, spawns are spread apart (the local lobby's behaviour).
//! When `random` is true, free spawns are chosen at random instead.
MYDLL_API void genSpawns(const std::vector<PlayerArg> &arg, GameStartParams &params, bool random = false);


#endif //MIXRTS_SPAWNS_HPP
