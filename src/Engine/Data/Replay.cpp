//
// Created by PinkySmile on 12/11/2026.
//

#include <atomic>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include "Replay.hpp"

#include "Debug/Profiler.hpp"
#include "Resources/SceneArgument.hpp"
#include "Resources/Assert.hpp"

namespace {

class BinaryWriter {
private:
	std::ostream &_out;

public:
	explicit BinaryWriter(std::ostream &out) : _out(out) {}

	void bytes(const void *data, size_t size)
	{
		this->_out.write(static_cast<const char *>(data), static_cast<std::streamsize>(size));
		assert_msg(this->_out, "Failed to write replay file");
	}

	void u8(uint8_t v) { this->bytes(&v, 1); }

	void u16(uint16_t v)
	{
		uint8_t b[2] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)};
		this->bytes(b, 2);
	}

	void u32(uint32_t v)
	{
		uint8_t b[4] = {
			static_cast<uint8_t>(v),
			static_cast<uint8_t>(v >> 8),
			static_cast<uint8_t>(v >> 16),
			static_cast<uint8_t>(v >> 24)
		};
		this->bytes(b, 4);
	}

	void f32(float v)
	{
		uint32_t bits;
		static_assert(sizeof(float) == 4);
		std::memcpy(&bits, &v, 4);
		this->u32(bits);
	}

	void varint(uint64_t v)
	{
		while (v >= 0x80) {
			this->u8(static_cast<uint8_t>(v) | 0x80);
			v >>= 7;
		}
		this->u8(static_cast<uint8_t>(v));
	}

	void str(const std::string &s)
	{
		this->varint(s.size());
		this->bytes(s.data(), s.size());
	}

	void vec2f(Vector2f v)
	{
		this->f32(v.x);
		this->f32(v.y);
	}

	void vec2s(Vector2u v)
	{
		assert_msg(v.x <= 65535 && v.y <= 65535, "Replay coordinate does not fit in 16 bits");
		this->u16(static_cast<uint16_t>(v.x));
		this->u16(static_cast<uint16_t>(v.y));
	}

	void input(const ReplayInput &value)
	{
		std::bitset<128> bits = value.keys;

		bits[126] = value.cameraPos.has_value();
		bits[127] = value.cameraSize.has_value();
		this->u16(static_cast<uint16_t>(value.mouse.x));
		this->u16(static_cast<uint16_t>(value.mouse.y));
		for (size_t i = 0; i < 16; i++) {
			uint8_t byte = 0;

			for (size_t bit = 0; bit < 8; bit++)
				if (bits[i * 8 + bit])
					byte |= static_cast<uint8_t>(1u << bit);
			this->u8(byte);
		}
		if (value.cameraPos)
			this->vec2s(*value.cameraPos);
		if (value.cameraSize)
			this->vec2s(*value.cameraSize);
	}

	void keys(const std::bitset<128> &value)
	{
		for (size_t i = 0; i < 16; i++) {
			uint8_t byte = 0;

			for (size_t bit = 0; bit < 8; bit++)
				if (value[i * 8 + bit])
					byte |= static_cast<uint8_t>(1u << bit);
			this->u8(byte);
		}
	}

	void indices(const std::vector<unsigned> &values)
	{
		this->varint(values.size());
		for (unsigned value : values)
			this->u32(value);
	}
};

class BinaryReader {
private:
	std::istream &_in;

public:
	explicit BinaryReader(std::istream &in) : _in(in) {}

	void bytes(void *data, size_t size)
	{
		this->_in.read(static_cast<char *>(data), static_cast<std::streamsize>(size));
		assert_exp(this->_in.gcount() == static_cast<std::streamsize>(size));
	}

	uint8_t u8()
	{
		uint8_t v;
		this->bytes(&v, 1);
		return v;
	}

	uint16_t u16()
	{
		uint8_t b[2];
		this->bytes(b, 2);
		return static_cast<uint16_t>(b[0] | (b[1] << 8));
	}

	uint32_t u32()
	{
		uint8_t b[4];
		this->bytes(b, 4);
		return static_cast<uint32_t>(b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24));
	}

	float f32()
	{
		uint32_t bits = this->u32();
		float v;
		std::memcpy(&v, &bits, 4);
		return v;
	}

	uint64_t varint()
	{
		uint64_t v = 0;
		int shift = 0;

		for (int i = 0; i < 10; i++) {
			uint8_t byte = this->u8();

			v |= static_cast<uint64_t>(byte & 0x7F) << shift;
			if ((byte & 0x80) == 0)
				return v;
			shift += 7;
		}
		assert_not_reached_msg("Replay varint is too long");
	}

	std::string str()
	{
		uint64_t len = this->varint();
		assert_msg(len <= 1'000'000, "Replay string is too long");

		std::string s(static_cast<size_t>(len), '\0');
		if (len)
			this->bytes(s.data(), static_cast<size_t>(len));
		return s;
	}

	Vector2f vec2f()
	{
		float x = this->f32();
		float y = this->f32();
		return {x, y};
	}

	Vector2u vec2s()
	{
		return {this->u16(), this->u16()};
	}

	std::vector<unsigned> indices()
	{
		uint64_t len = this->varint();
		assert_msg(len <= 100'000, "Replay unit list is too long");

		std::vector<unsigned> values(static_cast<size_t>(len));
		for (auto &value : values)
			value = this->u32();
		return values;
	}

	ReplayInput input()
	{
		ReplayInput value;

		value.mouse = {this->u16(), this->u16()};

		uint8_t bits[16];

		this->bytes(bits, 16);
		for (size_t i = 0; i < 16; i++)
			for (size_t bit = 0; bit < 8; bit++)
				value.keys[i * 8 + bit] = (bits[i] >> bit) & 1;
		// Bit 126: camera position. Bit 127: camera size. Both are Vector2s.
		if (value.keys[126])
			value.cameraPos = this->vec2s();
		if (value.keys[127])
			value.cameraSize = this->vec2s();
		value.keys[126] = false;
		value.keys[127] = false;
		return value;
	}

	std::bitset<128> keys()
	{
		std::bitset<128> value;
		uint8_t bits[16];

		this->bytes(bits, 16);
		for (size_t i = 0; i < 16; i++)
			for (size_t bit = 0; bit < 8; bit++)
				value[i * 8 + bit] = (bits[i] >> bit) & 1;
		value[126] = false;
		value[127] = false;
		return value;
	}
};

enum ActionId : uint8_t {
	/* 0   */ ACT_START_BUILD,
	/* 1   */ ACT_PLACE_BUILD,
	/* 2   */ ACT_CANCEL_BUILD,
	/* 3   */ ACT_DEPLOY,
	/* 4   */ ACT_MOVE,
	/* 5   */ ACT_HARVEST,
	/* 6   */ ACT_DUMP,
	/* 7   */ ACT_SET_PRIMARY,
	/* 8   */ ACT_REPAIR,
	/* 9   */ ACT_SELL,
	/* 10  */ ACT_ATTACK,
	/* 11  */ ACT_STOP,
	/* 12  */ ACT_OPEN_QUEUE,
	/* 13  */ ACT_CLOSE_QUEUE,
	/* 14  */ ACT_SURRENDERED,
	/* 15  */ ACT_SCATTER,
	/* 200 */ ACT_SCREEN = 200,
	/* 201 */ ACT_SETTINGS,
	/* 202 */ ACT_UI,
	/* 203 */ ACT_KEY_PRESSED,
	/* 204 */ ACT_KEY_RELEASED,
	/* 205 */ ACT_MOUSE_PRESSED,
	/* 206 */ ACT_MOUSE_RELEASED,
	/* 207 */ ACT_MOUSE_WHEEL,
	/* 208 */ ACT_PAD_PRESSED,
	/* 209 */ ACT_PAD_RELEASED,
	/* 210 */ ACT_PAD_AXIS,
};

void writeReplayAction(BinaryWriter &out, const ReplayAction &action)
{
	std::visit([&out](auto &&arg) {
		using T = std::decay_t<decltype(arg)>;
		if constexpr (std::is_same_v<T, UI::StartBuildEvent>) {
			out.u8(ACT_START_BUILD);
			out.str(arg.id);
			out.str(arg.queue);
		} else if constexpr (std::is_same_v<T, UI::PlaceBuildEvent>) {
			out.u8(ACT_PLACE_BUILD);
			out.str(arg.id);
			out.str(arg.queue);
			out.vec2s(arg.position);
		} else if constexpr (std::is_same_v<T, UI::CancelBuildEvent>) {
			out.u8(ACT_CANCEL_BUILD);
			out.str(arg.id);
			out.str(arg.queue);
		} else if constexpr (std::is_same_v<T, UI::DeployUnitEvent>) {
			out.u8(ACT_DEPLOY);
			out.u32(arg.index);
		} else if constexpr (std::is_same_v<T, UI::MoveUnitEvent>) {
			out.u8(ACT_MOVE);
			out.indices(arg.indices);
			out.vec2s(arg.position);
		} else if constexpr (std::is_same_v<T, UI::HarvestUnitEvent>) {
			out.u8(ACT_HARVEST);
			out.indices(arg.indices);
			out.vec2s(arg.position);
		} else if constexpr (std::is_same_v<T, UI::DumpUnitEvent>) {
			out.u8(ACT_DUMP);
			out.indices(arg.indices);
			out.u32(arg.hole);
		} else if constexpr (std::is_same_v<T, UI::SetPrimaryEvent>) {
			out.u8(ACT_SET_PRIMARY);
			out.u32(arg.index);
		} else if constexpr (std::is_same_v<T, UI::RepairEvent>) {
			out.u8(ACT_REPAIR);
			out.u32(arg.index);
		} else if constexpr (std::is_same_v<T, UI::SellEvent>) {
			out.u8(ACT_SELL);
			out.u32(arg.index);
		} else if constexpr (std::is_same_v<T, UI::AttackUnitEvent>) {
			out.u8(ACT_ATTACK);
			out.indices(arg.indices);
			out.u32(arg.target);
		} else if constexpr (std::is_same_v<T, UI::StopEvent>) {
			out.u8(ACT_STOP);
			out.indices(arg.indices);
		} else if constexpr (std::is_same_v<T, UI::OpenQueueEvent>) {
			out.u8(ACT_OPEN_QUEUE);
			out.str(arg.queue);
		} else if constexpr (std::is_same_v<T, UI::CloseQueueEvent>) {
			out.u8(ACT_CLOSE_QUEUE);
			out.str(arg.queue);
		} else if constexpr (std::is_same_v<T, UI::SurrenderEvent>) {
			out.u8(ACT_SURRENDERED);
			out.u8(arg.left);
		} else if constexpr (std::is_same_v<T, UI::ScatterEvent>) {
			out.u8(ACT_SCATTER);
			out.indices(arg.indices);
		} else if constexpr (std::is_same_v<T, ScreenSizeChanged>) {
			out.u8(ACT_SCREEN);
			out.vec2s(arg.size);
		} else if constexpr (std::is_same_v<T, SettingsChanged>) {
			out.u8(ACT_SETTINGS);
			out.f32(arg.scale);
		} else if constexpr (std::is_same_v<T, UIChanged>) {
			out.u8(ACT_UI);
			out.u32(arg.index);
		} else if constexpr (std::is_same_v<T, KeyPressedEvent>) {
			out.u8(ACT_KEY_PRESSED);
			out.u32(arg.time);
			out.u8(arg.key);
		} else if constexpr (std::is_same_v<T, KeyReleasedEvent>) {
			out.u8(ACT_KEY_RELEASED);
			out.u32(arg.time);
			out.u8(arg.key);
		} else if constexpr (std::is_same_v<T, MouseButtonPressedEvent>) {
			out.u8(ACT_MOUSE_PRESSED);
			out.u32(arg.time);
			out.u8(arg.button);
			out.vec2s(arg.pos);
		} else if constexpr (std::is_same_v<T, MouseButtonReleasedEvent>) {
			out.u8(ACT_MOUSE_RELEASED);
			out.u32(arg.time);
			out.u8(arg.button);
			out.vec2s(arg.pos);
		} else if constexpr (std::is_same_v<T, MouseWheelScrolledEvent>) {
			out.u8(ACT_MOUSE_WHEEL);
			out.u32(arg.time);
			out.u8(arg.wheel);
			out.f32(arg.delta);
			out.vec2s(arg.pos);
		} else if constexpr (std::is_same_v<T, ControllerButtonPressedEvent>) {
			out.u8(ACT_PAD_PRESSED);
			out.u32(arg.time);
			out.u8(arg.joystick);
			out.u8(arg.button);
		} else if constexpr (std::is_same_v<T, ControllerButtonReleasedEvent>) {
			out.u8(ACT_PAD_RELEASED);
			out.u32(arg.time);
			out.u8(arg.joystick);
			out.u8(arg.button);
		} else if constexpr (std::is_same_v<T, ControllerAxisMovedEvent>) {
			out.u8(ACT_PAD_AXIS);
			out.u32(arg.time);
			out.u8(arg.joystick);
			out.u8(arg.axis);
			out.f32(arg.position);
		} else
			static_assert(false, "Unhandled replay action");
	}, action);
}

ReplayAction readReplayAction(BinaryReader &in)
{
	switch (in.u8()) {
	case ACT_START_BUILD: {
		auto id = in.str();
		auto queue = in.str();
		return UI::StartBuildEvent{std::move(id), std::move(queue)};
	}
	case ACT_PLACE_BUILD: {
		auto id = in.str();
		auto queue = in.str();
		return UI::PlaceBuildEvent{std::move(id), std::move(queue), in.vec2s()};
	}
	case ACT_CANCEL_BUILD: {
		auto id = in.str();
		auto queue = in.str();
		return UI::CancelBuildEvent{std::move(id), std::move(queue)};
	}
	case ACT_DEPLOY:
		return UI::DeployUnitEvent{in.u32()};
	case ACT_MOVE: {
		auto ids = in.indices();
		return UI::MoveUnitEvent{std::move(ids), in.vec2s()};
	}
	case ACT_HARVEST: {
		auto ids = in.indices();
		return UI::HarvestUnitEvent{std::move(ids), in.vec2s()};
	}
	case ACT_DUMP: {
		auto ids = in.indices();
		return UI::DumpUnitEvent{std::move(ids), in.u32()};
	}
	case ACT_SET_PRIMARY:
		return UI::SetPrimaryEvent{in.u32()};
	case ACT_REPAIR:
		return UI::RepairEvent{in.u32()};
	case ACT_SELL:
		return UI::SellEvent{in.u32()};
	case ACT_ATTACK: {
		auto ids = in.indices();
		return UI::AttackUnitEvent{std::move(ids), in.u32()};
	}
	case ACT_STOP:
		return UI::StopEvent{in.indices()};
	case ACT_OPEN_QUEUE:
		return UI::OpenQueueEvent{in.str()};
	case ACT_CLOSE_QUEUE:
		return UI::CloseQueueEvent{in.str()};
	case ACT_SURRENDERED:
		return UI::SurrenderEvent{static_cast<bool>(in.u8())};
	case ACT_SCATTER:
		return UI::ScatterEvent{in.indices()};
	case ACT_SCREEN:
		return ScreenSizeChanged{in.vec2s()};
	case ACT_SETTINGS:
		return SettingsChanged{in.f32()};
	case ACT_UI:
		return UIChanged{in.u32()};
	case ACT_KEY_PRESSED: {
		uint32_t time = in.u32();
		return KeyPressedEvent{time, in.u8()};
	}
	case ACT_KEY_RELEASED: {
		uint32_t time = in.u32();
		return KeyReleasedEvent{time, in.u8()};
	}
	case ACT_MOUSE_PRESSED: {
		uint32_t time = in.u32();
		uint8_t button = in.u8();
		return MouseButtonPressedEvent{time, button, in.vec2s()};
	}
	case ACT_MOUSE_RELEASED: {
		uint32_t time = in.u32();
		uint8_t button = in.u8();
		return MouseButtonReleasedEvent{time, button, in.vec2s()};
	}
	case ACT_MOUSE_WHEEL: {
		uint32_t time = in.u32();
		uint8_t wheel = in.u8();
		float delta = in.f32();
		return MouseWheelScrolledEvent{time, wheel, delta, in.vec2s()};
	}
	case ACT_PAD_PRESSED: {
		uint32_t time = in.u32();
		uint8_t joystick = in.u8();
		return ControllerButtonPressedEvent{time, joystick, in.u8()};
	}
	case ACT_PAD_RELEASED: {
		uint32_t time = in.u32();
		uint8_t joystick = in.u8();
		return ControllerButtonReleasedEvent{time, joystick, in.u8()};
	}
	case ACT_PAD_AXIS: {
		uint32_t time = in.u32();
		uint8_t joystick = in.u8();
		uint8_t axis = in.u8();
		return ControllerAxisMovedEvent{time, joystick, axis, in.f32()};
	}
	default:
		assert_not_reached_msg("Unknown replay action");
	}
}

}

bool isRawInputAction(const ReplayAction &action)
{
	return std::visit([](auto &&arg) {
		using T = std::decay_t<decltype(arg)>;

		return std::is_same_v<T, KeyPressedEvent> || std::is_same_v<T, KeyReleasedEvent> ||
			std::is_same_v<T, MouseButtonPressedEvent> || std::is_same_v<T, MouseButtonReleasedEvent> ||
			std::is_same_v<T, MouseWheelScrolledEvent> || std::is_same_v<T, ControllerButtonPressedEvent> ||
			std::is_same_v<T, ControllerButtonReleasedEvent> ||
			std::is_same_v<T, ControllerAxisMovedEvent>;
	}, action);
}

namespace {

//! Milliseconds of one tick at this game speed. 50 ticks per second at speed 1.
uint32_t estimatedTimestamp(uint32_t frame, float speed)
{
	if (speed <= 0)
		speed = 1;
	return static_cast<uint32_t>(static_cast<double>(frame) * 20.0 / static_cast<double>(speed));
}

constexpr uint8_t FRAME_HAS_CAMERA = 1 << 0;
constexpr uint8_t FRAME_HAS_MOUSE = 1 << 1;
constexpr uint8_t FRAME_HAS_INPUTS = 1 << 2;
constexpr uint8_t FRAME_EMPTY_INPUTS = 1 << 3;

bool keysEqual(const std::bitset<128> &left, const std::bitset<128> &right)
{
	for (size_t bit = 0; bit < 126; bit++)
		if (left[bit] != right[bit])
			return false;
	return true;
}

bool keysEmpty(const std::bitset<128> &keys)
{
	for (size_t bit = 0; bit < 126; bit++)
		if (keys[bit])
			return false;
	return true;
}

bool cameraEqual(const ReplayInput &left, const ReplayInput &right)
{
	return left.cameraPos == right.cameraPos && left.cameraSize == right.cameraSize;
}

bool hasCamera(const ReplayInput &input)
{
	return input.cameraPos.has_value() || input.cameraSize.has_value();
}

uint8_t inputFlags(const ReplayInput &current, const ReplayInput &previous)
{
	uint8_t flags = 0;

	if (hasCamera(current) && !cameraEqual(current, previous))
		flags |= FRAME_HAS_CAMERA;
	if (current.mouse != previous.mouse)
		flags |= FRAME_HAS_MOUSE;
	if (!keysEqual(current.keys, previous.keys)) {
		flags |= FRAME_HAS_INPUTS;
		if (keysEmpty(current.keys))
			flags |= FRAME_EMPTY_INPUTS;
	}
	return flags;
}

void writeCompressedInput(BinaryWriter &out, const ReplayInput &input, uint8_t flags)
{
	if (flags & FRAME_HAS_MOUSE) {
		out.u16(static_cast<uint16_t>(input.mouse.x));
		out.u16(static_cast<uint16_t>(input.mouse.y));
	}
	if ((flags & FRAME_HAS_INPUTS) && !(flags & FRAME_EMPTY_INPUTS)) {
		std::bitset<128> bits = input.keys;

		bits[126] = false;
		bits[127] = false;
		out.keys(bits);
	}
	if (flags & FRAME_HAS_CAMERA) {
		out.vec2s(input.cameraPos.value_or(Vector2u{}));
		out.vec2s(input.cameraSize.value_or(Vector2u{}));
	}
}

ReplayInput readCompressedInput(BinaryReader &in, const ReplayInput &previous, uint8_t flags)
{
	ReplayInput input = previous;

	if (flags & FRAME_HAS_MOUSE)
		input.mouse = {in.u16(), in.u16()};
	if (flags & FRAME_HAS_INPUTS) {
		if (flags & FRAME_EMPTY_INPUTS)
			input.keys.reset();
		else
			input.keys = in.keys();
	}
	if (flags & FRAME_HAS_CAMERA) {
		input.cameraPos = in.vec2s();
		input.cameraSize = in.vec2s();
	}
	return input;
}

void padReplay(ReplayData &data)
{
	if (data.timestamps.size() > data.frameCount)
		data.timestamps.resize(data.frameCount);
	while (data.timestamps.size() < data.frameCount)
		data.timestamps.push_back(estimatedTimestamp(static_cast<uint32_t>(data.timestamps.size() + 1), data.speed));

	if (data.inputs.empty())
		return;
	if (!data.players.empty())
		data.inputs.resize(data.players.size());
	for (auto &player : data.inputs) {
		ReplayInput last;

		if (!player.empty())
			last = player.back();
		if (player.size() > data.frameCount)
			player.resize(data.frameCount);
		while (player.size() < data.frameCount)
			player.push_back(last);
	}
}

std::string quoted(const std::string &value)
{
	return "\"" + value + "\"";
}

std::string vec2(Vector2u value)
{
	return "(" + std::to_string(value.x) + ", " + std::to_string(value.y) + ")";
}

std::string indices(const std::vector<unsigned> &values)
{
	std::string result = "[";

	for (size_t i = 0; i < values.size(); i++) {
		if (i)
			result += ", ";
		result += std::to_string(values[i]);
	}
	return result + "]";
}

std::string floatString(float value)
{
	std::ostringstream out;

	out << value;
	return out.str();
}

}

ReplayData ReplayData::load(const std::filesystem::path &path)
{
	std::ifstream stream{path, std::ios::binary};

	assert_msg(stream, "Could not open replay file \"" + path.string() + "\"");
	return load(stream);
}

ReplayData ReplayData::load(std::istream &stream)
{
	BinaryReader in{stream};
	ReplayData data;

	assert_msg(in.u32() == MAGIC, "Not a replay file");

	uint8_t version = in.u8();

	assert_msg(version >= VERSION_MIN && version <= VERSION, "Unsupported replay version");
	data.seed = in.u32();
	data.map = in.str();
	data.mapCrc = in.u32();
	data.speed = in.f32();
	data.flags = in.u8();

	uint8_t playerCount = in.u8();
	data.players.resize(playerCount);
	data.actions.resize(playerCount);
	for (auto &player : data.players) {
		player.name = in.str();
		player.faction = in.str();
		player.factionCrc = in.u32();
		player.spawn = in.vec2f();
		player.color.h = in.u16();
		player.color.s = in.u16();
		player.color.l = in.u16();
		player.team = in.u8();
	}
	data.frameCount = in.u32();

	bool hasInputs = data.flags & FLAG_INPUTS;
	std::vector<ReplayInput> previous(playerCount);

	if (hasInputs)
		data.inputs.resize(playerCount);
	for (uint32_t frame = 0; frame < data.frameCount; frame++) {
		std::vector<uint8_t> frameFlags(playerCount);

		if (version >= 2)
			data.timestamps.push_back(in.u32());
		else
			data.timestamps.push_back(estimatedTimestamp(frame + 1, data.speed));
		if (version >= 3 && hasInputs) {
			for (size_t player = 0; player < playerCount; player += 2) {
				uint8_t packed = in.u8();

				frameFlags[player] = packed & 0x0F;
				if (player + 1 < playerCount)
					frameFlags[player + 1] = packed >> 4;
			}
		}
		for (size_t player = 0; player < playerCount; player++) {
			if (hasInputs) {
				ReplayInput input = version >= 3
					? readCompressedInput(in, previous[player], frameFlags[player])
					: in.input();

				previous[player] = input;
				data.inputs[player].push_back(input);
			}

			uint8_t count = in.u8();
			for (uint8_t i = 0; i < count; i++)
				data.actions[player].push_back(RecordedAction{frame + 1, readReplayAction(in)});
		}
	}
	return data;
}

void ReplayData::save(const std::filesystem::path &path) const
{
	std::ofstream stream{path, std::ios::binary};

	assert_msg(stream, "Could not write replay file \"" + path.string() + "\"");
	this->save(stream);
}

void ReplayData::save(std::ostream &stream) const
{
	assert_exp(this->actions.size() == this->players.size());

	ReplayData padded = *this;

	padReplay(padded);

	BinaryWriter out{stream};
	std::vector<std::vector<std::vector<ReplayAction>>> frames(padded.frameCount, std::vector<std::vector<ReplayAction>>(padded.players.size()));
	bool hasInputs = !padded.inputs.empty();

	for (size_t player = 0; player < padded.actions.size(); player++) {
		for (const auto &recorded : padded.actions[player]) {
			assert_msg(recorded.frame >= 1 && recorded.frame <= padded.frameCount, "Replay action is outside the recorded frames");
			frames[recorded.frame - 1][player].push_back(recorded.action);
		}
	}

	uint8_t flags = static_cast<uint8_t>(padded.flags & ~FLAG_INPUTS);

	if (hasInputs)
		flags |= FLAG_INPUTS;

	out.u32(MAGIC);
	out.u8(VERSION);
	out.u32(padded.seed);
	out.str(padded.map);
	out.u32(padded.mapCrc);
	out.f32(padded.speed);
	out.u8(flags);
	out.u8(static_cast<uint8_t>(padded.players.size()));
	for (const auto &player : padded.players) {
		out.str(player.name);
		out.str(player.faction);
		out.u32(player.factionCrc);
		out.vec2f(player.spawn);
		out.u16(player.color.h);
		out.u16(player.color.s);
		out.u16(player.color.l);
		out.u8(player.team);
	}
	out.u32(padded.frameCount);

	std::vector<ReplayInput> previous(padded.players.size());

	for (uint32_t frame = 0; frame < padded.frameCount; frame++) {
		std::vector<uint8_t> frameFlags(padded.players.size());

		out.u32(padded.timestamps[frame]);
		if (hasInputs) {
			for (size_t player = 0; player < padded.players.size(); player++)
				frameFlags[player] = inputFlags(padded.inputs[player][frame], previous[player]);
			for (size_t player = 0; player < padded.players.size(); player += 2) {
				uint8_t packed = frameFlags[player];

				if (player + 1 < padded.players.size())
					packed |= static_cast<uint8_t>(frameFlags[player + 1] << 4);
				out.u8(packed);
			}
		}
		for (size_t player = 0; player < padded.players.size(); player++) {
			const auto &playerFrame = frames[frame][player];

			if (hasInputs) {
				writeCompressedInput(out, padded.inputs[player][frame], frameFlags[player]);
				previous[player] = padded.inputs[player][frame];
			}
			assert_msg(playerFrame.size() <= 255, "Too many actions in one replay frame");
			out.u8(static_cast<uint8_t>(playerFrame.size()));
			for (const auto &action : playerFrame)
				writeReplayAction(out, action);
		}
	}
}

GameStartParams ReplayData::toGameStartParams() const
{
	GameStartParams params;

	params.seed = this->seed;
	params.map = this->map;
	params.settings.speed = this->speed;
	params.settings.shortGame = this->flags & FLAG_SHORT_GAME;
	params.settings.randomSpawn = this->flags & FLAG_RANDOM_SPAWN;
	for (size_t i = 0; i < this->players.size(); i++) {
		const auto &player = this->players[i];

		params.players.push_back(PlayerParams{
			player.faction,
			player.spawn,
			player.color,
			static_cast<char>(player.team),
			i == 0
		});
	}
	return params;
}

ReplayData ReplayData::fromGame(
	const GameStartParams &params,
	uint32_t mapCrc,
	const std::vector<uint32_t> &factionCrcs,
	uint32_t frameCount,
	std::vector<std::vector<RecordedAction>> actions,
	std::vector<std::vector<ReplayInput>> inputs,
	std::vector<uint32_t> timestamps
)
{
	PROFILE_SCOPE("Save replay");
	assert_exp(factionCrcs.size() == params.players.size());
	assert_exp(actions.size() == params.players.size());
	assert_exp(inputs.empty() || inputs.size() == params.players.size());

	ReplayData data;

	data.seed = params.seed;
	data.map = params.map;
	data.mapCrc = mapCrc;
	data.speed = params.settings.speed;
	data.flags = 0;
	if (params.settings.shortGame)
		data.flags |= FLAG_SHORT_GAME;
	if (params.settings.randomSpawn)
		data.flags |= FLAG_RANDOM_SPAWN;
	data.frameCount = frameCount;
	data.actions = std::move(actions);
	data.inputs = std::move(inputs);
	data.timestamps = std::move(timestamps);
	for (size_t i = 0; i < params.players.size(); i++) {
		const auto &player = params.players[i];

		data.players.push_back(ReplayPlayerInfo{
			"Player " + std::to_string(i + 1),
			player.faction,
			factionCrcs[i],
			player.spawnPoint,
			player.color,
			static_cast<uint8_t>(player.team)
		});
	}
	// Padding matches inputs to the player count, so the players have to exist first.
	padReplay(data);
	return data;
}

void ReplayData::writeAction(std::vector<uint8_t> &out, const ReplayAction &action)
{
	std::ostringstream stream{std::ios::out | std::ios::binary};
	BinaryWriter writer{stream};

	::writeReplayAction(writer, action);

	std::string bytes = stream.str();

	out.insert(out.end(), bytes.begin(), bytes.end());
}

ReplayAction ReplayData::readAction(const uint8_t *data, size_t size, size_t &consumed)
{
	std::istringstream stream{std::string(reinterpret_cast<const char *>(data), size), std::ios::in | std::ios::binary};
	BinaryReader reader{stream};
	ReplayAction action = ::readReplayAction(reader);
	auto pos = stream.tellg();

	assert_msg(pos >= 0, "Truncated replay action");
	consumed = static_cast<size_t>(pos);
	return action;
}

std::vector<uint8_t> ReplayData::encodeTickActions(const std::vector<ReplayAction> &actions)
{
	assert_exp(actions.size() <= 255);

	std::ostringstream stream{std::ios::out | std::ios::binary};
	BinaryWriter writer{stream};

	writer.u8(static_cast<uint8_t>(actions.size()));
	for (const ReplayAction &action : actions)
		::writeReplayAction(writer, action);

	std::string bytes = stream.str();

	return {bytes.begin(), bytes.end()};
}

std::vector<uint8_t> ReplayData::encodeTickInput(const TickInput &tick)
{
	assert_exp(tick.actions.size() <= 255);

	std::ostringstream stream{std::ios::out | std::ios::binary};
	BinaryWriter writer{stream};

	writer.input(tick.input);
	writer.u8(static_cast<uint8_t>(tick.actions.size()));
	for (const ReplayAction &action : tick.actions)
		::writeReplayAction(writer, action);

	std::string bytes = stream.str();

	return {bytes.begin(), bytes.end()};
}

TickInput ReplayData::decodeTickInput(const uint8_t *data, size_t size)
{
	std::istringstream stream{std::string(reinterpret_cast<const char *>(data), size), std::ios::in | std::ios::binary};
	BinaryReader reader{stream};
	TickInput tick;

	tick.input = reader.input();

	uint8_t count = reader.u8();

	tick.actions.reserve(count);
	for (uint8_t i = 0; i < count; i++)
		tick.actions.push_back(::readReplayAction(reader));
	stream.peek();
	assert_msg(stream.eof(), "Tick input blob has trailing bytes");
	return tick;
}

void ReplayData::writeInput(std::vector<uint8_t> &out, const ReplayInput &input)
{
	std::ostringstream stream{std::ios::out | std::ios::binary};
	BinaryWriter writer{stream};

	writer.input(input);

	std::string bytes = stream.str();

	out.insert(out.end(), bytes.begin(), bytes.end());
}

std::vector<ReplayAction> ReplayData::decodeTickActions(const uint8_t *data, size_t size)
{
	std::istringstream stream{std::string(reinterpret_cast<const char *>(data), size), std::ios::in | std::ios::binary};
	BinaryReader reader{stream};
	uint8_t count = reader.u8();
	std::vector<ReplayAction> actions;

	actions.reserve(count);
	for (uint8_t i = 0; i < count; i++)
		actions.push_back(::readReplayAction(reader));
	stream.peek();
	assert_msg(stream.eof(), "Tick action blob has trailing bytes");
	return actions;
}

void ReplayData::encodeAction(std::vector<uint8_t> &out, const RecordedAction &action)
{
	std::ostringstream stream{std::ios::out | std::ios::binary};
	BinaryWriter writer{stream};

	writer.varint(action.frame);
	writeReplayAction(writer, action.action);

	std::string bytes = stream.str();
	out.insert(out.end(), bytes.begin(), bytes.end());
}

std::vector<RecordedAction> ReplayData::decodeActions(const uint8_t *data, size_t size)
{
	struct Buffer : std::streambuf {
		explicit Buffer(const uint8_t *bytes, size_t length)
		{
			auto *start = reinterpret_cast<char *>(const_cast<uint8_t *>(bytes));

			this->setg(start, start, start + length);
		}
	};

	if (!data || size == 0)
		return {};

	Buffer buffer{data, size};
	std::istream stream{&buffer};
	BinaryReader in{stream};
	std::vector<RecordedAction> actions;

	while (stream.peek() != EOF) {
		try {
			uint64_t frame = in.varint();

			if (frame == 0 || frame > UINT32_MAX)
				break;
			actions.push_back(RecordedAction{static_cast<uint32_t>(frame), readReplayAction(in)});
		} catch (const std::runtime_error &) {
			break;
		}
	}
	return actions;
}

bool ReplayData::saveRecovered(
	const uint8_t *header,
	size_t headerSize,
	uint32_t tick,
	const std::vector<std::vector<uint8_t>> &encodedPlayers,
	const std::filesystem::path &path
)
{
	struct Buffer : std::streambuf {
		explicit Buffer(const uint8_t *bytes, size_t length)
		{
			auto *start = reinterpret_cast<char *>(const_cast<uint8_t *>(bytes));

			this->setg(start, start, start + length);
		}
	};

	if (!header || headerSize == 0)
		return false;
	try {
		Buffer buffer{header, headerSize};
		std::istream stream{&buffer};
		ReplayData data = load(stream);

		if (encodedPlayers.size() != data.players.size())
			return false;
		data.actions.clear();
		data.actions.reserve(encodedPlayers.size());

		uint32_t frameCount = tick;

		for (const auto &encoded : encodedPlayers) {
			auto actions = decodeActions(encoded.data(), encoded.size());

			for (const auto &action : actions)
				if (action.frame > frameCount)
					frameCount = action.frame;
			data.actions.push_back(std::move(actions));
		}
		// An action can be journaled a moment before tick is published. Keep the file consistent.
		data.frameCount = frameCount;
		data.save(path);
		return true;
	} catch (const std::exception &) {
		return false;
	}
}

std::string ReplayData::tickActionToString(const ReplayAction &action)
{
	return std::visit([](auto &&arg) -> std::string {
		using T = std::decay_t<decltype(arg)>;
		if constexpr (std::is_same_v<T, UI::StartBuildEvent>)
			return "StartBuildEvent(id=" + quoted(arg.id) + ", queue=" + quoted(arg.queue) + ")";
		else if constexpr (std::is_same_v<T, UI::PlaceBuildEvent>)
			return "PlaceBuildEvent(id=" + quoted(arg.id) + ", queue=" + quoted(arg.queue) + ", position=" + vec2(arg.position) + ")";
		else if constexpr (std::is_same_v<T, UI::CancelBuildEvent>)
			return "CancelBuildEvent(id=" + quoted(arg.id) + ", queue=" + quoted(arg.queue) + ")";
		else if constexpr (std::is_same_v<T, UI::DeployUnitEvent>)
			return "DeployUnitEvent(index=" + std::to_string(arg.index) + ")";
		else if constexpr (std::is_same_v<T, UI::MoveUnitEvent>)
			return "MoveUnitEvent(indices=" + indices(arg.indices) + ", position=" + vec2(arg.position) + ")";
		else if constexpr (std::is_same_v<T, UI::HarvestUnitEvent>)
			return "HarvestUnitEvent(indices=" + indices(arg.indices) + ", position=" + vec2(arg.position) + ")";
		else if constexpr (std::is_same_v<T, UI::DumpUnitEvent>)
			return "DumpUnitEvent(indices=" + indices(arg.indices) + ", hole=" + std::to_string(arg.hole) + ")";
		else if constexpr (std::is_same_v<T, UI::SetPrimaryEvent>)
			return "SetPrimaryEvent(index=" + std::to_string(arg.index) + ")";
		else if constexpr (std::is_same_v<T, UI::RepairEvent>)
			return "RepairEvent(index=" + std::to_string(arg.index) + ")";
		else if constexpr (std::is_same_v<T, UI::SellEvent>)
			return "SellEvent(index=" + std::to_string(arg.index) + ")";
		else if constexpr (std::is_same_v<T, UI::AttackUnitEvent>)
			return "AttackUnitEvent(indices=" + indices(arg.indices) + ", target=" + std::to_string(arg.target) + ")";
		else if constexpr (std::is_same_v<T, UI::StopEvent>)
			return "StopEvent(indices=" + indices(arg.indices) + ")";
		else if constexpr (std::is_same_v<T, UI::OpenQueueEvent>)
			return "OpenQueueEvent(queue=" + quoted(arg.queue) + ")";
		else if constexpr (std::is_same_v<T, UI::CloseQueueEvent>)
			return "CloseQueueEvent(queue=" + quoted(arg.queue) + ")";
		else if constexpr (std::is_same_v<T, UI::SurrenderEvent>)
			return "SurrenderEvent(left=" + std::string(arg.left ? "true" : "false") + ")";
		else if constexpr (std::is_same_v<T, UI::ScatterEvent>)
			return "ScatterEvent(indices=" + indices(arg.indices) + ")";
		else if constexpr (std::is_same_v<T, ScreenSizeChanged>)
			return "ScreenSizeChanged(size=" + vec2(arg.size) + ")";
		else if constexpr (std::is_same_v<T, SettingsChanged>)
			return "SettingsChanged(scale=" + floatString(arg.scale) + ")";
		else if constexpr (std::is_same_v<T, UIChanged>)
			return "UIChanged(index=" + std::to_string(arg.index) + ")";
		else if constexpr (std::is_same_v<T, KeyPressedEvent>)
			return "KeyPressedEvent(time=" + std::to_string(arg.time) + ", key=" + std::to_string(arg.key) + ")";
		else if constexpr (std::is_same_v<T, KeyReleasedEvent>)
			return "KeyReleasedEvent(time=" + std::to_string(arg.time) + ", key=" + std::to_string(arg.key) + ")";
		else if constexpr (std::is_same_v<T, MouseButtonPressedEvent>)
			return "MouseButtonPressedEvent(time=" + std::to_string(arg.time) + ", button=" + std::to_string(arg.button) + ", pos=" + vec2(arg.pos) + ")";
		else if constexpr (std::is_same_v<T, MouseButtonReleasedEvent>)
			return "MouseButtonReleasedEvent(time=" + std::to_string(arg.time) + ", button=" + std::to_string(arg.button) + ", pos=" + vec2(arg.pos) + ")";
		else if constexpr (std::is_same_v<T, MouseWheelScrolledEvent>)
			return "MouseWheelScrolledEvent(time=" + std::to_string(arg.time) + ", wheel=" + std::to_string(arg.wheel) + ", delta=" + floatString(arg.delta) + ", pos=" + vec2(arg.pos) + ")";
		else if constexpr (std::is_same_v<T, ControllerButtonPressedEvent>)
			return "ControllerButtonPressedEvent(time=" + std::to_string(arg.time) + ", joystick=" + std::to_string(arg.joystick) + ", button=" + std::to_string(arg.button) + ")";
		else if constexpr (std::is_same_v<T, ControllerButtonReleasedEvent>)
			return "ControllerButtonReleasedEvent(time=" + std::to_string(arg.time) + ", joystick=" + std::to_string(arg.joystick) + ", button=" + std::to_string(arg.button) + ")";
		else if constexpr (std::is_same_v<T, ControllerAxisMovedEvent>)
			return "ControllerAxisMovedEvent(time=" + std::to_string(arg.time) + ", joystick=" + std::to_string(arg.joystick) + ", axis=" + std::to_string(arg.axis) + ", position=" + floatString(arg.position) + ")";
		else
			static_assert(false, "Unhandled replay action");
	}, action);
}

CrashReplayAnchor crashReplayAnchor;
CrashStateAnchor crashStateAnchor;

void CrashReplayAnchor::captureCrashTick() noexcept
{
	if (this->magic != MAGIC || !this->liveTick)
		return;

	std::atomic_thread_fence(std::memory_order_acquire);

	uint64_t live = *this->liveTick;

	if (live > UINT32_MAX)
		live = UINT32_MAX;
	this->crashTick = static_cast<uint32_t>(live);
	std::atomic_signal_fence(std::memory_order_release);
	this->crashed = 1;
}

CrashJournal::~CrashJournal()
{
	delete[] this->_data;
}

void CrashJournal::append(const uint8_t *bytes, size_t count)
{
	if (count == 0)
		return;
	if (this->_size + count <= this->_capacity) {
		std::memcpy(this->_data + this->_size, bytes, count);
		std::atomic_signal_fence(std::memory_order_release);
		this->_size += count;
		if (this->_stream)
			this->_stream->size = this->_size;
		std::atomic_signal_fence(std::memory_order_release);
		return;
	}

	size_t capacity = this->_capacity == 0 ? 256 : this->_capacity;

	while (capacity < this->_size + count) {
		if (capacity > SIZE_MAX / 2) {
			capacity = this->_size + count;
			break;
		}
		capacity *= 2;
	}

	auto *next = new uint8_t[capacity];

	if (this->_size)
		std::memcpy(next, this->_data, this->_size);
	std::memcpy(next + this->_size, bytes, count);

	uint8_t *previous = this->_data;
	size_t newSize = this->_size + count;

	// Pointer first, then the length. A reader in between sees the new buffer at the old length.
	std::atomic_signal_fence(std::memory_order_release);
	this->_data = next;
	this->_capacity = capacity;
	if (this->_stream)
		this->_stream->data = next;
	std::atomic_signal_fence(std::memory_order_release);
	this->_size = newSize;
	if (this->_stream)
		this->_stream->size = newSize;
	std::atomic_signal_fence(std::memory_order_release);
	delete[] previous;
}

void CrashJournal::bind(CrashReplayStream *stream)
{
	this->_stream = stream;
	if (!stream)
		return;
	stream->data = this->_data;
	std::atomic_signal_fence(std::memory_order_release);
	stream->size = this->_size;
	std::atomic_signal_fence(std::memory_order_release);
}

const uint8_t *CrashJournal::data() const
{
	return this->_data;
}

size_t CrashJournal::size() const
{
	return this->_size;
}
