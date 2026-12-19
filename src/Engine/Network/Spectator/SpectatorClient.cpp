//
// Created by PinkySmile on 11/12/2026.
//

#include <cstring>
#include "SpectatorClient.hpp"
#include "Network/Game/Packet.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "Resources/Assert.hpp"

namespace Netplay {
	namespace {
		uint32_t readU32(const char *data)
		{
			auto bytes = reinterpret_cast<const unsigned char *>(data);

			return static_cast<uint32_t>(bytes[0]) |
				(static_cast<uint32_t>(bytes[1]) << 8) |
				(static_cast<uint32_t>(bytes[2]) << 16) |
				(static_cast<uint32_t>(bytes[3]) << 24);
		}

		uint64_t readU64(const char *data)
		{
			uint64_t value = 0;

			for (int i = 0; i < 8; i++)
				value |= static_cast<uint64_t>(static_cast<unsigned char>(data[i])) << (8 * i);
			return value;
		}

		uint16_t readU16(const char *data)
		{
			auto bytes = reinterpret_cast<const unsigned char *>(data);

			return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
		}
	}

	SpectatorClient::SpectatorClient(std::shared_ptr<ForwardTransport> transport, uint32_t gameId)
	{
		this->_bind(std::move(transport), gameId);
	}

	void SpectatorClient::_bind(std::shared_ptr<ForwardTransport> transport, uint32_t gameId)
	{
		this->_transport = std::move(transport);
		this->_gameId = gameId;
		this->_silence.restart();
		this->_request.restart();
		this->_requestInputs();
	}

	void SpectatorClient::open(Lobby::ClientConnection &lobby, uint8_t source, uint32_t gameId)
	{
		this->_source = source;
		this->_haveSource = true;
		this->_bind(lobby.openForward(source), gameId);
	}

	void SpectatorClient::setSource(Lobby::ClientConnection &lobby, uint8_t source)
	{
		if (this->_haveSource && this->_source == source)
			return;
		this->_source = source;
		this->_haveSource = true;
		this->_failed = false;
		this->_bind(lobby.openForward(source), this->_gameId);
	}

	uint8_t SpectatorClient::source() const
	{
		return this->_source;
	}

	bool SpectatorClient::failed() const
	{
		return this->_failed;
	}

	uint32_t SpectatorClient::_requestFrom() const
	{
		uint32_t tick = this->_nextTick;

		while (this->_pending.contains(tick))
			tick++;
		return tick;
	}

	size_t SpectatorClient::buffered() const
	{
		size_t count = 0;
		uint32_t tick = this->_nextTick;

		while (this->_pending.contains(tick)) {
			count++;
			tick++;
		}
		return count;
	}

	uint32_t SpectatorClient::lastReceived() const
	{
		if (this->buffered() == 0)
			return this->_nextTick == 0 ? 0 : this->_nextTick - 1;
		return this->_nextTick + static_cast<uint32_t>(this->buffered()) - 1;
	}

	bool SpectatorClient::_caughtUp() const
	{
		return this->_done && this->lastReceived() >= this->_doneTick && this->buffered() == 0;
	}

	bool SpectatorClient::sourceDone() const
	{
		return this->_done && this->lastReceived() >= this->_doneTick;
	}

	std::optional<uint64_t> SpectatorClient::checksumFor(uint32_t tick) const
	{
		auto it = this->_checksums.find(tick);

		if (it == this->_checksums.end())
			return std::nullopt;
		return it->second;
	}

	std::optional<GameManager::GameStateSnapshot> SpectatorClient::takeState()
	{
		std::optional<GameManager::GameStateSnapshot> state = std::move(this->_state);

		this->_state.reset();
		return state;
	}

	bool SpectatorClient::next(std::vector<std::vector<ReplayAction>> &actions)
	{
		auto it = this->_pending.find(this->_nextTick);

		if (it == this->_pending.end())
			return false;
		actions = std::move(it->second);
		this->_pending.erase(it);
		this->_nextTick++;
		return true;
	}

	void SpectatorClient::_requestInputs()
	{
		if (!this->_transport || this->_failed || this->_caughtUp())
			return;

		ProtoGame::PacketReplayRequest request{};

		request.opcode = ProtoGame::OPCODE_REPLAY_REQUEST;
		request.gameId = this->_gameId;
		request.firstTick = this->_requestFrom();
		request.allowState = this->_allowState ? 1 : 0;
		this->_transport->send(&request, sizeof(request));
		this->_request.restart();
		this->_asked = this->buffered() < 8;
	}

	void SpectatorClient::_ingest(const char *data, size_t size)
	{
		if (size < 1)
			return;

		auto opcode = static_cast<ProtoGame::Opcode>(static_cast<uint8_t>(data[0]));

		if (opcode == ProtoGame::OPCODE_REPLAY_STATE) {
			if (size < sizeof(ProtoGame::PacketReplayState))
				return;

			uint32_t gameId = readU32(data + 1);
			uint32_t tick = readU32(data + 5);
			uint64_t checksum = readU64(data + 9);
			uint32_t total = readU32(data + 17);
			uint32_t offset = readU32(data + 21);
			size_t bytes = size - sizeof(ProtoGame::PacketReplayState);

			if (gameId != this->_gameId || offset + bytes > total)
				return;
			this->_allowState = false;
			this->_silence.restart();
			if (!this->_assembling || this->_stateTick != tick || this->_stateTotal != total || this->_stateChecksum != checksum) {
				this->_assembling = true;
				this->_stateTick = tick;
				this->_stateChecksum = checksum;
				this->_stateTotal = total;
				this->_stateFilled = 0;
				this->_stateBytes.assign(total, 0);
				this->_stateParts.clear();
			}
			if (this->_stateParts.emplace(offset, static_cast<uint32_t>(bytes)).second) {
				if (bytes > 0)
					std::memcpy(this->_stateBytes.data() + offset, data + sizeof(ProtoGame::PacketReplayState), bytes);
				this->_stateFilled += static_cast<uint32_t>(bytes);
			}
			if (this->_stateFilled == this->_stateTotal) {
				GameManager::GameStateSnapshot snapshot;

				snapshot.tick = tick;
				snapshot.checksum = checksum;
				snapshot.data = this->_stateBytes;
				this->_state = std::move(snapshot);
				this->_assembling = false;
				if (tick + 1 > this->_nextTick) {
					this->_nextTick = tick + 1;
					for (auto pending = this->_pending.begin(); pending != this->_pending.end(); ) {
						if (pending->first < this->_nextTick)
							pending = this->_pending.erase(pending);
						else
							++pending;
					}
				}
			}
			return;
		}
		if (opcode != ProtoGame::OPCODE_REPLAY || size < sizeof(ProtoGame::PacketReplay))
			return;

		uint32_t gameId = readU32(data + 1);

		if (gameId != this->_gameId)
			return;

		uint32_t firstTick = readU32(data + 5);
		uint16_t tickCount = readU16(data + 9);
		uint8_t playerCount = static_cast<uint8_t>(data[11]);
		uint8_t done = static_cast<uint8_t>(data[12]);
		uint8_t checksumCount = static_cast<uint8_t>(data[13]);
		size_t offset = sizeof(ProtoGame::PacketReplay);

		if (offset + static_cast<size_t>(checksumCount) * sizeof(ProtoGame::SyncSlot) > size)
			return;
		this->_allowState = false;
		this->_silence.restart();
		for (uint8_t i = 0; i < checksumCount; i++) {
			uint32_t tick = readU32(data + offset);
			uint64_t checksum = readU64(data + offset + 4);

			offset += sizeof(ProtoGame::SyncSlot);
			this->_checksums.emplace(tick, checksum);
		}
		for (uint16_t tickIndex = 0; tickIndex < tickCount; tickIndex++) {
			uint32_t tick = firstTick + tickIndex;
			std::vector<std::vector<ReplayAction>> actions(playerCount);

			for (uint8_t player = 0; player < playerCount; player++) {
				if (offset + 2 > size)
					return;

				uint16_t blob = readU16(data + offset);

				offset += 2;
				if (offset + blob > size)
					return;
				if (tick >= this->_nextTick && !this->_pending.contains(tick))
					actions[player] = ReplayData::decodeTickActions(reinterpret_cast<const uint8_t *>(data + offset), blob);
				offset += blob;
			}
			if (tick >= this->_nextTick)
				this->_pending.emplace(tick, std::move(actions));
		}
		if (done) {
			uint32_t endTick = tickCount == 0 ? (firstTick == 0 ? 0 : firstTick - 1) : firstTick + tickCount - 1;

			this->_done = true;
			if (!this->_done || endTick > this->_doneTick)
				this->_doneTick = endTick;
		}
	}

	void SpectatorClient::update()
	{
		if (this->_failed || !this->_transport)
			return;

		std::vector<char> buffer(1 << 20);

		while (true) {
			size_t got = this->_transport->receive(buffer.data(), buffer.size());

			if (got == 0)
				break;
			this->_ingest(buffer.data(), got);
		}
		if (!this->_caughtUp() && this->_silence.getElapsedTime().asSeconds() >= 10.f) {
			this->_failed = true;
			return;
		}
		if (this->buffered() >= 8)
			this->_asked = false;

		bool due = this->_request.getElapsedTime().asMilliseconds() >= 200;
		bool low = this->buffered() < 8 && !this->_asked;

		if (!this->_caughtUp() && (due || low))
			this->_requestInputs();
	}
}
