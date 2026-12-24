//
// Created by PinkySmile on 11/12/2026.
//

#ifndef MIXRTS_SPECTATORINGAME_HPP
#define MIXRTS_SPECTATORINGAME_HPP


#include <memory>
#include "ViewerInGame.hpp"
#include "Network/Spectator/SpectatorClient.hpp"

class SpectatorInGame : public ViewerInGame {
private:
	uint32_t _gameId = 0;
	bool _left = false;
	std::unique_ptr<Netplay::SpectatorClient> _client;
	std::unique_ptr<Netplay::GameManagerSimulation> _sim;

	void _leave(const std::string &message);
	bool _step();

public:
	SpectatorInGame(GameStartParams &params, uint32_t gameId, std::function<void (const std::string &)> &cb);
	void update() override;
	void renderAbove() const override;
	void consumeEvent(const sf::Event &event) override;

	static SpectatorInGame *create(SceneArguments *);
};


#endif //MIXRTS_SPECTATORINGAME_HPP
