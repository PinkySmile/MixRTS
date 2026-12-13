//
// Created by PinkySmile on 11/12/2026.
//

#ifndef MIXRTS_UDPFRAME_HPP
#define MIXRTS_UDPFRAME_HPP


#include <SFML/Network/IpAddress.hpp>
#include <SFML/System/Clock.hpp>
#include <SFML/System/Time.hpp>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <vector>
#include "Resources/MSVCMacros.hpp"

namespace Netplay {
	//! Bytes of game payload in one DATA fragment. The frame header sits on top of this.
	constexpr size_t UDP_PAYLOAD = 512 * 1024;

	enum class UdpKind : uint8_t {
		ServerHello = 1,
		ServerOlleh,
		Relay,
		Probe,
		ProbeAck,
		Data
	};

	struct UdpView {
		bool ok = false;
		UdpKind kind = UdpKind::Data;
		uint32_t magic = 0;
		uint8_t player = 0;
		const char *inner = nullptr;
		size_t innerSize = 0;
		uint32_t seq = 0;
		uint8_t path = 0;
		uint16_t msgId = 0;
		uint8_t index = 0;
		uint8_t count = 0;
		const char *bytes = nullptr;
		size_t byteCount = 0;
	};

	MYDLL_API std::vector<char> udpServerHello(uint32_t magic);
	MYDLL_API std::vector<char> udpServerOlleh(uint32_t magic);
	//! `inner` is itself a frame (probe or data) carried to another player.
	MYDLL_API std::vector<char> udpRelay(uint32_t magic, uint8_t player, const void *inner, size_t size);
	MYDLL_API std::vector<char> udpProbe(uint32_t magic, uint32_t seq, uint8_t path, bool ack);
	MYDLL_API UdpView udpParse(const char *data, size_t size);

	//! Splits a payload into DATA frames and puts the fragments back together.
	//! An unfinished message is dropped once it is older than the age passed to `expire`.
	class MYDLL_API UdpReassembler {
	public:
		std::vector<std::vector<char>> encode(uint32_t magic, const void *data, size_t size);
		void push(const UdpView &frame);
		void expire(sf::Time maxAge);
		[[nodiscard]] const std::vector<char> *front() const;
		bool take(std::vector<char> &out);

	private:
		struct Partial {
			uint8_t count = 0;
			std::vector<std::vector<char>> parts;
			std::vector<char> got;
			sf::Clock clock;
		};

		uint16_t _next = 1;
		std::map<uint16_t, Partial> _partial;
		std::deque<std::vector<char>> _ready;
	};
}


#endif //MIXRTS_UDPFRAME_HPP
