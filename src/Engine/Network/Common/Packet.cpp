//
// Created by PinkySmile on 17/08/2022.
//

#include <memory>
#include <string>
#include <cstring>
#include <vector>
#include <zlib.h>
#include "Resources/Game.hpp"
#include "Packet.hpp"
#include "Utils.hpp"

#pragma GCC diagnostic ignored "-Wsizeof-pointer-memaccess"

namespace ProtoCommon
{
	unsigned PacketHello::computeMagic(const char *version)
	{
		unsigned magic = magicStart;

		for (int i = 0; version[i]; i++) {
			magic <<= 1;
			magic += version[i];
		}
		return magic;
	}

	PacketHello::PacketHello(const char *version, const sf::IpAddress &targetIp, unsigned targetPort) :
		opcode(OPCODE_HELLO),
		magic(computeMagic(version)),
		targetPort(targetPort)
	{
		if (targetIp.isV4()) {
			unsigned ip = targetIp.toInteger();

			memset(&this->targetIp[0], 0x00, 10);
			memset(&this->targetIp[10], 0xFF, 2);
			this->targetIp[12] = ip << 24;
			this->targetIp[13] = ip << 16;
			this->targetIp[14] = ip << 8;
			this->targetIp[15] = ip << 0;
		} else
			memcpy(this->targetIp, targetIp.toBytes().data(), sizeof(this->targetIp));
	}

	unsigned int PacketHello::getMagic() const
	{
		return this->magic;
	}

	std::string PacketHello::toString() const
	{
		auto ptr = reinterpret_cast<const unsigned char *>(&this->targetIp);
		std::string res = "Packet HELLO: magic " + std::to_string(this->magic) + " targetIp ";

		if (memcmp(ptr, "\0\0\0\0\0\0\0\0\0\0\xFF\xFF", 12) == 0)
			res += std::to_string(ptr[12]) +
				"." + std::to_string(ptr[13]) +
				"." + std::to_string(ptr[14]) +
				"." + std::to_string(ptr[15]);
		else {
			char buffer[40];

			sprintf(
				buffer,
				"%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x",
				ptr[0], ptr[1], ptr[2],  ptr[3],  ptr[4],  ptr[5],  ptr[6],  ptr[7],
				ptr[8], ptr[9], ptr[10], ptr[11], ptr[12], ptr[13], ptr[14], ptr[15]
			);
			res += buffer;
		}
		return res + " targetPort " + std::to_string(this->targetPort);
	}

	PacketOlleh::PacketOlleh() :
		opcode(OPCODE_OLLEH)
	{
	}

	std::string PacketOlleh::toString() const
	{
		return "Packet OLLEH";
	}

	PacketPing::PacketPing(unsigned seqId) :
		opcode(OPCODE_PING),
		seqId(seqId)
	{
	}

	std::string PacketPing::toString() const
	{
		return "Packet PING: seqId " + std::to_string(this->seqId);
	}

	PacketPong::PacketPong(unsigned seqId) :
		opcode(OPCODE_PONG),
		seqId(seqId)
	{
	}

	std::string PacketPong::toString() const
	{
		return "Packet PONG: seqId " + std::to_string(this->seqId);
	}

	PacketError::PacketError(unsigned code, uint8_t offendingPacket, size_t offendingPacketSize) :
		opcode(OPCODE_ERROR),
		code(code),
		offendingPacket(offendingPacket),
		offendingPacketSize(offendingPacketSize)
	{}

	std::string PacketError::toString() const
	{
		return "Packet ERROR: code " + std::to_string(this->code) + " (" + (this->code < errorStrings.size() ? errorStrings[this->code] : "Unknown code") + "). "
		       "Faulting packet: " + std::to_string(this->offendingPacket) + " (" + std::to_string(this->offendingPacket) + ") of size " + std::to_string(this->offendingPacketSize) + " bytes.";
	}

	PacketQuit::PacketQuit() :
		opcode(OPCODE_QUIT)
	{
	}

	std::string PacketQuit::toString() const
	{
		return "Packet QUIT";
	}

	std::string Packet::toString() const
	{
		switch (this->opcode) {
		case OPCODE_HELLO:
			return this->hello.toString();
		case OPCODE_OLLEH:
			return this->olleh.toString();
		case OPCODE_PING:
			return this->ping.toString();
		case OPCODE_PONG:
			return this->pong.toString();
		case OPCODE_ERROR:
			return this->error.toString();
		case OPCODE_QUIT:
			return this->quit.toString();
		default:
			return "Packet UNKNOWN (Opcode " + std::to_string(this->opcode) + ")";
		}
	}
}
