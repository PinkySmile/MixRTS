//
// Created by PinkySmile on 12/11/2026.
//

#ifndef MIXRTS_REPLAYINGAME_HPP
#define MIXRTS_REPLAYINGAME_HPP


#include <optional>
#include "ViewerInGame.hpp"
#include "Data/ReplayInputSimulator.hpp"

class ReplayInGame : public ViewerInGame {
private:
	ReplayData _replay;
	std::optional<ReplayInputSimulator> _sim;
	size_t _pov = static_cast<size_t>(-1);
	float _viewerScale = 1;

	[[nodiscard]] bool _following() const;
	[[nodiscard]] bool _canFollow(size_t player) const;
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
	void consumeEvent(const sf::Event &event) override;

	static ReplayInGame *create(SceneArguments *);
};


#endif //MIXRTS_REPLAYINGAME_HPP
