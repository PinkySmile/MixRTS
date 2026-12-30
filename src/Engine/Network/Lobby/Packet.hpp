//
// Created by PinkySmile on 17/08/2022.
//

#ifndef MIXRTS_LOBBY_PACKET_HPP
#define MIXRTS_LOBBY_PACKET_HPP


#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "../Common/Packet.hpp"
#include "Resources/SceneArgument.hpp"

#ifdef ERROR_INVALID_DATA
#undef ERROR_INVALID_DATA
#endif

namespace ProtoLobby
{
	enum Opcode : uint8_t {
		OPCODE_JOIN_REQUEST = ProtoCommon::OPCODE_COUNT,
		OPCODE_JOIN_ACCEPT,
		OPCODE_UDP_OPEN,
		OPCODE_UDP_HELLO,
		OPCODE_PLAYER_JOIN,
		OPCODE_PLAYER_UPDATE,
		OPCODE_PLAYER_LEFT,
		OPCODE_SETTING_CHANGE,
		OPCODE_GAME_START,
		OPCODE_GAME_END,
		OPCODE_FORWARD,
		OPCODE_CANDIDATES,
		OPCODE_PEER_CANDIDATES,
		OPCODE_SPECTATE,
		OPCODE_COUNT
	};

	inline std::string fixedString(const char *text, size_t size)
	{
		return std::string(text, strnlen(text, size));
	}

#pragma pack(push, 1)
	struct PackedLobbySettings {
		float speed;
		bool shortGame;
		bool randomSpawn;
		bool prioritizeFps;

		PackedLobbySettings(const LobbySettings &settings);
		[[nodiscard]] LobbySettings get() const;
	};
	struct PackedHSLColor {
		uint32_t storage;

		PackedHSLColor(const HSLColor &color);
		[[nodiscard]] HSLColor get() const;
	};
	struct PackedChecksum {
		char name[32];
		uint32_t crc;
	};
	struct PackedMapChecksum {
		char name[64];
		uint32_t crc;
	};
	struct PackedPlayerParams {
		char faction[32];
		float spawnPointX;
		float spawnPointY;
		PackedHSLColor color;
		char team;

		PackedPlayerParams(const PlayerParams &param);
		[[nodiscard]] PlayerParams get() const;
	};
	struct PackedGameStartParams {
		unsigned seed;
		char map[64];
		PackedLobbySettings settings;
		uint8_t playerCount;
		PackedPlayerParams players[];

		PackedGameStartParams(const GameStartParams &params);
	};
	struct PackedPlayerLobby {
		char faction[32];
		char name[64];
		uint32_t index;
		float spawnPointX;
		float spawnPointY;
		size_t spawnIndex;
		PackedHSLColor color;
		char team;
		bool admin;

		PackedPlayerLobby(const PlayerArg &arg, const std::string &name, uint32_t index, bool admin);
		[[nodiscard]] PlayerArg get() const;
	};
	struct PackedGameLobbyParams {
		char map[64];
		PackedLobbySettings settings;
		uint8_t playerCount;
		PackedPlayerLobby players[];

		PackedGameLobbyParams(const GameStartArgs &params, const std::vector<std::string> &names, uint32_t adminIndex, const std::vector<uint32_t> &indices);
	};


	struct PacketJoinRequest {
	private:
		Opcode opcode;

		PacketJoinRequest(
			const std::string &name,
			const HSLColor &color,
			const std::unordered_map<std::string, uint32_t> &factions,
			const std::unordered_map<std::string, uint32_t> &maps
		);
	public:
		char name[64];
		PackedHSLColor color;
		uint16_t factionCount;
		uint16_t mapCount;
		char data[];

		static std::shared_ptr<PacketJoinRequest> create(
			const std::string &name,
			const HSLColor &color,
			const std::unordered_map<std::string, uint32_t> &factions,
			const std::unordered_map<std::string, uint32_t> &maps
		);
		[[nodiscard]] bool validSize(size_t size) const;
		[[nodiscard]] size_t packetSize() const;
		[[nodiscard]] const PackedChecksum *factions() const;
		[[nodiscard]] PackedChecksum *factions();
		[[nodiscard]] const PackedMapChecksum *maps() const;
		[[nodiscard]] PackedMapChecksum *maps();
		[[nodiscard]] std::string toString() const;
	};

	struct PacketJoinAccept {
	private:
		Opcode opcode;

		PacketJoinAccept(const GameStartArgs &params, const std::vector<std::string> &names, uint32_t adminIndex, const std::vector<uint32_t> &indices, uint8_t yourId);
	public:
		uint8_t yourId;
		PackedGameLobbyParams params;

		static std::shared_ptr<PacketJoinAccept> create(const GameStartArgs &params, const std::vector<std::string> &names, uint32_t adminIndex, const std::vector<uint32_t> &indices, uint8_t yourId);
		[[nodiscard]] bool validSize(size_t size) const;
		[[nodiscard]] size_t packetSize() const;
		[[nodiscard]] std::string toString() const;
	};

	struct PacketUDPOpen {
	private:
		Opcode opcode;

	public:
		uint32_t magic;
		uint16_t port;

		PacketUDPOpen(uint32_t magic, uint16_t port);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketUDPHello {
	private:
		Opcode opcode;

	public:
		uint32_t magic;

		explicit PacketUDPHello(uint32_t magic);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketPlayerJoin {
	private:
		Opcode opcode;

	public:
		uint8_t player;
		char name[64];
		PackedHSLColor color;

		PacketPlayerJoin(uint8_t player, const std::string &name, const HSLColor &color);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketPlayerUpdate {
	private:
		Opcode opcode;

	public:
		uint8_t player;
		PackedPlayerLobby data;

		PacketPlayerUpdate(uint8_t player, const PlayerArg &arg, const std::string &name, uint32_t index, bool admin);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketPlayerLeft {
	private:
		Opcode opcode;

	public:
		uint8_t player;

		explicit PacketPlayerLeft(uint8_t player);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketSettingChange {
	private:
		Opcode opcode;

	public:
		char map[64];
		PackedLobbySettings settings;

		PacketSettingChange(const std::string &map, const LobbySettings &settings);
		[[nodiscard]] std::string toString() const;
	};

	struct PacketGameStart {
	private:
		Opcode opcode;

		PacketGameStart(const GameStartParams &params, bool spectator, uint32_t gameId);
	public:
		bool spectator;
		uint32_t gameId;
		PackedGameStartParams startParams;

		//! Full start packet. A start *request* from the admin is the opcode alone (see hasValidSize and PacketGameStartRequest).
		static std::shared_ptr<PacketGameStart> create(const GameStartParams &params, bool spectator, uint32_t gameId);
		[[nodiscard]] bool validSize(size_t size) const;
		[[nodiscard]] size_t packetSize() const;
		[[nodiscard]] bool isRequest(size_t size) const;
		[[nodiscard]] std::string toString() const;
	};

	struct PacketGameStartRequest {
	private:
		Opcode opcode;

	public:
		PacketGameStartRequest();
	};

	struct PacketGameEnd {
	private:
		Opcode opcode;

	public:
		PacketGameEnd();
		[[nodiscard]] std::string toString() const;
	};

	//! Addresses this client can be reached on, besides the public IPv4 the server observes.
	struct PacketCandidates {
	private:
		Opcode opcode;

	public:
		uint8_t v4[4];
		uint16_t v4Port;
		uint8_t v6[16];
		uint16_t v6Port;

		PacketCandidates(const uint8_t v4[4], uint16_t v4Port, const uint8_t v6[16], uint16_t v6Port);
		[[nodiscard]] std::string toString() const;
	};

	struct PackedEndpoint {
		uint8_t family;
		uint8_t ip[16];
		uint16_t port;
	};

	//! One pair's shared magic and the other player's reachable addresses.
	struct PacketPeerCandidates {
	private:
		Opcode opcode;

		PacketPeerCandidates(uint8_t player, uint32_t magic, uint8_t count);
	public:
		uint8_t player;
		uint32_t magic;
		uint8_t count;
		PackedEndpoint endpoints[];

		static std::vector<char> create(uint8_t player, uint32_t magic, const std::vector<PackedEndpoint> &endpoints);
		[[nodiscard]] bool validSize(size_t size) const;
		[[nodiscard]] std::string toString() const;
	};

	struct PacketForward {
	private:
		Opcode opcode;

	public:
		uint8_t player;
		char data[];

		explicit PacketForward(uint8_t player);
		[[nodiscard]] std::string toString() const;

		static std::shared_ptr<PacketForward> create(uint8_t player, const void *data, size_t size);
	};

	//! Tells a spectator which player is serving the confirmed inputs for this match.
	struct PacketSpectate {
	private:
		Opcode opcode;

	public:
		uint32_t gameId;
		uint8_t source;

		PacketSpectate(uint32_t gameId, uint8_t source);
		[[nodiscard]] std::string toString() const;
	};


	union Packet {
		Opcode opcode;
		ProtoCommon::Packet common;
		PacketJoinRequest joinRequest;
		PacketJoinAccept joinAccept;
		PacketUDPOpen udpOpen;
		PacketUDPHello udpHello;
		PacketPlayerJoin playerJoin;
		PacketPlayerUpdate playerUpdate;
		PacketPlayerLeft playerLeft;
		PacketSettingChange settingChange;
		PacketGameStart gameStart;
		PacketGameEnd gameEnd;
		PacketForward forward;
		PacketCandidates candidates;
		PacketPeerCandidates peerCandidates;
		PacketSpectate spectate;

		[[nodiscard]] std::string toString() const;
	};
#pragma pack(pop)

	//! True when `size` is exactly one packet of `packet.opcode`.
	//! The fixed header is checked before any variable-length count is read.
	[[nodiscard]] bool hasValidSize(const Packet &packet, size_t size);
}


#endif //MIXRTS_LOBBY_PACKET_HPP
