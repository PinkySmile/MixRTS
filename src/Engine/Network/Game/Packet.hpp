//
// Created by PinkySmile on 17/08/2022.
//

#ifndef MIXRTS_GAME_PACKET_HPP
#define MIXRTS_GAME_PACKET_HPP


#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "Network/Common/Packet.hpp"

namespace ProtoGame
{
	enum Opcode : uint8_t {
		OPCODE_GAME_READY = ProtoCommon::OPCODE_COUNT,
		OPCODE_DELAY,
		OPCODE_INPUT,
		OPCODE_SYNC_TEST,
		OPCODE_DESYNC_DETECTED,
		OPCODE_GAME_QUIT,
		OPCODE_TIME_SYNC,
		OPCODE_GAME_QUIT_ACK,
		OPCODE_REPLAY_REQUEST,
		OPCODE_REPLAY,
		OPCODE_REPLAY_STATE,
		OPCODE_COUNT
	};

#pragma pack(push, 1)
	struct PacketGameReady {
		Opcode opcode;
		uint8_t seenYours;

		explicit PacketGameReady(uint8_t seenYours = 0);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketDelay {
		Opcode opcode;
		uint32_t worstRttMs;
		//! Simulation tick where every peer applies `nextDelay`. 0 means no change is scheduled.
		uint32_t changeTick;
		uint32_t nextDelay;

		explicit PacketDelay(uint32_t worstRttMs, uint32_t changeTick = 0, uint32_t nextDelay = 0);
		[[nodiscard]] std::string toString() const;
	};

	//! ackTick is the last tick received from the destination. The payload is every tick the
	//! destination has not acknowledged, each one a uint16_t size followed by that many bytes.
	struct PacketGameInput {
		Opcode opcode;
		uint32_t ackTick;
		uint32_t firstTick;
		uint16_t tickCount;
		char data[];

		[[nodiscard]] std::string toString() const;
		static std::vector<char> create(uint32_t ackTick, uint32_t firstTick, const std::vector<std::vector<uint8_t>> &ticks);
	};

	struct SyncSlot {
		uint32_t tick;
		uint64_t checksum;
	};

	//! The last few checksums, so one lost packet is covered by the next one.
	struct PacketSyncTest {
		Opcode opcode;
		uint8_t count;
		SyncSlot slots[3];

		explicit PacketSyncTest(const SyncSlot *slots, uint8_t count);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketDesyncDetected {
		Opcode opcode;
		uint32_t tick;
		uint64_t computed;
		uint64_t received;

		PacketDesyncDetected(uint32_t tick, uint64_t computed, uint64_t received);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketGameQuit {
		Opcode opcode;
		uint32_t lastTick;

		explicit PacketGameQuit(uint32_t lastTick);
		[[nodiscard]] std::string toString() const;
	};

	//! One clock sample. Losing it is harmless: the next sample replaces it in the average.
	struct PacketGameQuitAck {
		Opcode opcode;

		PacketGameQuitAck();
		[[nodiscard]] std::string toString() const;
	};

	struct PacketTimeSync {
		Opcode opcode;
		uint32_t tick;
		int64_t diffUs;

		PacketTimeSync(uint32_t tick, int64_t diffUs);
		[[nodiscard]] std::string toString() const;
	};

	//! A spectator asks one player for confirmed ticks. `allowState` is 1 until the first reply.
	struct PacketReplayRequest {
		Opcode opcode;
		uint32_t gameId;
		uint32_t firstTick;
		uint8_t allowState;

		[[nodiscard]] std::string toString() const;
	};

	//! Uncompressed confirmed ticks. At most 500. Checksums follow the header for ticks where tick % 20 == 0,
	//! then each tick is one uint16_t size and one replay slot per player. `done` is 1 when this packet
	//! reaches the last tick of a finished match.
	struct PacketReplay {
		Opcode opcode;
		uint32_t gameId;
		uint32_t firstTick;
		uint16_t tickCount;
		uint8_t playerCount;
		uint8_t done;
		uint8_t checksumCount;

		[[nodiscard]] std::string toString() const;
	};

	//! One piece of a confirmed snapshot. Pieces are 60 KB so a large state stays under the lobby buffer.
	struct PacketReplayState {
		Opcode opcode;
		uint32_t gameId;
		uint32_t tick;
		uint64_t checksum;
		uint32_t totalSize;
		uint32_t offset;

		[[nodiscard]] std::string toString() const;
	};

	union Packet {
		Opcode opcode;
		ProtoCommon::Packet common;
		PacketGameReady ready;
		PacketDelay delay;
		PacketGameInput input;
		PacketSyncTest sync;
		PacketDesyncDetected desync;
		PacketGameQuit quit;
		PacketTimeSync timeSync;
		PacketGameQuitAck quitAck;
		PacketReplayRequest replayRequest;
		PacketReplay replay;
		PacketReplayState replayState;

		[[nodiscard]] std::string toString() const;
	};
#pragma pack(pop)

	//! True when `size` is exactly one packet of `packet.opcode`.
	//! The fixed header is checked before any tick count is read.
	[[nodiscard]] bool hasValidSize(const Packet &packet, size_t size);
}


#endif //MIXRTS_GAME_PACKET_HPP
