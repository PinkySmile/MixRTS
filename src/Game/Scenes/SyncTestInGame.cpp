//
// Created by PinkySmile on 11/12/2026.
//

#include <cstdio>
#include <stdexcept>
#include <SFML/Window/Event.hpp>
#include "SyncTestInGame.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"
#include "UI/CombinedUI.hpp"
#include "UI/RollbackCombinedUI.hpp"

#define SYNC_TEST_ROLLBACK 4

SyncTestInGame::SyncTestInGame(ReplayData replay, std::function<void (const std::string &)> &cb) :
	InGame(replay.toGameStartParams(), cb, [humans = replay.actions.size()](const std::vector<Faction> &factions, UIState *uiState, GameManager *manager, Player *owner, std::vector<MapState> &mapStates, size_t playerIndex) -> std::shared_ptr<CombinedUI> {
		if (playerIndex >= humans)
			return std::make_shared<CombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex);
		return std::shared_ptr<CombinedUI>(std::make_shared<RollbackCombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex));
	}, false),
	_replay(std::move(replay))
{
	assert_eq(this->_replay.actions.size(), this->_startParams.players.size());
	if (this->_mapCrc != this->_replay.mapCrc)
		throw std::runtime_error("Map checksum does not match this replay");
	for (const auto &player : this->_replay.players) {
		auto it = this->_factionCrcs.find(player.faction);

		assert_exp(it != this->_factionCrcs.end());
		if (it->second != player.factionCrc)
			throw std::runtime_error("Faction \"" + player.faction + "\" checksum does not match this replay's");
	}
	this->_cursors.assign(this->_replay.actions.size(), 0);
	this->_sim = std::make_unique<Netplay::GameManagerSimulation>(*game->game, this->_replay.actions.size());
	game->game->setControlledPlayer(0);
	this->_captureCrashState();
}

void SyncTestInGame::_leave(const std::string &message, bool failure)
{
	if (this->_left)
		return;
	this->_left = true;
	if (message.empty()) {
		game->scene.switchScene("title_screen");
		return;
	}
	if (failure)
		game->logger.error(message);
	else
		game->logger.info(message);

	auto *args = new TitleScreenArguments();

	args->message = message;
	game->scene.switchScene("title_screen", args);
}

std::vector<std::vector<ReplayAction>> SyncTestInGame::_actionsForNextTick() const
{
	uint32_t target = static_cast<uint32_t>(game->game->getTick() + 1);
	std::vector<std::vector<ReplayAction>> inputs(this->_replay.actions.size());

	for (size_t player = 0; player < this->_replay.actions.size(); player++) {
		const std::vector<RecordedAction> &list = this->_replay.actions[player];

		for (size_t i = this->_cursors[player]; i < list.size(); i++) {
			// A recording made before the first step tags that step's actions as frame 0.
			uint32_t frame = list[i].frame == 0 ? 1 : list[i].frame;

			if (frame > target)
				break;
			assert_eq(frame, target);
			inputs[player].push_back(list[i].action);
		}
	}
	return inputs;
}

void SyncTestInGame::_commitCursors()
{
	uint32_t tick = static_cast<uint32_t>(game->game->getTick());

	for (size_t player = 0; player < this->_replay.actions.size(); player++) {
		const std::vector<RecordedAction> &list = this->_replay.actions[player];
		size_t &cursor = this->_cursors[player];

		while (cursor < list.size()) {
			uint32_t frame = list[cursor].frame == 0 ? 1 : list[cursor].frame;

			if (frame > tick)
				break;
			assert_eq(frame, tick);
			cursor++;
		}
	}
}

bool SyncTestInGame::_step()
{
	if (game->game->getTick() >= this->_replay.frameCount || game->game->finished) {
		this->_leave("Sync test passed (" + std::to_string(game->game->getTick()) + " ticks)", false);
		return false;
	}

	std::vector<std::vector<ReplayAction>> inputs = this->_actionsForNextTick();
	PlayedTick played;
	uint64_t tick = game->game->getTick();

	game->game->saveState(played.before);
	this->_sim->step(inputs);
	// A paused match returns before it reads orders, so the same actions are tried again next frame.
	if (game->game->getTick() == tick)
		return false;
	this->_commitCursors();
	played.inputs = std::move(inputs);
	this->_window.push_back(std::move(played));
	while (this->_window.size() > SYNC_TEST_ROLLBACK)
		this->_window.pop_front();

	GameManager::GameStateSnapshot first;

	game->game->saveState(first);
	game->game->loadState(this->_window.front().before);
	for (size_t i = 0; i < this->_window.size(); i++) {
		this->_sim->step(this->_window[i].inputs);

		GameManager::GameStateSnapshot again;

		game->game->saveState(again);

		const GameManager::GameStateSnapshot &expected = i + 1 < this->_window.size() ? this->_window[i + 1].before : first;

		if (again.checksum != expected.checksum || again.data.size() != expected.data.size()) {
			uint64_t at = expected.tick;

			this->_writeSnapshot(expected, "synctest-" + std::to_string(at) + "-first");
			this->_writeSnapshot(again, "synctest-" + std::to_string(at) + "-second");
			this->_leave("Sync test desynced at tick " + std::to_string(at), true);
			return false;
		}
	}
	this->_captureCrashState();
	this->_crashStateDirty = false;
	return true;
}

void SyncTestInGame::update()
{
	if (this->_left)
		return;
	this->_publishCrashAnchor();
	game->screen->setMouseCursorVisible(false);
	game->screen->setMouseCursorGrabbed(false);

	sf::Clock budget;

	while (budget.getElapsedTime().asMilliseconds() < 15)
		if (!this->_step())
			return;
}

void SyncTestInGame::renderAbove() const
{
	InGame::renderAbove();

	char buffer[96];
	auto old = game->screen->getView();
	Vector2u size = game->screen->getSize();
	sf::View view{sf::FloatRect{{0, 0}, size.to<float>()}};
	uint64_t tick = game->game->getTick();

	game->screen->setView(view);
	snprintf(
		buffer,
		sizeof(buffer),
		"Sync test  tick %llu / %u",
		static_cast<unsigned long long>(tick),
		this->_replay.frameCount
	);
	game->screen->fillColor();
	game->screen->displayElement(sf::String(buffer), {0, size.y - 70.f}, size.x, Screen::ALIGN_LEFT);
	game->screen->setView(old);
}

void SyncTestInGame::consumeEvent(const sf::Event &event)
{
	if (auto key = event.getIf<sf::Event::KeyPressed>()) {
		if (key->code == sf::Keyboard::Key::Escape) {
			this->_leave("", false);
			return;
		}
	}
	InGame::consumeEvent(event);
}

SyncTestInGame *SyncTestInGame::create(SceneArguments *args)
{
	checked_cast(params, ReplayArguments, args);
	return new SyncTestInGame(std::move(params->replay), params->reportProgressA);
}
