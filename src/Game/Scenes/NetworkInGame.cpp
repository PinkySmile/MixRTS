//
// Created by PinkySmile on 30/11/2026.
//

#include "Resources/Game.hpp"
#include "NetworkInGame.hpp"
#include "Data/Player.hpp"
#include "Network/RollbackMachine.hpp"
#include "Network/Game/Connection.hpp"
#include "Network/Game/GameManagerSimulation.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "UI/NetworkCombinedUI.hpp"

NetworkInGame::NetworkInGame(
	GameStartParams &params,
	std::function<void(const std::string &)> &cb,
	std::shared_ptr<Netplay::Connection> net
) :
	InGame(params, cb, [humans = params.players.size()](const std::vector<Faction> &factions, UIState *uiState, GameManager *manager, Player *owner, std::vector<MapState> &mapStates, size_t playerIndex) {
		if (playerIndex >= humans)
			return std::make_shared<CombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex);
		return std::shared_ptr<CombinedUI>(std::make_shared<NetworkCombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex));
	}, true)
{
	this->_net = std::move(net);

	auto &players = game->game->getPlayers();

	if (this->_net->localIndex() < players.size())
		this->_localUi = dynamic_cast<NetworkCombinedUI *>(&players[this->_net->localIndex()].getCombinedUI());
	this->_waitLabel = tgui::Label::create("Waiting for players");
	this->_waitLabel->setPosition({20, 20});
	this->_panel->add(this->_waitLabel);
	this->_net->onAbort = [this](const std::string &why) {
		this->_netError = why;
	};
	this->_net->onDesync = [this](uint32_t tick, uint64_t computed, uint64_t received) {
		// TODO: Commented because a desync is detected at the start all the time
		//this->_netError = "Desynced at tick " + std::to_string(tick);
		if (game)
			game->logger.error("Desynced at tick " + std::to_string(tick) + " computed " + std::to_string(computed) + " received " + std::to_string(received));
		//if (this->_rollback)
		//	this->_rollback->stop();
	};
}

NetworkInGame::~NetworkInGame()
{
	this->_endNet();
	if (this->_saveReplays)
		this->saveReplay(game->data / "replays");
}

void NetworkInGame::consumeEvent(const sf::Event &event)
{
	if (this->_localUi) {
		if (auto key = event.getIf<sf::Event::KeyPressed>()) {
			if (key->code == sf::Keyboard::Key::Escape)
				this->_localUi->inject(UI::SurrenderEvent{true});
		}
	}
	InGame::consumeEvent(event);
}

void NetworkInGame::_endNet()
{
	if (this->_netEnded)
		return;
	this->_netEnded = true;
	if (!this->_net->aborted())
		this->_net->quit(this->_rollback ? static_cast<uint32_t>(this->_rollback->simulatedTick()) : 0);
	this->_net->onAbort = nullptr;
	this->_net->onDesync = nullptr;
	this->_net->onInputs = nullptr;
	this->_net->onAck = nullptr;
	this->_net->onPeerQuit = nullptr;
	game->lobby->notifyGameEnd();
}

static std::string replayTimestamp()
{
	time_t timer;
	char buffer[32];
	tm *info;

	time(&timer);
	info = localtime(&timer);
	strftime(buffer, sizeof(buffer), "%Y-%m-%d-%H-%M-%S", info);
	return buffer;
}

void NetworkInGame::_saveReplay(const std::filesystem::path &dir)
{
	if (!this->_recordsReplay() || this->_replaySaved)
		return;
	this->_replaySaved = true;
	try {
		std::filesystem::create_directories(dir);

		std::vector<uint32_t> crcs;
		std::vector<std::vector<RecordedAction>> actions;
		auto &players = game->game->getPlayers();

		assert_exp(players.size() - 1 == this->_startParams.players.size());
		for (size_t i = 0; i < players.size() - 1; i++)
			crcs.push_back(this->_factionCrcs.at(this->_startParams.players[i].faction));
		actions = this->_rollback->confirmedLog();

		// getTick() is the step in progress when an exception left update(). Playback enters
		// every tick up to this one, so the faulting step runs again. A captured signal
		// stores that same tick on the anchor.
		auto tick = static_cast<uint32_t>(this->_rollback->simulatedTick());

		if (crashReplayAnchor.crashed)
			tick = crashReplayAnchor.crashTick;

		auto data = ReplayData::fromGame(
			this->_startParams,
			this->_mapCrc,
			crcs,
			tick,
			std::move(actions)
		);
		std::string stamp = replayTimestamp();
		std::filesystem::path file = dir / ("netplay-" + stamp + ".replay");
		int suffix = 1;

		while (std::filesystem::exists(file))
			file = dir / ("netplay-" + stamp + "-" + std::to_string(suffix++) + ".replay");
		data.save(file);
	} catch (const std::exception &e) {
		game->logger.error(std::string("Failed to save replay: ") + e.what());
	}
}

void NetworkInGame::_leaveMatch()
{
	std::string message = this->_netError;

	this->_endNet();
	if (!message.empty()) {
		auto *args = new TitleScreenArguments();

		args->message = std::move(message);
		game->scene.switchScene("title_screen", args);
	} else
		game->scene.switchScene("title_screen");
}

void NetworkInGame::_startRollback()
{
	size_t count = this->_startParams.players.size();

	this->_sim = std::make_unique<Netplay::GameManagerSimulation>(*game->game, count);
	this->_rollback = std::make_unique<Netplay::RollbackMachine>(*this->_sim, *this->_net, count, this->_net->localIndex(), this->_net->delayTicks());
	this->_rollback->pollLocal = [this] {
		if (!this->_localUi)
			return std::vector<ReplayAction>{};
		return this->_localUi->drainLocal();
	};
	if (this->_waitLabel)
		this->_waitLabel->setVisible(false);
	if (game)
		game->logger.info("Match running, input delay " + std::to_string(this->_net->delayTicks()) + " ticks");
}

void NetworkInGame::update()
{
	this->_publishCrashAnchor();
	if (game->game->takeStateSaveRequest())
		this->_writeState();
	if (!this->_netReadySent) {
		this->_net->notifyLoaded();
		this->_netReadySent = true;
	}
	this->_net->update();
	if (this->_net->aborted()) {
		this->_netError = "The match was aborted";
		this->_leaveMatch();
	}
	if (!this->_netError.empty() || this->_net->aborted()) {
		if (this->_netError.empty())
			this->_netError = "The match was aborted";
		this->_leaveMatch();
		return;
	}

	float sec = this->_clock.restart().asSeconds();

	if (sec >= 0.25)
		sec = 0.25;
	this->_timer += 50 * sec * this->_startParams.settings.speed;

	auto hold = [this] {
		if (this->_timer > 1)
			this->_timer = 1;
	};

	if (game->game->isPaused() || this->_net->phase() != Netplay::Phase::Running) {
		hold();
		game->screen->setMouseCursorGrabbed(false);
		return;
	}
	if (!this->_rollback)
		this->_startRollback();

	bool captured = false;

	while (this->_timer >= 1) {
		sf::Clock clock;
		uint64_t tick = game->game->getTick();
		Netplay::AdvanceResult result = this->_rollback->advance();

		if (result == Netplay::AdvanceResult::Stalled || result == Netplay::AdvanceResult::Throttled || result == Netplay::AdvanceResult::Stopped) {
			hold();
			break;
		}
		if (result == Netplay::AdvanceResult::Stepped) {
			this->_tickTimestamp.push_back(this->_clock2.getElapsedTime().asSeconds());
			this->_tickTimes.push_back(clock.getElapsedTime().asSeconds());
			while (this->_tickTimes.size() > 50)
				this->_tickTimes.pop_front();
			while (this->_tickTimestamp.back() - this->_tickTimestamp.front() > 1)
				this->_tickTimestamp.pop_front();
			if (game->game->getTick() != tick) {
				this->_captureCrashState();
				this->_crashStateDirty = false;
				captured = true;
			}
			if (this->_crashAnchorPublished)
				crashReplayAnchor.tick = static_cast<uint32_t>(game->game->getTick());
		}
		if (!this->_netError.empty()) {
			this->_leaveMatch();
			return;
		}
		if (game->game->finished) {
			this->_leaveMatch();
			return;
		}
		this->_timer -= 1;
	}
	if (!captured && this->_crashStateDirty) {
		this->_captureCrashState();
		this->_crashStateDirty = false;
	}
	game->screen->setMouseCursorGrabbed(!game->paused);
}
