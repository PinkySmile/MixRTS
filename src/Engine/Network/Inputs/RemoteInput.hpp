//
// Created by PinkySmile on 08/12/2026.
//

#ifndef MIXRTS_REMOTEINPUT_HPP
#define MIXRTS_REMOTEINPUT_HPP


#include <deque>
#include "ITickInput.hpp"
#include "Network/Game/IGameConnection.hpp"

namespace Netplay
{
	//! Orders a peer already sent. After GAME_QUIT, every further tick is present and empty.
	class MYDLL_API RemoteInput : public ITickInput {
	public:
		RemoteInput(IGameConnection &connection, size_t playerIndex);

		void refresh();
		bool hasInputs() override;
		void update() override;
		[[nodiscard]] std::vector<ReplayAction> getActions() const override;

	private:
		IGameConnection &_connection;
		size_t _playerIndex;
		std::deque<std::vector<ReplayAction>> _buffer;
		std::vector<ReplayAction> _current;
	};
}


#endif //MIXRTS_REMOTEINPUT_HPP
