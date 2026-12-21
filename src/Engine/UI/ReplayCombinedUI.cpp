//
// Created by PinkySmile on 12/11/2026.
//

#include "ReplayCombinedUI.hpp"
#include "ActionConversion.hpp"
#include "Data/Player.hpp"
#include "Data/GameManager.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"

ReplayCombinedUI::ReplayCombinedUI(
	const std::vector<Faction> &factions,
	UIState *uiState,
	GameManager *manager,
	Player *owner,
	std::vector<MapState> &mapStates,
	size_t playerIndex,
	std::vector<RecordedAction> actions
) :
	CombinedUI(factions, uiState, manager, owner, mapStates, playerIndex),
	_playback(std::move(actions))
{
}

void ReplayCombinedUI::_captureInput()
{
}

void ReplayCombinedUI::update()
{
	// The viewer's screen and scale are not part of the recorded game.
	this->_updateUis();
}

std::optional<UI::Event> ReplayCombinedUI::pollEvent()
{
	for (auto &ui : this->_uis)
		if (ui)
			while (ui->pollEvent());

	auto tick = static_cast<uint32_t>(this->_manager->getTick());

	if (tick == 0)
		tick = 1;
	while (this->_playbackIndex < this->_playback.size() && this->_playback[this->_playbackIndex].frame == tick) {
		ReplayAction action = this->_playback[this->_playbackIndex++].action;

		// Re-record so a replay saved from playback contains the same actions.
		this->_record(action);
		if (auto *changed = std::get_if<UIChanged>(&action)) {
			assert_msg(changed->index < this->_uis.size(), std::to_string(changed->index));
			this->_applyUi(changed->index);
			continue;
		}
		if (std::holds_alternative<ScreenSizeChanged>(action) || std::holds_alternative<SettingsChanged>(action) || isRawInputAction(action))
			continue;
		return toUiEvent(action);
	}
	return std::nullopt;
}
