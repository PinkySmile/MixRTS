//
// Created by PinkySmile on 30/11/2026.
//

#include <cstdio>
#include <ctime>
#include "Resources/Game.hpp"
#include "NetworkInGame.hpp"
#include "Data/Player.hpp"
#include "Network/RollbackMachine.hpp"
#include "Network/Game/Connection.hpp"
#include "Network/Game/GameManagerSimulation.hpp"
#include "Network/Inputs/DelayInput.hpp"
#include "Network/Inputs/LocalInput.hpp"
#include "Network/Inputs/RemoteInput.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "Network/Spectator/SpectatorFeed.hpp"
#include "Resources/Assert.hpp"
#include "UI/RollbackCombinedUI.hpp"
#include "UI/UI.hpp"

NetworkInGame::NetworkInGame(
	GameStartParams &params,
	std::function<void(const std::string &)> &cb,
	std::shared_ptr<Netplay::Connection> net
) :
	InGame(params, cb, [humans = params.players.size()](const std::vector<Faction> &factions, UIState *uiState, GameManager *manager, Player *owner, std::vector<MapState> &mapStates, size_t playerIndex) {
		if (playerIndex >= humans)
			return std::make_shared<CombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex);
		return std::shared_ptr<CombinedUI>(std::make_shared<RollbackCombinedUI>(factions, uiState, manager, owner, mapStates, playerIndex));
	}, true)
{
	this->_net = std::move(net);
	assert_exp(this->_net);
	if (game->lobby) {
		std::shared_ptr<Netplay::Connection> connection = this->_net;

		game->lobby->onPlayerLeft = [connection](uint8_t id) {
			connection->peerLeft(id);
		};
	}
	this->_waitLabel = tgui::Label::create("Waiting for players");
	this->_waitLabel->setPosition({20, 20});
	this->_panel->add(this->_waitLabel);
	this->_net->onAbort = [this](const std::string &why) {
		this->_netError = why;
	};
	this->_net->onDesync = [this](uint32_t tick, uint64_t computed, uint64_t received) {
		game->logger.error("Desynced at tick " + std::to_string(tick) + " computed " + std::to_string(computed) + " received " + std::to_string(received));
		this->_saveDesyncState(tick);
		if (this->_netError.empty())
			this->_netError = "Desynced at tick " + std::to_string(tick);
	};
}

NetworkInGame::~NetworkInGame()
{
	this->_endNet();
	if (this->_rollback)
		this->_saveReplay(game->data / "replays");
}

void NetworkInGame::_endNet()
{
	if (this->_netEnded)
		return;
	this->_netEnded = true;
	if (this->_rollback)
		this->_rollback->onConfirmed = nullptr;
	if (this->_feedId != 0 && game && game->lobby) {
		game->lobby->spectatorFeed().clearStateProvider(this->_feedId);
		game->lobby->spectatorFeed().finish(this->_feedId);
		this->_feedId = 0;
	}

	uint32_t tick = 0;

	if (this->_rollback)
		tick = static_cast<uint32_t>(this->_rollback->simulatedTick());
	if (this->_net && !this->_net->aborted()) {
		// Closing the window mid-match is a surrender, so the other players keep playing.
		if (this->_net->phase() == Netplay::Phase::Running && game->game && !game->game->finished)
			this->_net->send({UI::SurrenderEvent{false}});
		this->_net->quit(tick);
	}
	this->_net->onAbort = nullptr;
	this->_net->onDesync = nullptr;
	this->_net->onInputReceived = nullptr;
	this->_net->onTimeSync = nullptr;
	if (game && game->lobby)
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
		assert_exp(this->_rollback);
		for (size_t i = 0; i < players.size() - 1; i++)
			crcs.push_back(this->_factionCrcs.at(this->_startParams.players[i].faction));
		actions = this->_rollback->confirmedLog();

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

void NetworkInGame::_saveDesyncState(uint32_t tick)
{
	if (!this->_rollback)
		return;

	const GameManager::GameStateSnapshot *snapshot = this->_rollback->checksumState(tick);

	if (!snapshot) {
		game->logger.error("No retained state for desync tick " + std::to_string(tick));
		return;
	}
	this->_writeSnapshot(*snapshot, "desync-" + std::to_string(tick));

	snapshot = this->_rollback->checksumState(tick - Netplay::CHECKSUM_INTERVAL);
	if (!snapshot) {
		game->logger.error("No retained state for previous desync tick " + std::to_string(tick));
		return;
	}
	this->_writeSnapshot(*snapshot, "desync-" + std::to_string(tick) + "-previous");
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
	uint32_t delay = this->_net->delayTicks();
	float speed = this->_startParams.settings.speed;
	auto tickUs = static_cast<int64_t>(Netplay::simulationTickMs(speed) * 1000.f);
	auto &players = game->game->getPlayers();
	std::vector<Netplay::ITickInput *> inputs;

	assert_exp(tickUs > 0);
	assert_exp(players.size() > count);
	this->_delays.clear();
	this->_remotes.clear();
	inputs.reserve(count);
	for (size_t i = 0; i < count; i++) {
		std::unique_ptr<Netplay::ITickInput> source;

		if (i == this->_net->localIndex()) {
			auto local = std::make_unique<Netplay::LocalInput>(players[i].getCombinedUI(), *this->_net);

			this->_local = local.get();
			source = std::move(local);
		} else {
			auto remote = std::make_unique<Netplay::RemoteInput>(*this->_net, i);

			this->_remotes.push_back(remote.get());
			source = std::move(remote);
		}
		this->_delays.push_back(std::make_unique<Netplay::DelayInput>(std::move(source), delay));
		inputs.push_back(this->_delays.back().get());
	}
	this->_sim = std::make_unique<Netplay::GameManagerSimulation>(*game->game, count);
	this->_rollback = std::make_unique<Netplay::RollbackMachine>(*this->_sim, *this->_net, inputs, this->_net->localIndex(), delay, tickUs);
	this->_feedId = game->lobby->startedGameId();
	if (this->_feedId != 0) {
		Netplay::SpectatorFeed &feed = game->lobby->spectatorFeed();

		feed.addGame(this->_feedId, static_cast<uint8_t>(count));
		feed.setStateProvider(this->_feedId, [this] { return this->_rollback->confirmedState(); });
		this->_rollback->onConfirmed = [this](uint64_t tick, const std::vector<std::vector<ReplayAction>> &actions, uint64_t checksum) {
			assert_exp(tick <= UINT32_MAX);
			game->lobby->spectatorFeed().addTick(this->_feedId, static_cast<uint32_t>(tick), actions, checksum);
		};
	}
	this->_waitLabel->setVisible(false);
	game->logger.info(
		"Match running, input delay " + std::to_string(delay) + " ticks, speed " +
		std::to_string(speed) + " (" + std::to_string(tickUs) + " us/tick)"
	);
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
	if (this->_net->phase() == Netplay::Phase::Running && !this->_rollback)
		this->_startRollback();
	if (!this->_netError.empty() || this->_net->aborted()) {
		if (this->_netError.empty())
			this->_netError = "The match was aborted";
		this->_leaveMatch();
		return;
	}

	auto elapsed = static_cast<int64_t>(this->_clock.restart().asMicroseconds());

	if (elapsed > 250000)
		elapsed = 250000;
	if (game->game->isPaused() || this->_net->phase() != Netplay::Phase::Running) {
		game->screen->setMouseCursorGrabbed(false);
		return;
	}
	for (Netplay::RemoteInput *remote : this->_remotes)
		remote->refresh();

	uint64_t before = game->game->getTick();
	sf::Clock stepClock;
	Netplay::RollbackMachine::UpdateStatus status = this->_rollback->update(elapsed);
	uint64_t after = game->game->getTick();
	float step = stepClock.getElapsedTime().asSeconds();

	for (uint64_t tick = before; tick < after; tick++) {
		this->_tickTimestamp.push_back(this->_clock2.getElapsedTime().asSeconds());
		this->_tickTimes.push_back(step);
		while (this->_tickTimes.size() > 50)
			this->_tickTimes.pop_front();
		while (this->_tickTimestamp.size() > 1 && this->_tickTimestamp.back() - this->_tickTimestamp.front() > 1)
			this->_tickTimestamp.pop_front();
	}
	if (after != before) {
		this->_captureCrashState();
		this->_crashStateDirty = false;
		if (this->_crashAnchorPublished)
			crashReplayAnchor.tick = static_cast<uint32_t>(game->game->getTick());
	} else if (this->_crashStateDirty) {
		this->_captureCrashState();
		this->_crashStateDirty = false;
	}
	if (status == Netplay::RollbackMachine::UpdateStatus::GameEnded || game->game->finished) {
		this->_leaveMatch();
		return;
	}
	game->screen->setMouseCursorGrabbed(!game->paused);
}

void NetworkInGame::renderAbove() const
{
	InGame::renderAbove();

	char buffer[160];
	auto old = game->screen->getView();
	Vector2u size = game->screen->getSize();
	sf::View view{sf::FloatRect{{0, 0}, size.to<float>()}};

	game->screen->setView(view);
	if (this->_rollback) {
		auto last = this->_rollback->getLastDelayTimes();
		auto avg = this->_rollback->getLastAvgDelayTimes();

		snprintf(
			buffer,
			sizeof(buffer),
			"Delay %u  rollback %zu/%zu  net %.2f|%.2f ms  avg %.2f|%.2f ms",
			this->_net->delayTicks(),
			this->_rollback->getBufferSize(),
			this->_rollback->getMaxBufferSize(),
			last.first / 1000.f,
			last.second / 1000.f,
			avg.first / 1000.f,
			avg.second / 1000.f
		);
		game->screen->fillColor();
		game->screen->displayElement(sf::String(buffer), {0, size.y - 70.f}, size.x, Screen::ALIGN_LEFT);
	}

	/*
	TODO: Move this as an indicator in the lobby menu in the title screen,
	      along with a ping indicator to each peer.
	float line = size.y - 88.f;

	for (const Netplay::Connection::LinkStatus &link : this->_net->linkStatus()) {
		if (link.rttMs < 0.f)
			snprintf(buffer, sizeof(buffer), "p%zu %s", link.playerIndex, link.path.c_str());
		else
			snprintf(buffer, sizeof(buffer), "p%zu %s %.0fms", link.playerIndex, link.path.c_str(), link.rttMs);
		game->screen->fillColor();
		game->screen->displayElement(sf::String(buffer), {0, line}, size.x, Screen::ALIGN_LEFT);
		line -= 16.f;
	}*/
	game->screen->setView(old);
}
