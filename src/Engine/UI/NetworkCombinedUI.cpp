//
// Created by PinkySmile on 29/11/2026.
//

#include "NetworkCombinedUI.hpp"

std::optional<UI::Event> NetworkCombinedUI::pollEvent()
{
	return this->_takeTickAction();
}

std::vector<ReplayAction> NetworkCombinedUI::drainLocal()
{
	std::vector<ReplayAction> actions = std::move(this->_injected);

	this->_injected.clear();
	while (std::optional<UI::Event> event = CombinedUI::pollEvent()) {
		actions.push_back(std::visit([](auto &&arg) -> ReplayAction {
			return arg;
		}, *event));
	}
	return actions;
}

void NetworkCombinedUI::inject(ReplayAction action)
{
	this->_injected.push_back(std::move(action));
}
