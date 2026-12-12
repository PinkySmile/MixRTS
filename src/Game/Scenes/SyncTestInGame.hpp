//
// Created by PinkySmile on 11/12/2026.
//

#ifndef MIXRTS_SYNCTESTINGAME_HPP
#define MIXRTS_SYNCTESTINGAME_HPP


#include <deque>
#include <memory>
#include "InGame.hpp"
#include "Network/Game/GameManagerSimulation.hpp"

//! Plays a replay, and after every tick rewinds up to MAX_ROLLBACK ticks and simulates them again.
class SyncTestInGame : public InGame {
private:
	//! One forward step: the state from before it, and the orders that were applied.
	struct PlayedTick {
		GameManager::GameStateSnapshot before;
		std::vector<std::vector<ReplayAction>> inputs;
	};

	ReplayData _replay;
	std::vector<size_t> _cursors;
	//! The last MAX_ROLLBACK forward steps. The front is the oldest.
	std::deque<PlayedTick> _window;
	bool _left = false;
	std::unique_ptr<Netplay::GameManagerSimulation> _sim;

	void _leave(const std::string &message, bool failure);
	//! false when this frame should stop: the match is paused, or the scene has already left.
	bool _step();
	[[nodiscard]] std::vector<std::vector<ReplayAction>> _actionsForNextTick() const;
	void _commitCursors();

public:
	SyncTestInGame(ReplayData replay, std::function<void (const std::string &)> &cb);
	void update() override;
	void renderAbove() const override;
	void consumeEvent(const sf::Event &event) override;

	static SyncTestInGame *create(SceneArguments *);
};


#endif //MIXRTS_SYNCTESTINGAME_HPP
