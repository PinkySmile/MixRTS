//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_NETWORKCOMBINEDUI_HPP
#define MIXRTS_NETWORKCOMBINEDUI_HPP


#include "CombinedUI.hpp"

//! Every human in a networked match. pollEvent returns only the orders queued for this tick.
class MYDLL_API NetworkCombinedUI : public CombinedUI {
public:
	using CombinedUI::CombinedUI;

	std::optional<UI::Event> pollEvent() override;
	//! Pulls the real UI once per real tick. UI-only changes stay on this machine.
	std::vector<ReplayAction> drainLocal();
	void inject(ReplayAction action);

private:
	std::vector<ReplayAction> _injected;
};


#endif //MIXRTS_NETWORKCOMBINEDUI_HPP
