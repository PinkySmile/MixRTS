//
// Created by PinkySmile on 21/12/2026.
//

#ifndef MIXRTS_INPUTTRACKER_HPP
#define MIXRTS_INPUTTRACKER_HPP


#include <bitset>
#include <cstdint>
#include <deque>
#include <SFML/System/Clock.hpp>
#include <SFML/Window/Event.hpp>
#include "Replay.hpp"

//! Live keyboard, mouse and controller state for replay recording.
//! One instance belongs to the local machine. Netplay sends its samples to the other peers.
class MYDLL_API InputTracker {
public:
	//! Restarts the match clock and drops taps and raw events from before the match.
	//! Keys that are still held stay held.
	void startMatch();
	//! Milliseconds since startMatch(). 0 before the first startMatch().
	[[nodiscard]] uint32_t now() const;
	void handle(const sf::Event &event);

	//! Held keys and buttons, plus every key pressed since the previous sample.
	[[nodiscard]] std::bitset<128> sampleKeys();
	//! Oldest pending raw events, at most maxEvents. The rest stay queued for later ticks.
	[[nodiscard]] std::vector<ReplayAction> takeEvents(size_t maxEvents);
	[[nodiscard]] size_t pendingEvents() const;

private:
	void _press(size_t bit);
	void _release(size_t bit);
	void _queue(const ReplayAction &action);
	[[nodiscard]] Vector2u _norm(Vector2i pos) const;

	sf::Clock _clock;
	bool _started = false;
	std::bitset<128> _held;
	std::bitset<128> _pressed;
	std::deque<ReplayAction> _events;
};


#endif //MIXRTS_INPUTTRACKER_HPP
