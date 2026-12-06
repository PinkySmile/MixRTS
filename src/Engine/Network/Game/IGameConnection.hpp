//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_IGAME_CONNECTION_HPP
#define MIXRTS_IGAME_CONNECTION_HPP


#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "Data/Replay.hpp"

namespace Netplay
{
	//! The slice of a match connection the rollback machine uses. Tests fake this.
	class IGameConnection {
	public:
		std::function<void (size_t playerIndex, uint32_t tick, std::vector<ReplayAction> actions)> onInputs;
		std::function<void (size_t playerIndex, uint32_t tick)> onAck;
		std::function<void (size_t playerIndex, uint32_t lastTick)> onPeerQuit;
		std::function<void (uint32_t tick, uint64_t computed, uint64_t received)> onDesync;
		std::function<void (const std::string &reason)> onAbort;

		virtual ~IGameConnection() = default;

		//! Buffer the local tick and send each peer every tick it has not acknowledged.
		virtual void sendInputs(uint32_t tick, const std::vector<ReplayAction> &actions) = 0;
		virtual void reportChecksum(uint32_t tick, uint64_t checksum) = 0;
		virtual void quit(uint32_t lastTick) = 0;
	};
}


#endif //MIXRTS_IGAME_CONNECTION_HPP
