//
// Created by PinkySmile on 21/12/2026.
//

#ifndef MIXRTS_REPLAYINPUTSIMULATOR_HPP
#define MIXRTS_REPLAYINPUTSIMULATOR_HPP


#include <bitset>
#include <optional>
#include <vector>
#include <SFML/Window/Event.hpp>
#include "Replay.hpp"

//! Turns one player's recorded inputs back into the events that player produced.
//! The caller owns the input and action vectors. They must outlive the simulator.
class MYDLL_API ReplayInputSimulator {
public:
	ReplayInputSimulator(const std::vector<ReplayInput> &inputs, const std::vector<RecordedAction> &actions);

	//! Events for the tick that is about to run. `frame` is GameManager::getTick() before that tick.
	//! Applies the raw events tagged frame+1, then reconciles the mouse and keys with inputs[frame].
	//! `screen` is the logical size used when the replay never recorded a screen size.
	[[nodiscard]] std::vector<sf::Event> step(size_t frame, Vector2u screen);
	//! Adopts the mouse, keys and environment of `frame` without emitting events.
	void snap(size_t frame, Vector2u screen);

	[[nodiscard]] Vector2i mouse() const;
	[[nodiscard]] const std::bitset<128> &keys() const;
	//! Input recorded for `frame`, or nullptr when the replay has no such frame.
	[[nodiscard]] const ReplayInput *input(size_t frame) const;
	[[nodiscard]] std::optional<Vector2u> screenSize() const;
	[[nodiscard]] std::optional<float> scale() const;

private:
	const std::vector<ReplayInput> *_inputs;
	const std::vector<RecordedAction> *_actions;
	size_t _cursor = 0;
	Vector2i _mouse;
	std::bitset<128> _keys;
	std::optional<Vector2u> _screenSize;
	std::optional<float> _scale;

	void _noteEnvironment(const ReplayAction &action);
	[[nodiscard]] Vector2u _logical(Vector2u fallback) const;
	[[nodiscard]] Vector2i _pixel(Vector2u norm, Vector2u screen) const;
	void _moveTo(std::vector<sf::Event> &out, Vector2i pos);
	void _setKey(std::vector<sf::Event> &out, size_t bit, bool down);
	void _setButton(std::vector<sf::Event> &out, size_t bit, bool down, Vector2i pos);
	[[nodiscard]] sf::Event _keyEvent(size_t bit, bool down) const;
};


#endif //MIXRTS_REPLAYINPUTSIMULATOR_HPP
