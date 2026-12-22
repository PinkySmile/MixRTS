//
// Created by PinkySmile on 21/12/2026.
//

#include "ReplayInputSimulator.hpp"

namespace {
	constexpr size_t MOUSE_BIT = 101;
	constexpr size_t KEY_BITS = 101;
	constexpr size_t MOUSE_BITS = 5;

	Vector2u safeScreen(Vector2u screen)
	{
		if (screen.x == 0)
			screen.x = 1;
		if (screen.y == 0)
			screen.y = 1;
		return screen;
	}

	bool held(const std::bitset<128> &keys, sf::Keyboard::Key key)
	{
		int code = static_cast<int>(key);

		return code >= 0 && code <= 100 && keys[static_cast<size_t>(code)];
	}
}

ReplayInputSimulator::ReplayInputSimulator(const std::vector<ReplayInput> &inputs, const std::vector<RecordedAction> &actions) :
	_inputs(&inputs),
	_actions(&actions)
{
}

Vector2u ReplayInputSimulator::_logical(Vector2u fallback) const
{
	if (this->_screenSize)
		return safeScreen(*this->_screenSize);
	return safeScreen(fallback);
}

Vector2i ReplayInputSimulator::_pixel(Vector2u norm, Vector2u screen) const
{
	screen = safeScreen(screen);
	return {
		static_cast<int>((static_cast<uint64_t>(norm.x) * screen.x) / 65535u),
		static_cast<int>((static_cast<uint64_t>(norm.y) * screen.y) / 65535u)
	};
}

void ReplayInputSimulator::_noteEnvironment(const ReplayAction &action)
{
	if (auto *size = std::get_if<ScreenSizeChanged>(&action))
		this->_screenSize = size->size;
	else if (auto *settings = std::get_if<SettingsChanged>(&action))
		this->_scale = settings->scale;
}

void ReplayInputSimulator::_moveTo(std::vector<sf::Event> &out, Vector2i pos)
{
	if (pos == this->_mouse)
		return;
	this->_mouse = pos;
	out.emplace_back(sf::Event::MouseMoved{pos});
}

sf::Event ReplayInputSimulator::_keyEvent(size_t bit, bool down) const
{
	auto code = static_cast<sf::Keyboard::Key>(bit);
	bool alt = held(this->_keys, sf::Keyboard::Key::LAlt) || held(this->_keys, sf::Keyboard::Key::RAlt);
	bool control = held(this->_keys, sf::Keyboard::Key::LControl) || held(this->_keys, sf::Keyboard::Key::RControl);
	bool shift = held(this->_keys, sf::Keyboard::Key::LShift) || held(this->_keys, sf::Keyboard::Key::RShift);
	bool system = held(this->_keys, sf::Keyboard::Key::LSystem) || held(this->_keys, sf::Keyboard::Key::RSystem);

	if (down)
		return sf::Event::KeyPressed{code, sf::Keyboard::Scancode::Unknown, alt, control, shift, system};
	return sf::Event::KeyReleased{code, sf::Keyboard::Scancode::Unknown, alt, control, shift, system};
}

void ReplayInputSimulator::_setKey(std::vector<sf::Event> &out, size_t bit, bool down)
{
	if (bit >= KEY_BITS || this->_keys[bit] == down)
		return;
	this->_keys[bit] = down;
	out.push_back(this->_keyEvent(bit, down));
}

void ReplayInputSimulator::_setButton(std::vector<sf::Event> &out, size_t bit, bool down, Vector2i pos)
{
	if (bit >= MOUSE_BITS)
		return;
	this->_moveTo(out, pos);
	if (this->_keys[MOUSE_BIT + bit] == down)
		return;
	this->_keys[MOUSE_BIT + bit] = down;

	auto button = static_cast<sf::Mouse::Button>(bit);

	if (down)
		out.emplace_back(sf::Event::MouseButtonPressed{button, pos});
	else
		out.emplace_back(sf::Event::MouseButtonReleased{button, pos});
}

std::vector<sf::Event> ReplayInputSimulator::step(size_t frame, Vector2u screen)
{
	std::vector<sf::Event> out;
	std::bitset<128> touched;
	uint32_t tag = static_cast<uint32_t>(frame + 1);

	// Environment first, so a resize recorded on this tick scales the events of the same tick.
	while (this->_cursor < this->_actions->size() && (*this->_actions)[this->_cursor].frame < tag)
		this->_cursor++;
	size_t look = this->_cursor;

	while (look < this->_actions->size() && (*this->_actions)[look].frame == tag) {
		this->_noteEnvironment((*this->_actions)[look].action);
		look++;
	}

	Vector2u logical = this->_logical(screen);

	while (this->_cursor < this->_actions->size() && (*this->_actions)[this->_cursor].frame == tag) {
		const ReplayAction &action = (*this->_actions)[this->_cursor++].action;

		if (auto *pressed = std::get_if<KeyPressedEvent>(&action)) {
			if (pressed->key <= 100) {
				touched[pressed->key] = true;
				this->_setKey(out, pressed->key, true);
			}
		} else if (auto *released = std::get_if<KeyReleasedEvent>(&action)) {
			if (released->key <= 100) {
				touched[released->key] = true;
				this->_setKey(out, released->key, false);
			}
		} else if (auto *pressed = std::get_if<MouseButtonPressedEvent>(&action)) {
			if (pressed->button < MOUSE_BITS) {
				touched[MOUSE_BIT + pressed->button] = true;
				this->_setButton(out, pressed->button, true, this->_pixel(pressed->pos, logical));
			}
		} else if (auto *released = std::get_if<MouseButtonReleasedEvent>(&action)) {
			if (released->button < MOUSE_BITS) {
				touched[MOUSE_BIT + released->button] = true;
				this->_setButton(out, released->button, false, this->_pixel(released->pos, logical));
			}
		} else if (auto *wheel = std::get_if<MouseWheelScrolledEvent>(&action)) {
			Vector2i pos = this->_pixel(wheel->pos, logical);

			this->_moveTo(out, pos);
			out.emplace_back(sf::Event::MouseWheelScrolled{
				static_cast<sf::Mouse::Wheel>(wheel->wheel),
				wheel->delta,
				pos
			});
		}
	}

	const ReplayInput *sample = this->input(frame);

	if (!sample)
		return out;

	this->_moveTo(out, this->_pixel(sample->mouse, logical));
	// Modifiers first, so a key pressed on the same tick already reports Shift, Control, Alt and System.
	for (sf::Keyboard::Key modifier : {
		sf::Keyboard::Key::LControl, sf::Keyboard::Key::RControl,
		sf::Keyboard::Key::LShift, sf::Keyboard::Key::RShift,
		sf::Keyboard::Key::LAlt, sf::Keyboard::Key::RAlt,
		sf::Keyboard::Key::LSystem, sf::Keyboard::Key::RSystem
	}) {
		size_t bit = static_cast<size_t>(modifier);

		if (bit < KEY_BITS && !touched[bit])
			this->_setKey(out, bit, sample->keys[bit]);
	}
	for (size_t bit = 0; bit < KEY_BITS; bit++)
		if (!touched[bit])
			this->_setKey(out, bit, sample->keys[bit]);
	for (size_t bit = 0; bit < MOUSE_BITS; bit++)
		if (!touched[MOUSE_BIT + bit])
			this->_setButton(out, bit, sample->keys[MOUSE_BIT + bit], this->_mouse);
	return out;
}

void ReplayInputSimulator::snap(size_t frame, Vector2u screen)
{
	uint32_t tag = static_cast<uint32_t>(frame + 1);

	this->_cursor = 0;
	this->_screenSize.reset();
	this->_scale.reset();
	while (this->_cursor < this->_actions->size() && (*this->_actions)[this->_cursor].frame <= tag) {
		this->_noteEnvironment((*this->_actions)[this->_cursor].action);
		this->_cursor++;
	}

	const ReplayInput *sample = this->input(frame);

	if (!sample) {
		this->_mouse = {};
		this->_keys.reset();
		return;
	}
	this->_mouse = this->_pixel(sample->mouse, this->_logical(screen));
	this->_keys = sample->keys;
	// Camera flags share the bitset. Only keys and mouse buttons are simulated.
	for (size_t bit = KEY_BITS + MOUSE_BITS; bit < this->_keys.size(); bit++)
		this->_keys[bit] = false;
}

Vector2i ReplayInputSimulator::mouse() const
{
	return this->_mouse;
}

const std::bitset<128> &ReplayInputSimulator::keys() const
{
	return this->_keys;
}

const ReplayInput *ReplayInputSimulator::input(size_t frame) const
{
	if (frame >= this->_inputs->size())
		return nullptr;
	return &(*this->_inputs)[frame];
}

std::optional<Vector2u> ReplayInputSimulator::screenSize() const
{
	return this->_screenSize;
}

std::optional<float> ReplayInputSimulator::scale() const
{
	return this->_scale;
}
