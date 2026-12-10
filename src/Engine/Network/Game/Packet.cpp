//
// Created by PinkySmile on 17/08/2022.
//

#include <cstring>
#include <stddef.h>
#include <stdexcept>
#include "Packet.hpp"

namespace ProtoGame
{
	static uint16_t readU16(const char *data)
	{
		auto bytes = reinterpret_cast<const unsigned char *>(data);

		return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
	}

	PacketGameReady::PacketGameReady() :
		opcode(OPCODE_GAME_READY)
	{
	}

	std::string PacketGameReady::toString() const
	{
		return "GAME_READY";
	}

	PacketDelay::PacketDelay(uint32_t worstRttMs) :
		opcode(OPCODE_DELAY),
		worstRttMs(worstRttMs)
	{
	}

	std::string PacketDelay::toString() const
	{
		return "DELAY rtt=" + std::to_string(this->worstRttMs) + "ms";
	}

	std::string PacketGameInput::toString() const
	{
		return "INPUT ack=" + std::to_string(this->ackTick) + " first=" + std::to_string(this->firstTick) + " count=" + std::to_string(this->tickCount);
	}

	std::vector<char> PacketGameInput::create(uint32_t ackTick, uint32_t firstTick, const std::vector<std::vector<uint8_t>> &ticks)
	{
		if (ticks.size() > UINT16_MAX)
			throw std::runtime_error("Too many ticks in one INPUT packet");

		size_t payload = 0;

		for (const std::vector<uint8_t> &tick : ticks) {
			if (tick.size() > UINT16_MAX)
				throw std::runtime_error("Tick blob does not fit in INPUT");
			payload += 2 + tick.size();
		}

		std::vector<char> buffer(offsetof(PacketGameInput, data) + payload);
		auto *packet = reinterpret_cast<PacketGameInput *>(buffer.data());

		packet->opcode = OPCODE_INPUT;
		packet->ackTick = ackTick;
		packet->firstTick = firstTick;
		packet->tickCount = static_cast<uint16_t>(ticks.size());

		char *cursor = packet->data;

		for (const std::vector<uint8_t> &tick : ticks) {
			uint16_t size = static_cast<uint16_t>(tick.size());

			cursor[0] = static_cast<char>(size);
			cursor[1] = static_cast<char>(size >> 8);
			if (!tick.empty())
				std::memcpy(cursor + 2, tick.data(), tick.size());
			cursor += 2 + tick.size();
		}
		return buffer;
	}

	PacketSyncTest::PacketSyncTest(uint32_t tick, uint64_t checksum) :
		opcode(OPCODE_SYNC_TEST),
		tick(tick),
		checksum(checksum)
	{
	}

	std::string PacketSyncTest::toString() const
	{
		return "SYNC_TEST tick=" + std::to_string(this->tick) + " checksum=" + std::to_string(this->checksum);
	}

	PacketDesyncDetected::PacketDesyncDetected(uint32_t tick, uint64_t computed, uint64_t received) :
		opcode(OPCODE_DESYNC_DETECTED),
		tick(tick),
		computed(computed),
		received(received)
	{
	}

	std::string PacketDesyncDetected::toString() const
	{
		return "DESYNC_DETECTED tick=" + std::to_string(this->tick) + " computed=" + std::to_string(this->computed) + " received=" + std::to_string(this->received);
	}

	PacketGameQuit::PacketGameQuit(uint32_t lastTick) :
		opcode(OPCODE_GAME_QUIT),
		lastTick(lastTick)
	{
	}

	std::string PacketGameQuit::toString() const
	{
		return "GAME_QUIT last=" + std::to_string(this->lastTick);
	}

	PacketTimeSync::PacketTimeSync(uint32_t tick, int64_t diffUs) :
		opcode(OPCODE_TIME_SYNC),
		tick(tick),
		diffUs(diffUs)
	{
	}

	std::string PacketTimeSync::toString() const
	{
		return "TIME_SYNC tick=" + std::to_string(this->tick) + " diffUs=" + std::to_string(this->diffUs);
	}

	std::string Packet::toString() const
	{
		switch (this->opcode) {
		case OPCODE_GAME_READY:
			return this->ready.toString();
		case OPCODE_DELAY:
			return this->delay.toString();
		case OPCODE_INPUT:
			return this->input.toString();
		case OPCODE_SYNC_TEST:
			return this->sync.toString();
		case OPCODE_DESYNC_DETECTED:
			return this->desync.toString();
		case OPCODE_GAME_QUIT:
			return this->quit.toString();
		case OPCODE_TIME_SYNC:
			return this->timeSync.toString();
		default:
			return "GAME opcode " + std::to_string(this->opcode);
		}
	}

	static bool inputValid(const PacketGameInput &packet, size_t size)
	{
		size_t header = offsetof(PacketGameInput, data);

		if (size < header)
			return false;

		size_t offset = header;

		for (uint16_t i = 0; i < packet.tickCount; i++) {
			if (offset + 2 > size)
				return false;

			uint16_t blob = readU16(reinterpret_cast<const char *>(&packet) + offset);

			offset += 2;
			if (offset + blob > size)
				return false;
			offset += blob;
		}
		return offset == size;
	}

	bool hasValidSize(const Packet &packet, size_t size)
	{
		switch (packet.opcode) {
		case OPCODE_GAME_READY:
			return size == sizeof(PacketGameReady);
		case OPCODE_DELAY:
			return size == sizeof(PacketDelay);
		case OPCODE_INPUT:
			return inputValid(packet.input, size);
		case OPCODE_SYNC_TEST:
			return size == sizeof(PacketSyncTest);
		case OPCODE_DESYNC_DETECTED:
			return size == sizeof(PacketDesyncDetected);
		case OPCODE_GAME_QUIT:
			return size == sizeof(PacketGameQuit);
		case OPCODE_TIME_SYNC:
			return size == sizeof(PacketTimeSync);
		default:
			return false;
		}
	}
}
