//
// Created by PinkySmile on 30/11/2026.
//

#include <algorithm>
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
	this->_waitPanel = tgui::Panel::create({"100%", "100%"});
	this->_waitPanel->getRenderer()->setBackgroundColor(tgui::Color(64, 64, 64, 170));
	this->_waitLabel = tgui::Label::create("Waiting for players");
	this->_waitLabel->setPosition({"50%", "50%"});
	this->_waitLabel->setOrigin(0.5f, 0.5f);
	this->_waitPanel->add(this->_waitLabel);
	this->_panel->add(this->_waitPanel);
	game->gui.unfocusAllWidgets();
	game->game->setInputLocked(true);
	this->_net->onAbort = [this](const std::string &why) {
		this->_netError = why;
	};
	this->_net->onDesync = [this](uint32_t tick, uint64_t computed, uint64_t received) {
		game->logger.error("Desynced at tick " + std::to_string(tick) + " computed " + std::to_string(computed) + " received " + std::to_string(received));
		this->_queueDesyncSave(tick);
	};
	this->_net->onSyncRestored = [] {
		game->logger.info("Sync restored");
	};
}

NetworkInGame::~NetworkInGame()
{
	this->_trySaveDesync(true);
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
		if (this->_net->phase() == Netplay::Phase::Running && game->game && !game->game->finished) {
			TickInput tick;

			tick.actions.push_back(UI::SurrenderEvent{false});
			this->_net->send(tick);
		}
		this->_net->quit(tick);
	}
	this->_net->onAbort = nullptr;
	this->_net->onDesync = nullptr;
	this->_net->onSyncRestored = nullptr;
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
		std::vector<std::vector<ReplayInput>> inputs = this->_rollback->confirmedInputs();
		std::vector<uint32_t> timestamps = this->_rollback->confirmedTimestamps();

		auto tick = static_cast<uint32_t>(this->_rollback->simulatedTick());

		if (crashReplayAnchor.crashed)
			tick = crashReplayAnchor.crashTick;

		auto data = ReplayData::fromGame(
			this->_startParams,
			this->_mapCrc,
			crcs,
			tick,
			std::move(actions),
			std::move(inputs),
			std::move(timestamps)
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

void NetworkInGame::_queueDesyncSave(uint32_t tick)
{
	if (this->_savedDesyncTicks.contains(tick))
		return;
	this->_pendingDesyncSaves.insert(tick);
	this->_trySaveDesync();
}

void NetworkInGame::_trySaveDesync(bool force)
{
	if (this->_pendingDesyncSaves.empty() || !this->_rollback)
		return;

	const GameManager::GameStateSnapshot *confirmed = this->_rollback->confirmedState();

	for (auto it = this->_pendingDesyncSaves.begin(); it != this->_pendingDesyncSaves.end();) {
		uint32_t tick = *it;
		const GameManager::GameStateSnapshot *snapshot = this->_rollback->checksumState(tick);
		bool confirmedPast = confirmed && confirmed->tick >= tick;

		// The checksum tick is stored only once it is confirmed for every player.
		if (!snapshot) {
			if (!confirmedPast && !force) {
				++it;
				continue;
			}
			game->logger.error("No retained state for desync tick " + std::to_string(tick));
			it = this->_pendingDesyncSaves.erase(it);
			continue;
		}
		if (tick >= Netplay::CHECKSUM_INTERVAL) {
			uint32_t previousTick = tick - Netplay::CHECKSUM_INTERVAL;

			if (!this->_savedDesyncTicks.contains(previousTick)) {
				const GameManager::GameStateSnapshot *previous = this->_rollback->checksumState(previousTick);

				if (!previous)
					game->logger.error("No retained state for previous desync tick " + std::to_string(tick));
				else {
					this->_writeSnapshot(*previous, "desync-" + std::to_string(tick) + "-previous");
					this->_savedDesyncTicks.insert(previousTick);
				}
			}
		}
		this->_writeSnapshot(*snapshot, "desync-" + std::to_string(tick));
		this->_savedDesyncTicks.insert(tick);
		it = this->_pendingDesyncSaves.erase(it);
	}
}

void NetworkInGame::_leaveMatch()
{
	std::string message = this->_netError;

	this->_trySaveDesync(true);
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
	this->_waitPanel->setVisible(false);
	game->game->setInputLocked(false);
	game->game->startInputMatch();
	this->_sim = std::make_unique<Netplay::GameManagerSimulation>(*game->game, count);
	this->_rollback = std::make_unique<Netplay::RollbackMachine>(
		*this->_sim,
		*this->_net,
		inputs,
		this->_net->localIndex(),
		delay,
		tickUs,
		this->_startParams.settings.prioritizeFps
	);
	this->_rollback->now = [] {
		return game->game->inputTime();
	};
	this->_feedId = game->lobby->startedGameId();
	if (this->_feedId != 0) {
		Netplay::SpectatorFeed &feed = game->lobby->spectatorFeed();

		feed.addGame(this->_feedId, static_cast<uint8_t>(count));
		feed.setStateProvider(this->_feedId, [this] { return this->_rollback->confirmedState(); });
	}
	this->_rollback->onConfirmed = [this](uint64_t tick, const std::vector<std::vector<ReplayAction>> &actions, uint64_t checksum) {
		assert_exp(tick <= UINT32_MAX);
		if (this->_feedId != 0)
			game->lobby->spectatorFeed().addTick(this->_feedId, static_cast<uint32_t>(tick), actions, checksum);
		if (this->_net->desynced() && tick % Netplay::CHECKSUM_INTERVAL == 0)
			this->_queueDesyncSave(static_cast<uint32_t>(tick));
	};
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
	this->_trySaveDesync(this->_net->aborted());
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
	this->_trySaveDesync();
	if (status == Netplay::RollbackMachine::UpdateStatus::GameEnded || game->game->finished) {
		this->_leaveMatch();
		return;
	}
	game->screen->setMouseCursorGrabbed(!game->paused);
}

bool NetworkInGame::_waiting() const
{
	return this->_waitPanel && this->_waitPanel->isVisible();
}

void NetworkInGame::consumeEvent(const sf::Event &event)
{
	if (this->_waiting())
		return;
	InGame::consumeEvent(event);
}

void NetworkInGame::renderAbove() const
{
	if (this->_waiting()) {
		game->cursorHidden = false;
		// The gray panel already covers the game. Skip the faction cursor and placement ghost.
		if (!this->_tickTimes.empty()) {
			char details[96];
			auto old = game->screen->getView();
			Vector2u size = game->screen->getSize();
			sf::View view{sf::FloatRect{{0, 0}, size.to<float>()}};
			float avg = 0;
			float w = 0;

			for (auto tick : this->_tickTimes) {
				avg += tick;
				w = std::max(w, tick);
			}
			avg /= this->_tickTimes.size();
			snprintf(details, sizeof(details), "%.zuTPS (l%.2fms a%.2fms w%.2fms)", this->_tickTimestamp.size(), 1000 * this->_tickTimes.back(), 1000 * avg, 1000 * w);
			game->screen->setView(view);
			game->screen->displayElement(sf::String(details), {0, size.y - 35.f}, size.x, Screen::ALIGN_LEFT);
			game->screen->setView(old);
		}
	} else
		InGame::renderAbove();

	char buffer[160];
	auto old = game->screen->getView();
	Vector2u size = game->screen->getSize();
	sf::View view{sf::FloatRect{{0, 0}, size.to<float>()}};

	game->screen->setView(view);
	if (this->_net->desynced()) {
		Netplay::Connection::SyncStatus sync = this->_net->syncStatus();
		float top = 20.f * guiScale;
		float line = top + 4.f;
		char checksum[32];

		game->screen->borderColor(1, Color::Black);
		game->screen->fillColor(Color::Red);
		game->screen->textSize(static_cast<size_t>(16.f * guiScale));
		game->screen->displayElement("DESYNC DETECTED", {4.f, line}, size.x, Screen::ALIGN_LEFT);
		line += 20.f * guiScale;
		snprintf(checksum, sizeof(checksum), "%016llX", static_cast<unsigned long long>(sync.localChecksum));
		game->screen->displayElement(
			sf::String("Tick " + std::to_string(sync.tick) + "  P" + std::to_string(sync.localIndex) + " " + checksum),
			{4.f, line},
			size.x,
			Screen::ALIGN_LEFT
		);
		line += 18.f * guiScale;
		for (const Netplay::Connection::PeerSync &peer : sync.peers) {
			std::string text = "P" + std::to_string(peer.playerIndex) + " ";

			if (peer.haveChecksum)  {
				snprintf(checksum, sizeof(checksum), "%016llX", static_cast<unsigned long long>(peer.checksum));
				text += checksum;
				if (peer.tick != sync.tick)
					text += " @" + std::to_string(peer.tick);
			} else
				text += "waiting";
			game->screen->displayElement(sf::String(text), {4.f, line}, size.x, Screen::ALIGN_LEFT);
			line += 18.f * guiScale;
		}
		game->screen->borderColor();
		game->screen->fillColor();
		game->screen->textSize(30);
	}
	if (this->_rollback) {
		auto last = this->_rollback->getLastDelayTimes();
		auto avg = this->_rollback->getLastAvgDelayTimes();

		snprintf(
			buffer,
			sizeof(buffer),
			"Delay %u  rollback %zu/%zu  pace %.0f%%  net %.2f|%.2f ms  avg %.2f|%.2f ms",
			this->_net->delayTicks(),
			this->_rollback->getBufferSize(),
			this->_rollback->getMaxBufferSize(),
			this->_rollback->getPace() * 100.f,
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
