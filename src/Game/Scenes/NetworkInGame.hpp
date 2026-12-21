//
// Created by PinkySmile on 30/11/2026.
//

#ifndef MIXRTS_NETWORKINGAME_HPP
#define MIXRTS_NETWORKINGAME_HPP


#include <cstdint>
#include <set>
#include <vector>
#include "InGame.hpp"

namespace Netplay {
	class DelayInput;
	class LocalInput;
	class RemoteInput;
}

class NetworkInGame : public InGame {
private:
	std::shared_ptr<Netplay::Connection> _net;
	std::unique_ptr<Netplay::GameManagerSimulation> _sim;
	std::unique_ptr<Netplay::RollbackMachine> _rollback;
	std::vector<std::unique_ptr<Netplay::DelayInput>> _delays;
	std::vector<Netplay::RemoteInput *> _remotes;
	Netplay::LocalInput *_local = nullptr;
	tgui::Label::Ptr _waitLabel;
	tgui::Panel::Ptr _waitPanel;
	bool _netEnded = false;
	bool _netReadySent = false;
	uint32_t _feedId = 0;
	std::string _netError;
	std::set<uint32_t> _pendingDesyncSaves;
	std::set<uint32_t> _savedDesyncTicks;

	void _startRollback();
	void _endNet();
	void _leaveMatch();
	void _queueDesyncSave(uint32_t tick);
	void _trySaveDesync(bool force = false);
	void _saveReplay(const std::filesystem::path &dir);

public:
	NetworkInGame(
		GameStartParams &params,
		std::function<void (const std::string &)> &cb,
		std::shared_ptr<Netplay::Connection> net
	);
	~NetworkInGame() override;
	void update() override;
	void consumeEvent(const sf::Event &event) override;
	void renderAbove() const override;
	[[nodiscard]] bool _waiting() const;
};


#endif //MIXRTS_NETWORKINGAME_HPP
