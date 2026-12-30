//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_IGAME_CONNECTION_HPP
#define MIXRTS_IGAME_CONNECTION_HPP


#include <cstdint>
#include <functional>
#include <list>
#include <optional>
#include <string>
#include <vector>
#include "Data/Replay.hpp"

namespace Netplay
{
	//! The slice of a match connection the rollback machine uses. Tests fake this.
	class IGameConnection {
	public:
		std::function<void (size_t playerIndex, uint32_t inputIndex)> onInputReceived;
		std::function<void (size_t playerIndex, uint32_t tick, int64_t diffUs)> onTimeSync;
		std::function<void (uint32_t tick, uint64_t computed, uint64_t received)> onDesync;
		std::function<void (const std::string &reason)> onAbort;

		virtual ~IGameConnection() = default;

		//! Assigns the next local input index and sends every input the peers have not acknowledged.
		virtual void send(const TickInput &tick) = 0;
		//! Inputs received from `playerIndex` since the previous call, in order. Index 1 is the first.
		virtual std::list<TickInput> receive(size_t playerIndex) = 0;
		//! Set once that peer has sent GAME_QUIT. The value is the simulated tick they sent.
		[[nodiscard]] virtual std::optional<uint32_t> quitIndex(size_t playerIndex) const = 0;
		virtual void timeSync(size_t playerIndex, int64_t diffUs, uint32_t tick) = 0;
		virtual void reportChecksum(uint32_t tick, uint64_t checksum) = 0;
		virtual void quit(uint32_t lastTick) = 0;

		struct DelayChange {
			uint32_t tick = 0;
			uint32_t delay = 0;
		};

		//! Scheduled input-delay change. Empty when the current delay stays in force.
		[[nodiscard]] virtual std::optional<DelayChange> pendingDelayChange() const
		{
			return std::nullopt;
		}
		//! Last tick confirmed for every player. Used to place a delay change in the future.
		virtual void noteConfirmedTick(uint32_t tick)
		{
			(void)tick;
		}
		//! The rollback machine applied the scheduled delay.
		virtual void markDelayApplied()
		{
		}
	};
}


#endif //MIXRTS_IGAME_CONNECTION_HPP
