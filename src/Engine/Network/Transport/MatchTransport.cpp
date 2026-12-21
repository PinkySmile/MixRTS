//
// Created by PinkySmile on 21/12/2026.
//

#include <cstring>
#include <vector>
#include "MatchTransport.hpp"
#include "Network/Exceptions.hpp"

namespace Netplay
{
	static constexpr size_t MATCH_ID_SIZE = 4;

	static void writeMatchId(char *data, uint32_t matchId)
	{
		auto *bytes = reinterpret_cast<unsigned char *>(data);

		bytes[0] = static_cast<unsigned char>(matchId);
		bytes[1] = static_cast<unsigned char>(matchId >> 8);
		bytes[2] = static_cast<unsigned char>(matchId >> 16);
		bytes[3] = static_cast<unsigned char>(matchId >> 24);
	}

	static uint32_t readMatchId(const void *data)
	{
		auto *bytes = static_cast<const unsigned char *>(data);

		return static_cast<uint32_t>(bytes[0]) |
			(static_cast<uint32_t>(bytes[1]) << 8) |
			(static_cast<uint32_t>(bytes[2]) << 16) |
			(static_cast<uint32_t>(bytes[3]) << 24);
	}

	MatchTransport::MatchTransport(std::shared_ptr<ITransport> inner, uint32_t matchId) :
		_inner(std::move(inner)),
		_matchId(matchId)
	{
	}

	size_t MatchTransport::send(const void *packet, size_t size)
	{
		if (!this->_inner)
			throw NetworkException("Match transport has no inner transport");

		std::vector<char> framed(MATCH_ID_SIZE + size);

		writeMatchId(framed.data(), this->_matchId);
		if (size)
			std::memcpy(framed.data() + MATCH_ID_SIZE, packet, size);
		this->_inner->send(framed.data(), framed.size());
		return size;
	}

	size_t MatchTransport::receive(void *packet, size_t size)
	{
		if (!this->_inner)
			return 0;

		while (true) {
			size_t got = this->_inner->receive(packet, size);

			if (got == 0)
				return 0;
			if (got < MATCH_ID_SIZE || readMatchId(packet) != this->_matchId)
				continue;

			size_t payload = got - MATCH_ID_SIZE;

			if (payload)
				std::memmove(packet, static_cast<char *>(packet) + MATCH_ID_SIZE, payload);
			return payload;
		}
	}
}
