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

	PacketGameReady::PacketGameReady(uint8_t seenYours) :
		opcode(OPCODE_GAME_READY),
		seenYours(seenYours)
	{
	}

	std::string PacketGameReady::toString() const
	{
		return std::string("GAME_READY seen=") + (this->seenYours ? "1" : "0");
	}

	PacketDelay::PacketDelay(uint32_t worstRttMs, uint32_t changeTick, uint32_t nextDelay) :
		opcode(OPCODE_DELAY),
		worstRttMs(worstRttMs),
		changeTick(changeTick),
		nextDelay(nextDelay)
	{
	}

	std::string PacketDelay::toString() const
	{
		std::string text = "DELAY rtt=" + std::to_string(this->worstRttMs) + "ms";

		if (this->changeTick != 0)
			text += " change=" + std::to_string(this->nextDelay) + "@" + std::to_string(this->changeTick);
		return text;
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

	PacketSyncTest::PacketSyncTest(const SyncSlot *slots, uint8_t count) :
		opcode(OPCODE_SYNC_TEST),
		count(count)
	{
		memset(this->slots, 0, sizeof(this->slots));
		if (this->count > 3)
			this->count = 3;
		if (this->count && slots)
			memcpy(this->slots, slots, static_cast<size_t>(this->count) * sizeof(SyncSlot));
	}

	std::string PacketSyncTest::toString() const
	{
		if (this->count == 0)
			return "SYNC_TEST empty";
		return "SYNC_TEST tick=" + std::to_string(this->slots[0].tick) + " checksum=" + std::to_string(this->slots[0].checksum) + " count=" + std::to_string(this->count);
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

	PacketGameQuitAck::PacketGameQuitAck() :
		opcode(OPCODE_GAME_QUIT_ACK)
	{
	}

	std::string PacketGameQuitAck::toString() const
	{
		return "GAME_QUIT_ACK";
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

	std::string PacketReplayRequest::toString() const
	{
		return "REPLAY_REQUEST game=" + std::to_string(this->gameId) + " from=" + std::to_string(this->firstTick) +
			" state=" + std::to_string(this->allowState);
	}

	std::string PacketReplay::toString() const
	{
		return "REPLAY game=" + std::to_string(this->gameId) + " from=" + std::to_string(this->firstTick) +
			" ticks=" + std::to_string(this->tickCount) + " done=" + std::to_string(this->done);
	}

	std::string PacketReplayState::toString() const
	{
		return "REPLAY_STATE game=" + std::to_string(this->gameId) + " tick=" + std::to_string(this->tick) +
			" offset=" + std::to_string(this->offset) + "/" + std::to_string(this->totalSize);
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
		case OPCODE_GAME_QUIT_ACK:
			return this->quitAck.toString();
		case OPCODE_TIME_SYNC:
			return this->timeSync.toString();
		case OPCODE_REPLAY_REQUEST:
			return this->replayRequest.toString();
		case OPCODE_REPLAY:
			return this->replay.toString();
		case OPCODE_REPLAY_STATE:
			return this->replayState.toString();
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

	static bool replayValid(const PacketReplay &packet, size_t size)
	{
		if (size < sizeof(PacketReplay))
			return false;

		size_t offset = sizeof(PacketReplay) + static_cast<size_t>(packet.checksumCount) * sizeof(SyncSlot);

		if (offset > size)
			return false;
		for (uint16_t tick = 0; tick < packet.tickCount; tick++) {
			for (uint8_t player = 0; player < packet.playerCount; player++) {
				if (offset + 2 > size)
					return false;

				uint16_t blob = readU16(reinterpret_cast<const char *>(&packet) + offset);

				offset += 2;
				if (offset + blob > size)
					return false;
				offset += blob;
			}
		}
		return offset == size;
	}

	static bool replayStateValid(const PacketReplayState &packet, size_t size)
	{
		if (size < sizeof(PacketReplayState))
			return false;

		size_t bytes = size - sizeof(PacketReplayState);

		if (bytes > packet.totalSize || packet.offset > packet.totalSize)
			return false;
		return packet.offset + bytes <= packet.totalSize;
	}

	bool hasValidSize(const Packet &packet, size_t size)
	{
		if (size < sizeof(Opcode))
			return false;
		switch (+packet.opcode) {
		case ProtoCommon::OPCODE_HELLO:
			return size == sizeof(ProtoCommon::PacketHello);
		case ProtoCommon::OPCODE_OLLEH:
			return size == sizeof(ProtoCommon::PacketOlleh);
		case ProtoCommon::OPCODE_PING:
			return size == sizeof(ProtoCommon::PacketPing);
		case ProtoCommon::OPCODE_PONG:
			return size == sizeof(ProtoCommon::PacketPong);
		case ProtoCommon::OPCODE_ERROR:
			return size == sizeof(ProtoCommon::PacketError);
		case ProtoCommon::OPCODE_QUIT:
			return size == sizeof(ProtoCommon::PacketQuit);
		case OPCODE_GAME_READY:
			return size == sizeof(PacketGameReady);
		case OPCODE_DELAY:
			return size == sizeof(PacketDelay);
		case OPCODE_INPUT:
			return inputValid(packet.input, size);
		case OPCODE_SYNC_TEST:
			return size == sizeof(PacketSyncTest) && packet.sync.count >= 1 && packet.sync.count <= 3;
		case OPCODE_DESYNC_DETECTED:
			return size == sizeof(PacketDesyncDetected);
		case OPCODE_GAME_QUIT:
			return size == sizeof(PacketGameQuit);
		case OPCODE_GAME_QUIT_ACK:
			return size == sizeof(PacketGameQuitAck);
		case OPCODE_TIME_SYNC:
			return size == sizeof(PacketTimeSync);
		case OPCODE_REPLAY_REQUEST:
			return size == sizeof(PacketReplayRequest);
		case OPCODE_REPLAY:
			return replayValid(packet.replay, size);
		case OPCODE_REPLAY_STATE:
			return replayStateValid(packet.replayState, size);
		default:
			return false;
		}
	}
}
