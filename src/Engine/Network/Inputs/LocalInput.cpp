//
// Created by PinkySmile on 08/12/2026.
//

#include "LocalInput.hpp"
#include "Resources/Game.hpp"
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
		std::vector<ReplayAction> actions = this->_ui.takeEnvironmentChanges();

		// A tick holds at most 255 actions. The rest stay queued for the next tick.
		while (actions.size() < 255) {
			std::optional<UI::Event> event = this->_ui.CombinedUI::pollEvent();

			if (!event)
				break;
			actions.push_back(toReplayAction(*event));
		}

		TickInput sample;

		if (game && game->game)
			sample = game->game->sampleInput(255 - actions.size());
		actions.insert(actions.end(), sample.actions.begin(), sample.actions.end());
		this->_current.input = sample.input;
		this->_current.actions = std::move(actions);
		this->_connection.send(this->_current);
	}

	std::vector<ReplayAction> LocalInput::getActions() const
	{
		return this->_current.actions;
	}

	ReplayInput LocalInput::getInput() const
	{
		return this->_current.input;
	}
}
