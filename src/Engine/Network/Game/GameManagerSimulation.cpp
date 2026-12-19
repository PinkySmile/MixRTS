//
// Created by PinkySmile on 29/11/2026.
//

#include <algorithm>
#include "GameManagerSimulation.hpp"
#include "Data/Player.hpp"
#include "Resources/Assert.hpp"
#include "UI/RollbackCombinedUI.hpp"

namespace Netplay {
	GameManagerSimulation::GameManagerSimulation(GameManager &manager, size_t playerCount) :
		_manager(&manager),
		_playerCount(playerCount)
	{
	}

	uint64_t GameManagerSimulation::tick() const
	{
		return this->_manager->getTick();
	}

	void GameManagerSimulation::save(GameManager::GameStateSnapshot &out)
	{
		this->_manager->saveState(out);
	}

	void GameManagerSimulation::load(const GameManager::GameStateSnapshot &snapshot)
	{
		this->_manager->loadState(snapshot);
	}

	void GameManagerSimulation::step(const std::vector<std::vector<ReplayAction>> &inputs)
	{
		std::vector<Player> &players = this->_manager->getPlayers();

		assert_exp(inputs.size() >= this->_playerCount);
		for (size_t i = 0; i < this->_playerCount; i++) {
			checked_cast(ui, RollbackCombinedUI, &players[i].getCombinedUI());
			ui->setActions(inputs[i]);
		}
		this->_manager->update();
	}

	bool GameManagerSimulation::finished() const
	{
		return this->_manager->finished;
	}
}
