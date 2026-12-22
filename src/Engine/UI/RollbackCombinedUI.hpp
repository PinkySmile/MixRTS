//
// Created by PinkySmile on 08/12/2026.
//

#ifndef MIXRTS_ROLLBACKCOMBINEDUI_HPP
#define MIXRTS_ROLLBACKCOMBINEDUI_HPP


#include "CombinedUI.hpp"

//! Passive holder. pollEvent returns the actions set for this tick, in order, and does not touch the live widgets.
class MYDLL_API RollbackCombinedUI : public CombinedUI {
public:
	using CombinedUI::CombinedUI;

	void setActions(std::vector<ReplayAction> actions);
	void update() override;
	std::optional<UI::Event> pollEvent() override;

protected:
	void _captureInput() override;

private:
	std::vector<ReplayAction> _actions;
	size_t _index = 0;
};


#endif //MIXRTS_ROLLBACKCOMBINEDUI_HPP
