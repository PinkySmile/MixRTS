//
// Created by PinkySmile on 08/12/2026.
//

#include "RemoteInput.hpp"
#include "Resources/Assert.hpp"

namespace Netplay
{
	RemoteInput::RemoteInput(IGameConnection &connection, size_t playerIndex) :
		_connection(connection),
		_playerIndex(playerIndex)
	{
	}

	void RemoteInput::refresh()
	{
		for (std::vector<ReplayAction> &actions : this->_connection.receive(this->_playerIndex))
			this->_buffer.push_back(std::move(actions));
	}

	bool RemoteInput::hasInputs()
	{
		return !this->_buffer.empty() || this->_connection.quitIndex(this->_playerIndex).has_value();
	}

	void RemoteInput::update()
	{
		assert_exp(this->hasInputs());
		if (this->_buffer.empty())
			this->_current.clear();
		else {
			this->_current = std::move(this->_buffer.front());
			this->_buffer.pop_front();
		}
	}

	std::vector<ReplayAction> RemoteInput::getActions() const
	{
		return this->_current;
	}
}
