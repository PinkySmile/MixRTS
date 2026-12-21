//
// Created by PinkySmile on 29/11/2026.
//

#ifndef MIXRTS_REPLAYCOMBINEDUI_HPP
#define MIXRTS_REPLAYCOMBINEDUI_HPP


#include "CombinedUI.hpp"

//! Plays a preloaded action list back. Events produced by the real UIs are discarded.
class MYDLL_API ReplayCombinedUI : public CombinedUI {
public:
	ReplayCombinedUI(
		const std::vector<Faction> &factions,
		UIState *uiState,
		GameManager *manager,
		Player *owner,
		std::vector<MapState> &mapStates,
		size_t playerIndex,
		std::vector<RecordedAction> actions
	);

	void update() override;
	std::optional<UI::Event> pollEvent() override;

protected:
	void _captureInput() override;

private:
	std::vector<RecordedAction> _playback;
	size_t _playbackIndex = 0;
};


#endif //MIXRTS_REPLAYCOMBINEDUI_HPP
