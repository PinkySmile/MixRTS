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
	};
}


#endif //MIXRTS_ITICKINPUT_HPP
