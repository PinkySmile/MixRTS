//
// Created by PinkySmile on 11/12/2026.
//

#include <cstdio>
#include <SFML/Window/Event.hpp>
#include "SpectatorInGame.hpp"
#include "Network/Game/GameManagerSimulation.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"
#include "UI/RollbackCombinedUI.hpp"

SpectatorInGame::SpectatorInGame(GameStartParams &params, uint32_t gameId, std::function<void (const std::string &)> &cb) :
	InGame(params, cb, [humans = params.players.size()](const std::vector<Faction> &factions, UIState *uiState, GameManager *manager, Player *owner, std::vector<MapState> &mapStates, size_t playerIndex) {
		if (playerIndex >= humans)
			return std::make_shared<CombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex);
		return std::shared_ptr<CombinedUI>(std::make_shared<RollbackCombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex));
	}, false),
	_gameId(gameId)
{
	assert_exp(params.players.size() <= UINT8_MAX);
	this->_sim = std::make_unique<Netplay::GameManagerSimulation>(*game->game, params.players.size());
	game->game->setControlledPlayer(0);
}

void SpectatorInGame::_leave(const std::string &message)
{
	if (this->_left)
		return;
	this->_left = true;
	if (!message.empty()) {
		auto *args = new TitleScreenArguments();

		game->logger.error(message);
		args->message = message;
		game->scene.switchScene("title_screen", args);
	} else
		game->scene.switchScene("title_screen");
}

bool SpectatorInGame::_step()
{
	std::vector<std::vector<ReplayAction>> actions;

	if (!this->_client->next(actions))
		return true;
	this->_sim->step(actions);

	uint64_t tick = game->game->getTick();

	if (tick % 20 == 0) {
		std::optional<uint64_t> expected = this->_client->checksumFor(static_cast<uint32_t>(tick));

		if (expected) {
			GameManager::GameStateSnapshot snapshot;

			game->game->saveState(snapshot);
			if (snapshot.checksum != *expected) {
				this->_writeSnapshot(snapshot, "desync-" + std::to_string(tick));
				this->_leave("Spectator desynced at tick " + std::to_string(tick));
				return false;
			}
		}
	}
	this->_captureCrashState();
	this->_crashStateDirty = false;
	if (game->game->finished) {
		this->_leave("");
		return false;
	}
	return true;
}

void SpectatorInGame::update()
{
	if (this->_left)
		return;
	this->_publishCrashAnchor();

	std::optional<uint8_t> source = game->lobby->spectateSource();

	if (!this->_client && source) {
		this->_client = std::make_unique<Netplay::SpectatorClient>();
		this->_client->open(*game->lobby, *source, this->_gameId);
	} else if (this->_client && source && *source != this->_client->source())
		this->_client->setSource(*game->lobby, *source);
	if (this->_client)
		this->_client->update();
	if (this->_client && this->_client->failed()) {
		this->_leave("Spectator timed out waiting for the replay");
		return;
	}
	if (this->_client) {
		if (std::optional<GameManager::GameStateSnapshot> state = this->_client->takeState()) {
			game->logger.info("Spectator loaded snapshot at tick " + std::to_string(state->tick));
			game->game->loadState(*state);
			game->game->setControlledPlayer(0);
			this->_timer = 0;
		}
	}

	float sec = this->_clock.restart().asSeconds();

	if (sec >= 0.25f)
		sec = 0.25f;
	this->_timer += 50 * sec * this->_startParams.settings.speed;
	while (this->_timer >= 1.f) {
		if (!this->_client || this->_client->buffered() == 0) {
			this->_timer = 0;
			break;
		}
		if (!this->_step())
			return;
		this->_timer -= 1.f;
	}
	if (this->_client && this->_client->buffered() > 8) {
		sf::Clock budget;

		while (this->_client->buffered() > 8 && budget.getElapsedTime().asMilliseconds() < 15)
			if (!this->_step())
				return;
	}
	if (this->_client && this->_client->sourceDone() && this->_client->buffered() == 0 && !game->lobby->spectating())
		this->_leave("");
	game->screen->setMouseCursorVisible(false);
	game->screen->setMouseCursorGrabbed(false);
}

void SpectatorInGame::renderAbove() const
{
	InGame::renderAbove();

	char buffer[160];
	auto old = game->screen->getView();
	Vector2u size = game->screen->getSize();
	sf::View view{sf::FloatRect{{0, 0}, size.to<float>()}};
	uint64_t tick = game->game->getTick();
	uint32_t received = this->_client ? this->_client->lastReceived() : 0;
	int source = this->_client ? this->_client->source() : -1;

	game->screen->setView(view);
	if (source < 0)
		snprintf(buffer, sizeof(buffer), "Spectating  tick %llu / %u received", static_cast<unsigned long long>(tick), received);
	else
		snprintf(
			buffer,
			sizeof(buffer),
			"Spectating  tick %llu / %u received  source p%d",
			static_cast<unsigned long long>(tick),
			received,
			source
		);
	game->screen->fillColor();
	game->screen->displayElement(sf::String(buffer), {0, size.y - 70.f}, size.x, Screen::ALIGN_LEFT);
	game->screen->setView(old);
}

void SpectatorInGame::consumeEvent(const sf::Event &event)
{
	if (auto key = event.getIf<sf::Event::KeyPressed>()) {
		if (key->code == sf::Keyboard::Key::Escape) {
			this->_leave("");
			return;
		}
	}
	InGame::consumeEvent(event);
}

SpectatorInGame *SpectatorInGame::create(SceneArguments *args)
{
	checked_cast(params, SpectatorArguments, args);
	return new SpectatorInGame(params->startParams, params->gameId, params->reportProgressA);
}
