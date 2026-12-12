//
// Created by PinkySmile on 11/12/2026.
//

#include <cstring>
#include <algorithm>
#include "SpectatorFeed.hpp"
#include "Network/Game/Packet.hpp"
#include "Resources/Assert.hpp"

namespace Netplay {
	namespace {
		void appendU16(std::vector<uint8_t> &out, uint16_t value)
		{
			out.push_back(static_cast<uint8_t>(value));
			out.push_back(static_cast<uint8_t>(value >> 8));
		}

		void writeU32(char *out, uint32_t value)
		{
			for (int i = 0; i < 4; i++)
				out[i] = static_cast<char>((value >> (8 * i)) & 0xFF);
		}

		void writeU64(char *out, uint64_t value)
		{
			for (int i = 0; i < 8; i++)
				out[i] = static_cast<char>((value >> (8 * i)) & 0xFF);
		}
	}

	void SpectatorFeed::addGame(uint32_t gameId, uint8_t playerCount)
	{
		if (this->_games.contains(gameId))
			return;
		while (this->_order.size() >= 4) {
			this->_games.erase(this->_order.front());
			this->_order.pop_front();
		}
		this->_order.push_back(gameId);

		Game &game = this->_games[gameId];

		game.playerCount = playerCount;
		game.offsets.push_back(0);
	}

	void SpectatorFeed::setStateProvider(uint32_t gameId, std::function<const GameManager::GameStateSnapshot *()> provider)
	{
		auto it = this->_games.find(gameId);

		if (it == this->_games.end())
			return;
		it->second.stateProvider = std::move(provider);
	}

	void SpectatorFeed::clearStateProvider(uint32_t gameId)
	{
		auto it = this->_games.find(gameId);

		if (it == this->_games.end())
			return;
		it->second.stateProvider = nullptr;
	}

	void SpectatorFeed::addTick(uint32_t gameId, uint32_t tick, const std::vector<std::vector<ReplayAction>> &actions, uint64_t checksum)
	{
		auto it = this->_games.find(gameId);

		assert_msg(it != this->_games.end(), "No spectator feed for game " + std::to_string(gameId));
		Game &game = it->second;

		assert_exp(actions.size() == game.playerCount);
		assert_exp(!game.any || tick == game.lastTick + 1);
		for (const std::vector<ReplayAction> &player : actions) {
			std::vector<uint8_t> blob = ReplayData::encodeTickActions(player);

			assert_exp(blob.size() <= UINT16_MAX);
			appendU16(game.bytes, static_cast<uint16_t>(blob.size()));
			game.bytes.insert(game.bytes.end(), blob.begin(), blob.end());
		}
		game.offsets.push_back(static_cast<uint32_t>(game.bytes.size()));
		if (tick % 20 == 0)
			game.checksums.emplace(tick, checksum);
		if (!game.any)
			game.firstTick = tick;
		game.lastTick = tick;
		game.any = true;
	}

	void SpectatorFeed::finish(uint32_t gameId)
	{
		auto it = this->_games.find(gameId);

		if (it == this->_games.end())
			return;
		it->second.done = true;
		it->second.stateProvider = nullptr;
	}

	void SpectatorFeed::_sendState(const GameManager::GameStateSnapshot &snapshot, uint32_t gameId, const Sender &send) const
	{
		const auto total = static_cast<uint32_t>(snapshot.data.size());
		uint32_t offset = 0;

		auto emit = [&](uint32_t part) {
			std::vector<char> packet(sizeof(ProtoGame::PacketReplayState) + part);
			auto *header = reinterpret_cast<ProtoGame::PacketReplayState *>(packet.data());

			header->opcode = ProtoGame::OPCODE_REPLAY_STATE;
			writeU32(packet.data() + 1, gameId);
			writeU32(packet.data() + 5, static_cast<uint32_t>(snapshot.tick));
			writeU64(packet.data() + 9, snapshot.checksum);
			writeU32(packet.data() + 17, total);
			writeU32(packet.data() + 21, offset);
			if (part > 0)
				std::memcpy(packet.data() + sizeof(ProtoGame::PacketReplayState), snapshot.data.data() + offset, part);
			send(packet.data(), packet.size());
		};

		if (total == 0) {
			emit(0);
			return;
		}
		while (offset < total) {
			uint32_t part = std::min(SPECTATOR_STATE_PART, total - offset);

			emit(part);
			offset += part;
		}
	}

	void SpectatorFeed::_sendReplay(const Game &game, uint32_t gameId, uint32_t firstTick, const Sender &send) const
	{
		uint16_t count = 0;

		if (game.any && firstTick >= game.firstTick && firstTick <= game.lastTick) {
			uint32_t have = game.lastTick - firstTick + 1;

			count = static_cast<uint16_t>(std::min<uint32_t>(have, SPECTATOR_REPLAY_TICKS));
		}

		std::vector<ProtoGame::SyncSlot> checks;

		for (uint32_t tick = firstTick; tick < firstTick + count; tick++) {
			auto found = game.checksums.find(tick);

			if (found == game.checksums.end())
				continue;
			checks.push_back(ProtoGame::SyncSlot{tick, found->second});
		}
		assert_exp(checks.size() <= UINT8_MAX);

		uint32_t byteStart = 0;
		uint32_t byteEnd = 0;

		if (count > 0) {
			uint32_t index = firstTick - game.firstTick;

			assert_exp(index + count < game.offsets.size());
			byteStart = game.offsets[index];
			byteEnd = game.offsets[index + count];
		}

		bool reachesEnd = game.done && (count == 0 || firstTick + count > game.lastTick);
		std::vector<char> packet(sizeof(ProtoGame::PacketReplay) + checks.size() * sizeof(ProtoGame::SyncSlot) + (byteEnd - byteStart));
		char *cursor = packet.data();

		*cursor++ = static_cast<char>(ProtoGame::OPCODE_REPLAY);
		writeU32(cursor, gameId);
		cursor += 4;
		writeU32(cursor, firstTick);
		cursor += 4;
		cursor[0] = static_cast<char>(count);
		cursor[1] = static_cast<char>(count >> 8);
		cursor += 2;
		*cursor++ = static_cast<char>(game.playerCount);
		*cursor++ = reachesEnd ? 1 : 0;
		*cursor++ = static_cast<char>(checks.size());
		for (const ProtoGame::SyncSlot &slot : checks) {
			writeU32(cursor, slot.tick);
			cursor += 4;
			writeU64(cursor, slot.checksum);
			cursor += 8;
		}
		if (byteEnd > byteStart)
			std::memcpy(cursor, game.bytes.data() + byteStart, byteEnd - byteStart);
		send(packet.data(), packet.size());
	}

	void SpectatorFeed::receive(uint8_t, const void *payload, size_t size, const Sender &send)
	{
		if (!send || size != sizeof(ProtoGame::PacketReplayRequest))
			return;

		auto request = *reinterpret_cast<const ProtoGame::PacketReplayRequest *>(payload);

		if (request.opcode != ProtoGame::OPCODE_REPLAY_REQUEST)
			return;

		auto it = this->_games.find(request.gameId);

		if (it == this->_games.end())
			return;

		const Game &game = it->second;
		uint32_t from = request.firstTick == 0 ? 1 : request.firstTick;

		if (request.allowState && game.any && game.lastTick >= SPECTATOR_STATE_TICKS && game.stateProvider) {
			const GameManager::GameStateSnapshot *snapshot = game.stateProvider();

			if (snapshot && snapshot->tick <= game.lastTick && snapshot->tick >= SPECTATOR_STATE_TICKS) {
				this->_sendState(*snapshot, request.gameId, send);
				from = static_cast<uint32_t>(snapshot->tick) + 1;
			}
		}
		// A caught-up spectator still needs a reply, or ten seconds of silence drops the match.
		if (game.any && from < game.firstTick)
			from = game.firstTick;
		this->_sendReplay(game, request.gameId, from, send);
	}
}
