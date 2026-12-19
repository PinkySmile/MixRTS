//
// Created by PinkySmile on 17/08/2022.
//

#ifndef MIXRTS_PACKET_COMMON_HPP
#define MIXRTS_PACKET_COMMON_HPP


#include <memory>
#include <string>
#include <array>
#include <cstdint>
#include <SFML/Network/IpAddress.hpp>

#ifdef ERROR_INVALID_DATA
#undef ERROR_INVALID_DATA
#endif

namespace ProtoCommon
{
	//TODO: Handle endianness properly
	constexpr unsigned magicStart = 0x85A235EB;

	enum Opcode : uint8_t {
		OPCODE_HELLO,
		OPCODE_OLLEH,
		OPCODE_PING,
		OPCODE_PONG,
		OPCODE_ERROR,
		OPCODE_QUIT,
		OPCODE_COUNT
	};

	enum Error : uint8_t {
		ERROR_NOT_IMPLEMENTED,
		ERROR_UNEXPECTED_OPCODE,
		ERROR_INVALID_OPCODE,
		ERROR_SIZE_MISMATCH,
		ERROR_VERSION_MISMATCH,
		ERROR_GAME_NOT_STARTED,
		ERROR_GAME_ALREADY_STARTED,
		ERROR_BLACKLISTED,
		ERROR_INVALID_DATA,
		ERROR_ASSETS_MISMATCH,
		ERROR_COUNT
	};

	constexpr std::array<const char *, ERROR_COUNT> errorStrings{
		"Not implemented",
		"Unexpected opcode",
		"Invalid opcode",
		"Size mismatch",
		"Version mismatch",
		"Game not started",
		"Game already started",
		"Blacklisted",
		"Invalid data",
		"Assets mismatch"
	};

#pragma pack(push, 1)
	struct PacketHello {
	private:
		Opcode opcode;
		uint32_t magic;

	public:
		char targetIp[16];
		uint32_t targetPort;

		static unsigned computeMagic(const char *version);

		PacketHello(const char *version, const sf::IpAddress &targetIp, unsigned targetPort);
		[[nodiscard]] unsigned int getMagic() const;
		[[nodiscard]] std::string toString() const;
	};

	struct PacketOlleh {
	private:
		Opcode opcode;

	public:
		PacketOlleh();
		[[nodiscard]] std::string toString() const;
	};

	struct PacketPing {
	private:
		Opcode opcode;

	public:
		uint32_t seqId;

		PacketPing(unsigned seqId);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketPong {
	private:
		Opcode opcode;

	public:
		uint32_t seqId;

		PacketPong(unsigned seqId);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketError {
	private:
		Opcode opcode;

	public:
		uint32_t code;
		uint8_t offendingPacket;
		uint64_t offendingPacketSize;

		PacketError(unsigned code, uint8_t offendingPacket, size_t offendingPacketSize);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketQuit {
	private:
		Opcode opcode;

	public:
		PacketQuit();
		[[nodiscard]] std::string toString() const;
	};

	union Packet {
		Opcode opcode;
		PacketHello hello;
		PacketOlleh olleh;
		PacketPing ping;
		PacketPong pong;
		PacketError error;
		PacketQuit quit;

		[[nodiscard]] std::string toString() const;
	};
#pragma pack(pop)
}


#endif //MIXRTS_PACKET_COMMON_HPP
