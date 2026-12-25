//
// Created by PinkySmile on 12/11/2026.
//

#include <stdexcept>
#include "ReplayInGame.hpp"
#include "UI/CombinedUI.hpp"
#include "UI/ReplayCombinedUI.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"

ReplayInGame::ReplayInGame(ReplayData replay, std::function<void (const std::string &)> &cb) :
	ViewerInGame(replay.toGameStartParams(), cb, [actions = replay.actions](const std::vector<Faction> &factions, UIState *uiState, GameManager *manager, Player *owner, std::vector<MapState> &mapStates, size_t playerIndex) -> std::shared_ptr<CombinedUI> {
		if (playerIndex == actions.size())
			return std::make_shared<CombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex);
		assert_msg(playerIndex < actions.size(), std::to_string(playerIndex));
		return std::make_shared<ReplayCombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex, actions[playerIndex]);
	}, false),
	_replay(std::move(replay)),
	_viewerScale(guiScale)
{
	if (this->_mapCrc != this->_replay.mapCrc)
		throw std::runtime_error("Map checksum does not match this replay");
	for (const auto &player : this->_replay.players) {
		auto it = this->_factionCrcs.find(player.faction);

		assert_exp(it != this->_factionCrcs.end());
		if (it->second != player.factionCrc)
			throw std::runtime_error("Faction \"" + player.faction + "\" checksum does not match this replay's");
	}
	game->game->setControlledPlayer(UINT32_MAX);
	this->_captureCrashState();
}

ReplayInGame::~ReplayInGame()
{
	if (game->game) {
		game->game->setSimulatedInput(std::nullopt);
		game->game->setForcedDisplay(std::nullopt);
	}
}

bool ReplayInGame::_following() const
{
	return this->_sim.has_value();
}

bool ReplayInGame::_canFollow(size_t player) const
{
	return player < this->_replay.inputs.size() && !this->_replay.inputs[player].empty();
}

void ReplayInGame::_applyDisplay()
{
	Vector2u size = game->screen->getSize();
	float scale = this->_viewerScale;

	if (this->_sim->screenSize())
		size = *this->_sim->screenSize();
	if (this->_sim->scale())
		scale = *this->_sim->scale();
	game->game->setForcedDisplay(GameManager::ForcedDisplay{size, scale});
}

void ReplayInGame::_applyCamera(size_t frame)
{
	const ReplayInput *input = this->_sim->input(frame);

	if (!input || !input->cameraPos || !input->cameraSize || input->cameraSize->x == 0)
		return;

	Vector2u logical = game->game->getScreenSize();
	float zoom = static_cast<float>(logical.x) / static_cast<float>(input->cameraSize->x);

	if (zoom <= 0)
		return;
	game->game->setCameraView(
		{static_cast<float>(input->cameraPos->x), static_cast<float>(input->cameraPos->y)},
		zoom
	);
}

void ReplayInGame::_stopFollowing()
{
	this->_sim.reset();
	if (game && game->game) {
		game->game->setSimulatedInput(std::nullopt);
		game->game->setForcedDisplay(std::nullopt);
	}
}

void ReplayInGame::_syncPov()
{
	size_t pov = game->game->getControlledPlayer();

	if (pov == this->_pov)
		return;
	this->_pov = pov;
	if (!this->_canFollow(pov)) {
		this->_stopFollowing();
		return;
	}

	this->_sim.emplace(this->_replay.inputs[pov], this->_replay.actions[pov]);

	uint64_t tick = game->game->getTick();
	Vector2u fallback = game->screen->getSize();

	if (tick > 0)
		this->_sim->snap(static_cast<size_t>(tick - 1), fallback);
	this->_applyDisplay();
	if (tick > 0)
		this->_applyCamera(static_cast<size_t>(tick - 1));

	GameManager::SimulatedInput simulated;

	simulated.mouse = this->_sim->mouse();
	simulated.keys = this->_sim->keys();
	game->game->setSimulatedInput(simulated);
	game->game->raiseDebugPanel();
}

void ReplayInGame::_forwardToGui(const sf::Event &event)
{
	float scale = guiScale > 0 ? guiScale : 1;
	auto guiPos = [scale](Vector2i pos) {
		return tgui::Vector2f{static_cast<float>(pos.x) / scale, static_cast<float>(pos.y) / scale};
	};

	if (auto moved = event.getIf<sf::Event::MouseMoved>())
		this->_panel->processMouseMoveEvent(guiPos(moved->position));
	else if (auto pressed = event.getIf<sf::Event::MouseButtonPressed>()) {
		if (pressed->button == sf::Mouse::Button::Left || pressed->button == sf::Mouse::Button::Right || pressed->button == sf::Mouse::Button::Middle)
			this->_panel->processMousePressEvent(static_cast<tgui::Event::MouseButton>(pressed->button), guiPos(pressed->position));
	} else if (auto released = event.getIf<sf::Event::MouseButtonReleased>()) {
		if (released->button == sf::Mouse::Button::Left || released->button == sf::Mouse::Button::Right || released->button == sf::Mouse::Button::Middle)
			this->_panel->processMouseReleaseEvent(static_cast<tgui::Event::MouseButton>(released->button), guiPos(released->position));
	} else if (auto wheel = event.getIf<sf::Event::MouseWheelScrolled>()) {
		if (wheel->wheel == sf::Mouse::Wheel::Vertical)
			this->_panel->processScrollEvent(wheel->delta, guiPos(wheel->position), false);
	}
}

void ReplayInGame::_applyFrame(uint64_t tick)
{
	if (!this->_sim)
		return;

	Vector2u fallback = game->game->getScreenSize();
	std::vector<sf::Event> events = this->_sim->step(static_cast<size_t>(tick), fallback);

	this->_applyDisplay();
	this->_applyCamera(static_cast<size_t>(tick));

	GameManager::SimulatedInput simulated;

	simulated.mouse = this->_sim->mouse();
	simulated.keys = this->_sim->keys();
	game->game->setSimulatedInput(simulated);

	for (const sf::Event &event : events) {
		game->game->consumeSimulatedEvent(event);
		this->_forwardToGui(event);
	}
}

void ReplayInGame::update()
{
	this->_syncPov();

	auto tick = game->game->getTick();
	float sec = this->_clock.restart().asSeconds();

	if (sec >= 0.25)
		sec = 0.25;
	this->_timer += 50 * sec * this->_startParams.settings.speed;
	bool captured = false;

	while (this->_timer >= 1) {
		if (game->game->getTick() < this->_replay.frameCount && !game->game->finished) {
			uint64_t tick = game->game->getTick();

			this->_applyFrame(tick);
			game->game->update();
			if (game->game->getTick() != tick) {
				this->_captureCrashState();
				this->_crashStateDirty = false;
				captured = true;
			}
		} else
			game->game->updateRender();
		this->_timer -= 1;
	}
	if (tick != game->game->getTick())
		for (auto &panel : this->_playerPanels)
			this->_populateSubPanel(panel);
	if (!captured && this->_crashStateDirty) {
		this->_captureCrashState();
		this->_crashStateDirty = false;
	}
	game->cursorHidden = false;
}

void ReplayInGame::consumeEvent(const sf::Event &event)
{
	if (!this->_following()) {
		ViewerInGame::consumeEvent(event);
		return;
	}
	game->game->consumeGeneralEvent(event);
	if (event.is<sf::Event::FocusLost>() || event.is<sf::Event::FocusGained>())
		game->game->consumeEvent(event);
	this->_crashStateDirty = true;
}

ReplayInGame *ReplayInGame::create(SceneArguments *args)
{
	checked_cast(params, ReplayArguments, args);
	return new ReplayInGame(std::move(params->replay), params->reportProgressA);
}
