//
// Created by PinkySmile on 12/11/2026.
//

#ifndef MIXRTS_REPLAYINGAME_HPP
#define MIXRTS_REPLAYINGAME_HPP


#include <optional>
#include "InGame.hpp"
#include "Data/ReplayInputSimulator.hpp"

class ReplayInGame : public InGame {
private:
	ReplayData _replay;
	std::optional<ReplayInputSimulator> _sim;
	size_t _pov = static_cast<size_t>(-1);
	tgui::Panel::Ptr _shield;
	float _viewerScale = 1;
	bool _shieldAdded = false;

	[[nodiscard]] bool _following() const;
	[[nodiscard]] bool _canFollow(size_t player) const;
	void _ensureShield();
	void _applyDisplay();
	void _applyCamera(size_t frame);
	void _syncPov();
	void _applyFrame(uint64_t tick);
	void _forwardToGui(const sf::Event &event);
	void _stopFollowing();

public:
	ReplayInGame(ReplayData replay, std::function<void (const std::string &)> &cb);
	~ReplayInGame() override;
	void update() override;
	void renderAbove() const override;
	void consumeEvent(const sf::Event &event) override;

	static ReplayInGame *create(SceneArguments *);
};


#endif //MIXRTS_REPLAYINGAME_HPP
