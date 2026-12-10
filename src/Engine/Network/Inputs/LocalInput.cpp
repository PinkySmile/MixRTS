//
// Created by PinkySmile on 08/12/2026.
//

#include "LocalInput.hpp"
#include "UI/ActionConversion.hpp"

namespace Netplay
{
	LocalInput::LocalInput(CombinedUI &ui, IGameConnection &connection) :
		_ui(ui),
		_connection(connection)
	{
	}

	bool LocalInput::hasInputs()
	{
		return true;
	}

	void LocalInput::update()
	{
		std::vector<ReplayAction> actions;

		while (std::optional<UI::Event> event = this->_ui.CombinedUI::pollEvent())
			actions.push_back(toReplayAction(*event));
		this->_current = actions;
		this->_connection.send(actions);
	}

	std::vector<ReplayAction> LocalInput::getActions() const
	{
		return this->_current;
	}
}
