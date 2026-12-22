//
// Created by PinkySmile on 08/12/2026.
//

#include "RollbackCombinedUI.hpp"
#include "ActionConversion.hpp"

void RollbackCombinedUI::_captureInput()
{
}

void RollbackCombinedUI::update()
{
	// LocalInput takes the screen size and scale, so they are sent with this tick.
	this->_updateUis();
}

void RollbackCombinedUI::setActions(std::vector<ReplayAction> actions)
{
	this->_actions = std::move(actions);
	this->_index = 0;
}

std::optional<UI::Event> RollbackCombinedUI::pollEvent()
{
	while (this->_index < this->_actions.size()) {
		const ReplayAction &action = this->_actions[this->_index++];

		if (auto event = toUiEvent(action))
			return event;
	}
	return std::nullopt;
}
