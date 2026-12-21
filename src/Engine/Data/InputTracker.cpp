//
// Created by PinkySmile on 21/12/2026.
//

#include <algorithm>
#include "InputTracker.hpp"
#include "Resources/Game.hpp"

namespace {
	constexpr size_t MOUSE_BIT = 101;

	bool keyBit(sf::Keyboard::Key key, size_t &bit)
	{
		int code = static_cast<int>(key);

		if (code < 0 || code > 100)
			return false;
		bit = static_cast<size_t>(code);
		return true;
	}

	bool mouseBit(sf::Mouse::Button button, size_t &bit)
	{
		int code = static_cast<int>(button);

		if (code < 0 || code > 4)
			return false;
		bit = MOUSE_BIT + static_cast<size_t>(code);
		return true;
	}
}

void InputTracker::startMatch()
{
	this->_clock.restart();
	this->_started = true;
	this->_pressed.reset();
	this->_events.clear();
}

uint32_t InputTracker::now() const
{
	if (!this->_started)
		return 0;

	int64_t ms = this->_clock.getElapsedTime().asMilliseconds();

	if (ms < 0)
		return 0;
	if (ms > UINT32_MAX)
		return UINT32_MAX;
	return static_cast<uint32_t>(ms);
}

void InputTracker::_press(size_t bit)
{
	this->_held[bit] = true;
	this->_pressed[bit] = true;
}

void InputTracker::_release(size_t bit)
{
	this->_held[bit] = false;
}

void InputTracker::_queue(const ReplayAction &action)
{
	if (!game || !game->settings.extraInputEvents)
		return;
	this->_events.push_back(action);
}

Vector2u InputTracker::_norm(Vector2i pos) const
{
	Vector2u size{1, 1};

	if (game && game->screen)
		size = game->screen->getSize();
	if (size.x == 0)
		size.x = 1;
	if (size.y == 0)
		size.y = 1;

	auto axis = [](int value, unsigned extent) -> unsigned {
		if (value < 0)
			value = 0;
		if (static_cast<unsigned>(value) > extent)
			value = static_cast<int>(extent);
		return static_cast<unsigned>((static_cast<uint64_t>(value) * 65535u) / extent);
	};

	return {axis(pos.x, size.x), axis(pos.y, size.y)};
}

void InputTracker::handle(const sf::Event &event)
{
	uint32_t time = this->now();

	if (event.is<sf::Event::FocusLost>()) {
		this->_held.reset();
		return;
	}
	if (auto key = event.getIf<sf::Event::KeyPressed>()) {
		size_t bit = 0;

		if (!keyBit(key->code, bit))
			return;
		this->_press(bit);
		this->_queue(KeyPressedEvent{time, static_cast<uint8_t>(bit)});
		return;
	}
	if (auto key = event.getIf<sf::Event::KeyReleased>()) {
		size_t bit = 0;

		if (!keyBit(key->code, bit))
			return;
		this->_release(bit);
		this->_queue(KeyReleasedEvent{time, static_cast<uint8_t>(bit)});
		return;
	}
	if (auto button = event.getIf<sf::Event::MouseButtonPressed>()) {
		size_t bit = 0;

		if (!mouseBit(button->button, bit))
			return;
		this->_press(bit);
		this->_queue(MouseButtonPressedEvent{time, static_cast<uint8_t>(bit - MOUSE_BIT), this->_norm(button->position)});
		return;
	}
	if (auto button = event.getIf<sf::Event::MouseButtonReleased>()) {
		size_t bit = 0;

		if (!mouseBit(button->button, bit))
			return;
		this->_release(bit);
		this->_queue(MouseButtonReleasedEvent{time, static_cast<uint8_t>(bit - MOUSE_BIT), this->_norm(button->position)});
		return;
	}
	if (auto wheel = event.getIf<sf::Event::MouseWheelScrolled>()) {
		this->_queue(MouseWheelScrolledEvent{
			time,
			static_cast<uint8_t>(wheel->wheel),
			wheel->delta,
			this->_norm(wheel->position)
		});
		return;
	}
	if (auto button = event.getIf<sf::Event::JoystickButtonPressed>()) {
		if (button->joystickId > 255 || button->button > 255)
			return;
		this->_queue(ControllerButtonPressedEvent{
			time,
			static_cast<uint8_t>(button->joystickId),
			static_cast<uint8_t>(button->button)
		});
		return;
	}
	if (auto button = event.getIf<sf::Event::JoystickButtonReleased>()) {
		if (button->joystickId > 255 || button->button > 255)
			return;
		this->_queue(ControllerButtonReleasedEvent{
			time,
			static_cast<uint8_t>(button->joystickId),
			static_cast<uint8_t>(button->button)
		});
		return;
	}
	if (auto axis = event.getIf<sf::Event::JoystickMoved>()) {
		if (axis->joystickId > 255)
			return;
		this->_queue(ControllerAxisMovedEvent{
			time,
			static_cast<uint8_t>(axis->joystickId),
			static_cast<uint8_t>(axis->axis),
			axis->position
		});
	}
}

std::bitset<128> InputTracker::sampleKeys()
{
	std::bitset<128> keys = this->_held | this->_pressed;

	this->_pressed.reset();
	return keys;
}

std::vector<ReplayAction> InputTracker::takeEvents(size_t maxEvents)
{
	std::vector<ReplayAction> out;
	size_t count = std::min(maxEvents, this->_events.size());

	out.reserve(count);
	for (size_t i = 0; i < count; i++) {
		out.push_back(std::move(this->_events.front()));
		this->_events.pop_front();
	}
	return out;
}

size_t InputTracker::pendingEvents() const
{
	return this->_events.size();
}
