//
// Created by PinkySmile on 08/12/2026.
//

#include "ActionConversion.hpp"

std::optional<UI::Event> toUiEvent(const ReplayAction &action)
{
	return std::visit([](auto &&arg) -> std::optional<UI::Event> {
		using T = std::decay_t<decltype(arg)>;
		if constexpr (std::is_same_v<T, ScreenSizeChanged> || std::is_same_v<T, SettingsChanged> || std::is_same_v<T, UIChanged>)
			return std::nullopt;
		else
			return UI::Event{arg};
	}, action);
}

ReplayAction toReplayAction(const UI::Event &event)
{
	return std::visit([](auto &&arg) -> ReplayAction {
		return arg;
	}, event);
}
