//
// Created by PinkySmile on 08/12/2026.
//

#ifndef MIXRTS_ACTIONCONVERSION_HPP
#define MIXRTS_ACTIONCONVERSION_HPP


#include <optional>
#include "Data/Replay.hpp"

//! Replay actions that only describe this machine's UI. They are not orders.
[[nodiscard]] std::optional<UI::Event> toUiEvent(const ReplayAction &action);
[[nodiscard]] ReplayAction toReplayAction(const UI::Event &event);


#endif //MIXRTS_ACTIONCONVERSION_HPP
