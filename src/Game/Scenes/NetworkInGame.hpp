//
// Created by PinkySmile on 30/11/2026.
//

#ifndef MIXRTS_NETWORKINGAME_HPP
#define MIXRTS_NETWORKINGAME_HPP


#include "InGame.hpp"

class NetworkInGame : public InGame {
private:
	std::shared_ptr<Netplay::Connection> _net;
	std::unique_ptr<Netplay::GameManagerSimulation> _sim;
	std::unique_ptr<Netplay::RollbackMachine> _rollback;
	NetworkCombinedUI *_localUi = nullptr;
	tgui::Label::Ptr _waitLabel;
	bool _netEnded = false;
	bool _netReadySent = false;
	std::string _netError;

	void _updateNetwork();
	void _startRollback();
	void _endNet();
	void _leaveMatch();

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
};


#endif //MIXRTS_NETWORKINGAME_HPP
