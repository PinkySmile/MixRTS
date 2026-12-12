//
// Created by PinkySmile on 11/12/2026.
//

#include <cstring>
#include "UdpFrame.hpp"
#include "Resources/Assert.hpp"

namespace Netplay {
	static void writeU32(std::vector<char> &out, uint32_t value)
	{
		out.push_back(static_cast<char>(value));
		out.push_back(static_cast<char>(value >> 8));
		out.push_back(static_cast<char>(value >> 16));
		out.push_back(static_cast<char>(value >> 24));
	}

	static uint32_t readU32(const unsigned char *data)
	{
		return static_cast<uint32_t>(data[0]) |
			(static_cast<uint32_t>(data[1]) << 8) |
			(static_cast<uint32_t>(data[2]) << 16) |
			(static_cast<uint32_t>(data[3]) << 24);
	}

	static uint16_t readU16(const unsigned char *data)
	{
		return static_cast<uint16_t>(data[0] | (data[1] << 8));
	}

	static std::vector<char> header(UdpKind kind, uint32_t magic)
	{
		std::vector<char> out;

		out.push_back(static_cast<char>(kind));
		writeU32(out, magic);
		return out;
	}

	std::vector<char> udpServerHello(uint32_t magic)
	{
		return header(UdpKind::ServerHello, magic);
	}

	std::vector<char> udpServerOlleh(uint32_t magic)
	{
		return header(UdpKind::ServerOlleh, magic);
	}

	std::vector<char> udpRelay(uint32_t magic, uint8_t player, const void *inner, size_t size)
	{
		std::vector<char> out = header(UdpKind::Relay, magic);

		out.push_back(static_cast<char>(player));
		if (size) {
			assert_exp(inner);
			out.insert(out.end(), static_cast<const char *>(inner), static_cast<const char *>(inner) + size);
		}
		return out;
	}

	std::vector<char> udpProbe(uint32_t magic, uint32_t seq, uint8_t path, bool ack)
	{
		std::vector<char> out = header(ack ? UdpKind::ProbeAck : UdpKind::Probe, magic);

		writeU32(out, seq);
		out.push_back(static_cast<char>(path));
		return out;
	}

	UdpView udpParse(const char *data, size_t size)
	{
		UdpView view;

		if (!data || size < 5)
			return view;

		auto *bytes = reinterpret_cast<const unsigned char *>(data);
		auto kind = static_cast<UdpKind>(bytes[0]);

		view.kind = kind;
		view.magic = readU32(bytes + 1);
		switch (kind) {
		case UdpKind::ServerHello:
		case UdpKind::ServerOlleh:
			view.ok = size == 5;
			return view;
		case UdpKind::Relay:
			if (size < 6)
				return view;
			view.player = bytes[5];
			view.inner = data + 6;
			view.innerSize = size - 6;
			view.ok = true;
			return view;
		case UdpKind::Probe:
		case UdpKind::ProbeAck:
			if (size != 10)
				return view;
			view.seq = readU32(bytes + 5);
			view.path = bytes[9];
			view.ok = true;
			return view;
		case UdpKind::Data:
			if (size < 9)
				return view;
			view.msgId = readU16(bytes + 5);
			view.index = bytes[7];
			view.count = bytes[8];
			view.bytes = data + 9;
			view.byteCount = size - 9;
			view.ok = view.count > 0 && view.index < view.count;
			return view;
		}
		return view;
	}

	std::vector<std::vector<char>> UdpReassembler::encode(uint32_t magic, const void *data, size_t size)
	{
		assert_exp(data || size == 0);

		size_t chunks = size == 0 ? 1 : (size + UDP_PAYLOAD - 1) / UDP_PAYLOAD;

		assert_msg(chunks <= 255, "Packet needs more than 255 UDP fragments");

		auto *bytes = static_cast<const char *>(data);
		uint16_t id = this->_next++;
		std::vector<std::vector<char>> frames;

		if (this->_next == 0)
			this->_next = 1;
		frames.reserve(chunks);
		for (size_t i = 0; i < chunks; i++) {
			size_t offset = i * UDP_PAYLOAD;
			size_t take = size - offset;

			if (take > UDP_PAYLOAD)
				take = UDP_PAYLOAD;

			std::vector<char> frame = header(UdpKind::Data, magic);

			frame.push_back(static_cast<char>(id));
			frame.push_back(static_cast<char>(id >> 8));
			frame.push_back(static_cast<char>(i));
			frame.push_back(static_cast<char>(chunks));
			if (take)
				frame.insert(frame.end(), bytes + offset, bytes + offset + take);
			frames.push_back(std::move(frame));
		}
		return frames;
	}

	void UdpReassembler::push(const UdpView &frame)
	{
		if (!frame.ok || frame.kind != UdpKind::Data || frame.index >= frame.count)
			return;

		Partial &partial = this->_partial[frame.msgId];

		if (partial.count == 0) {
			partial.count = frame.count;
			partial.parts.resize(frame.count);
			partial.got.assign(frame.count, 0);
			partial.clock.restart();
		}
		if (partial.count != frame.count || partial.got[frame.index])
			return;
		partial.parts[frame.index].assign(frame.bytes, frame.bytes + frame.byteCount);
		partial.got[frame.index] = 1;
		for (char have : partial.got)
			if (!have)
				return;

		std::vector<char> message;

		for (const std::vector<char> &part : partial.parts)
			message.insert(message.end(), part.begin(), part.end());
		this->_partial.erase(frame.msgId);
		this->_ready.push_back(std::move(message));
	}

	void UdpReassembler::expire(sf::Time maxAge)
	{
		for (auto it = this->_partial.begin(); it != this->_partial.end(); ) {
			if (it->second.clock.getElapsedTime() >= maxAge)
				it = this->_partial.erase(it);
			else
				++it;
		}
	}

	const std::vector<char> *UdpReassembler::front() const
	{
		if (this->_ready.empty())
			return nullptr;
		return &this->_ready.front();
	}

	bool UdpReassembler::take(std::vector<char> &out)
	{
		if (this->_ready.empty())
			return false;
		out = std::move(this->_ready.front());
		this->_ready.pop_front();
		return true;
	}
}
