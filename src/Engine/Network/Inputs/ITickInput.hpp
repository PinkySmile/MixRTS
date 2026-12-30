//
// Created by PinkySmile on 08/12/2026.
//

#ifndef MIXRTS_ITICKINPUT_HPP
#define MIXRTS_ITICKINPUT_HPP


#include <vector>
#include "Data/Replay.hpp"

namespace Netplay
{
	//! One player's orders for the tick the rollback machine is about to simulate.
	class MYDLL_API ITickInput {
	public:
		virtual ~ITickInput() = default;

		virtual bool hasInputs() = 0;
		//! Consumes one tick. hasInputs() is true.
		virtual void update() = 0;
		[[nodiscard]] virtual std::vector<ReplayAction> getActions() const = 0;
		//! Mouse, keys and camera sampled with the actions of the current tick.
		[[nodiscard]] virtual ReplayInput getInput() const
		{
			return {};
		}
		//! Pulls anything already available so a later update() does not read the live UI again.
		virtual void topUp()
		{
		}
		//! Input delay used by a delay buffer. Other sources ignore it.
		virtual void setDelay(uint32_t delay)
		{
			(void)delay;
		}
		//! The next `ticks` updates repeat the current input and do not sample a new one.
		virtual void beginRepeat(uint32_t ticks)
		{
			(void)ticks;
		}
		//! Inputs that can be consumed without waiting. Used before a delay decrease.
		[[nodiscard]] virtual size_t availableTicks()
		{
			return this->hasInputs() ? 1 : 0;
		}
	};
}


#endif //MIXRTS_ITICKINPUT_HPP
