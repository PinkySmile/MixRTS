//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_GAMEMANAGERSIMULATION_HPP
#define MIXRTS_GAMEMANAGERSIMULATION_HPP


#include "Network/RollbackMachine.hpp"

namespace Netplay {
	class MYDLL_API GameManagerSimulation : public IRollbackSimulation {
	public:
		GameManagerSimulation(GameManager &manager, size_t playerCount);

		uint64_t tick() const override;
		void save(GameManager::GameStateSnapshot &out) override;
		void load(const GameManager::GameStateSnapshot &snapshot) override;
		void step(const std::vector<std::vector<ReplayAction>> &inputs) override;
		bool finished() const override;

	private:
		GameManager *_manager;
		size_t _playerCount;
	};
}


#endif //MIXRTS_GAMEMANAGERSIMULATION_HPP
