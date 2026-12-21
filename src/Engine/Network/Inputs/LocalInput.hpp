//
// Created by PinkySmile on 08/12/2026.
//

#ifndef MIXRTS_LOCALINPUT_HPP
#define MIXRTS_LOCALINPUT_HPP


#include "ITickInput.hpp"
#include "Network/Game/IGameConnection.hpp"
#include "UI/CombinedUI.hpp"

namespace Netplay
{
	//! Drains the local player's live widgets once per call and sends that tick.
	class MYDLL_API LocalInput : public ITickInput {
	public:
		LocalInput(CombinedUI &ui, IGameConnection &connection);

		bool hasInputs() override;
		void update() override;
		[[nodiscard]] std::vector<ReplayAction> getActions() const override;
		[[nodiscard]] ReplayInput getInput() const override;

	private:
		CombinedUI &_ui;
		IGameConnection &_connection;
		TickInput _current;
	};
}


#endif //MIXRTS_LOCALINPUT_HPP
