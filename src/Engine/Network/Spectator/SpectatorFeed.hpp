//
// Created by PinkySmile on 11/12/2026.
//

#ifndef MIXRTS_SPECTATORFEED_HPP
#define MIXRTS_SPECTATORFEED_HPP


#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <vector>
#include "Data/GameManager.hpp"
#include "Data/Replay.hpp"
#include "Resources/MSVCMacros.hpp"

namespace Netplay {
	//! Three minutes of game time at speed 1. Past this, a spectator is handed a snapshot instead of tick 0.
	constexpr uint32_t SPECTATOR_STATE_TICKS = 3 * 60 * 50;
	constexpr uint16_t SPECTATOR_REPLAY_TICKS = 500;
	constexpr uint32_t SPECTATOR_STATE_PART = 60 * 1024;

	//! Confirmed ticks kept by one player so any of them can serve a spectator.
	//! The last four matches are kept, and the store outlives the match scene.
	class MYDLL_API SpectatorFeed {
	public:
		using Sender = std::function<void (const void *data, size_t size)>;

		void addGame(uint32_t gameId, uint8_t playerCount);
		void setStateProvider(uint32_t gameId, std::function<const GameManager::GameStateSnapshot *()> provider);
		void clearStateProvider(uint32_t gameId);
		void addTick(uint32_t gameId, uint32_t tick, const std::vector<std::vector<ReplayAction>> &actions, uint64_t checksum);
		void finish(uint32_t gameId);
		//! `payload` is one game packet (REPLAY_REQUEST). `send` is invoked once per reply packet.
		void receive(uint8_t spectatorId, const void *payload, size_t size, const Sender &send);

	private:
		struct Game {
			uint8_t playerCount = 0;
			bool done = false;
			uint32_t firstTick = 0;
			uint32_t lastTick = 0;
			bool any = false;
			std::vector<uint32_t> offsets;
			std::vector<uint8_t> bytes;
			std::map<uint32_t, uint64_t> checksums;
			std::function<const GameManager::GameStateSnapshot *()> stateProvider;
		};

		std::deque<uint32_t> _order;
		std::map<uint32_t, Game> _games;

		void _sendReplay(const Game &game, uint32_t gameId, uint32_t firstTick, const Sender &send) const;
		void _sendState(const GameManager::GameStateSnapshot &snapshot, uint32_t gameId, const Sender &send) const;
	};
}


#endif //MIXRTS_SPECTATORFEED_HPP
