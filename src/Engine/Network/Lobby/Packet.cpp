//
// Created by PinkySmile on 17/08/2022.
//

#include <cstdlib>
#include <cstring>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "Packet.hpp"
#include "Resources/Assert.hpp"
#include "Utils.hpp"

#pragma GCC diagnostic ignored "-Wsizeof-pointer-memaccess"

namespace ProtoLobby
{
	static void writeFixed(char *dst, size_t capacity, const std::string &value)
	{
		assert_exp(value.size() < capacity);
		memset(dst, 0, capacity);
		memcpy(dst, value.data(), value.size());
	}

	static bool exactCount(size_t size, size_t header, size_t count, size_t element)
	{
		if (size < header)
			return false;
		if (element != 0 && count > (std::numeric_limits<size_t>::max() - header) / element)
			return false;
		return size == header + count * element;
	}

	// -------------- Data --------------
	PackedHSLColor::PackedHSLColor(const HSLColor &color) :
		storage((static_cast<uint32_t>(color.h) * 1001 + color.s) * 1001 + color.l)
	{
	}

	HSLColor PackedHSLColor::get() const
	{
		return {
			static_cast<unsigned short>(this->storage / 1001 / 1001),
			static_cast<unsigned short>(this->storage / 1001 % 1001),
			static_cast<unsigned short>(this->storage % 1001),
			255
		};
	}

	PackedPlayerParams::PackedPlayerParams(const PlayerParams &param) :
		spawnPointX(param.spawnPoint.x),
		spawnPointY(param.spawnPoint.y),
		color(param.color),
		team(param.team)
	{
		writeFixed(this->faction, sizeof(this->faction), param.faction);
	}

	PlayerParams PackedPlayerParams::get() const
	{
		return {
			fixedString(this->faction, sizeof(this->faction)),
			{this->spawnPointX, this->spawnPointY},
			this->color.get(),
			this->team,
			false
		};
	}

	PackedLobbySettings::PackedLobbySettings(const LobbySettings &settings) :
		speed(settings.speed),
		shortGame(settings.shortGame),
		randomSpawn(settings.randomSpawn)
	{
	}

	LobbySettings PackedLobbySettings::get() const
	{
		return {this->speed, this->shortGame, this->randomSpawn};
	}

	PackedGameStartParams::PackedGameStartParams(const GameStartParams &params) :
		seed(params.seed),
		settings(params.settings),
		playerCount(static_cast<uint8_t>(params.players.size()))
	{
		assert_exp(params.map.size() < sizeof(this->map));
		assert_exp(params.players.size() <= UINT8_MAX);
		writeFixed(this->map, sizeof(this->map), params.map);
		for (size_t i = 0; i < params.players.size(); i++)
			new (&this->players[i]) PackedPlayerParams(params.players[i]);
	}

	PackedPlayerLobby::PackedPlayerLobby(const PlayerArg &arg, const std::string &name, uint32_t index, bool admin) :
		index(index),
		color(arg.color),
		team(arg.team),
		admin(admin)
	{
		if (arg.spawnPoint) {
			this->spawnPointX = arg.spawnPoint->x;
			this->spawnPointY = arg.spawnPoint->y;
		} else {
			this->spawnPointX = NAN;
			this->spawnPointY = NAN;
		}
		if (arg.spawnPointIndex)
			this->spawnIndex = *arg.spawnPointIndex;
		else
			this->spawnIndex = UINT32_MAX;
		writeFixed(this->faction, sizeof(this->faction), arg.faction);
		writeFixed(this->name, sizeof(this->name), name);
	}

	PlayerArg PackedPlayerLobby::get() const
	{
		PlayerArg arg;

		arg.faction = fixedString(this->faction, sizeof(this->faction));
		arg.color = this->color.get();
		arg.team = this->team;
		arg.control = false;
		if (this->spawnIndex != UINT32_MAX)
			arg.spawnPointIndex = static_cast<unsigned>(this->spawnIndex);
		if (!std::isnan(this->spawnPointX) && !std::isnan(this->spawnPointY))
			arg.spawnPoint = {this->spawnPointX, this->spawnPointY};
		return arg;
	}

	PackedGameLobbyParams::PackedGameLobbyParams(const GameStartArgs &params, const std::vector<std::string> &names, uint32_t adminIndex, const std::vector<uint32_t> &indices) :
		settings(params.settings),
		playerCount(static_cast<uint8_t>(params.players.size()))
	{
		assert_exp(params.players.size() <= UINT8_MAX);
		assert_exp(params.players.size() == names.size());
		assert_exp(params.players.size() == indices.size());
		assert_exp(params.map.size() < sizeof(this->map));
		writeFixed(this->map, sizeof(this->map), params.map);
		for (size_t i = 0; i < params.players.size(); i++)
			new (&this->players[i]) PackedPlayerLobby(params.players[i], names[i], indices[i], adminIndex == i);
	}
	// ----------------------------------


	// ------- OPCODE_JOIN_REQUEST -------
	PacketJoinRequest::PacketJoinRequest(
		const std::string &playerName,
		const HSLColor &playerColor,
		const std::unordered_map<std::string, uint32_t> &factionCRCs,
		const std::unordered_map<std::string, uint32_t> &mapCRCs
	) :
		opcode(OPCODE_JOIN_REQUEST),
		color(playerColor),
		factionCount(static_cast<uint16_t>(factionCRCs.size())),
		mapCount(static_cast<uint16_t>(mapCRCs.size()))
	{
		assert_exp(factionCRCs.size() <= UINT16_MAX);
		assert_exp(mapCRCs.size() <= UINT16_MAX);
		writeFixed(this->name, sizeof(this->name), playerName);

		size_t index = 0;

		for (auto &[faction, crc] : factionCRCs) {
			writeFixed(this->factions()[index].name, sizeof(PackedChecksum::name), faction);
			this->factions()[index].crc = crc;
			index++;
		}
		index = 0;
		for (auto &[map, crc] : mapCRCs) {
			writeFixed(this->maps()[index].name, sizeof(PackedMapChecksum::name), map);
			this->maps()[index].crc = crc;
			index++;
		}
	}

	std::shared_ptr<PacketJoinRequest> PacketJoinRequest::create(
		const std::string &name,
		const HSLColor &color,
		const std::unordered_map<std::string, uint32_t> &factions,
		const std::unordered_map<std::string, uint32_t> &maps
	)
	{
		size_t bytes = sizeof(PacketJoinRequest) + factions.size() * sizeof(PackedChecksum) + maps.size() * sizeof(PackedMapChecksum);
		auto *buffer = calloc(1, bytes);
		auto *packet = new (buffer) PacketJoinRequest(name, color, factions, maps);

		return {packet, free};
	}

	bool PacketJoinRequest::validSize(size_t size) const
	{
		constexpr size_t header = sizeof(PacketJoinRequest);

		if (size < header)
			return false;

		size_t factionBytes = static_cast<size_t>(this->factionCount) * sizeof(PackedChecksum);
		size_t mapBytes = static_cast<size_t>(this->mapCount) * sizeof(PackedMapChecksum);

		if (this->factionCount != 0 && factionBytes / this->factionCount != sizeof(PackedChecksum))
			return false;
		if (this->mapCount != 0 && mapBytes / this->mapCount != sizeof(PackedMapChecksum))
			return false;
		if (factionBytes > std::numeric_limits<size_t>::max() - header)
			return false;
		if (mapBytes > std::numeric_limits<size_t>::max() - header - factionBytes)
			return false;
		return size == header + factionBytes + mapBytes;
	}

	size_t PacketJoinRequest::packetSize() const
	{
		return sizeof(PacketJoinRequest) + static_cast<size_t>(this->factionCount) * sizeof(PackedChecksum) + static_cast<size_t>(this->mapCount) * sizeof(PackedMapChecksum);
	}

	const PackedChecksum *PacketJoinRequest::factions() const
	{
		return reinterpret_cast<const PackedChecksum *>(this->data);
	}

	PackedChecksum *PacketJoinRequest::factions()
	{
		return reinterpret_cast<PackedChecksum *>(this->data);
	}

	const PackedMapChecksum *PacketJoinRequest::maps() const
	{
		return reinterpret_cast<const PackedMapChecksum *>(this->data + this->factionCount * sizeof(PackedChecksum));
	}

	PackedMapChecksum *PacketJoinRequest::maps()
	{
		return reinterpret_cast<PackedMapChecksum *>(this->data + this->factionCount * sizeof(PackedChecksum));
	}

	std::string PacketJoinRequest::toString() const
	{
		return "Packet JOIN_REQUEST name " + fixedString(this->name, sizeof(this->name)) +
			" factions " + std::to_string(this->factionCount) +
			" maps " + std::to_string(this->mapCount);
	}
	// -----------------------------------


	// ------- OPCODE_JOIN_ACCEPT -------
	PacketJoinAccept::PacketJoinAccept(const GameStartArgs &params, const std::vector<std::string> &names, uint32_t adminIndex, const std::vector<uint32_t> &indices, uint8_t yourId) :
		opcode(OPCODE_JOIN_ACCEPT),
		yourId(yourId),
		params(params, names, adminIndex, indices)
	{
	}

	std::shared_ptr<PacketJoinAccept> PacketJoinAccept::create(const GameStartArgs &params, const std::vector<std::string> &names, uint32_t adminIndex, const std::vector<uint32_t> &indices, uint8_t yourId)
	{
		size_t bytes = sizeof(PacketJoinAccept) + params.players.size() * sizeof(PackedPlayerLobby);
		auto *buffer = calloc(1, bytes);
		auto *packet = new (buffer) PacketJoinAccept(params, names, adminIndex, indices, yourId);

		return {packet, free};
	}

	bool PacketJoinAccept::validSize(size_t size) const
	{
		if (size < sizeof(PacketJoinAccept))
			return false;
		return exactCount(size, sizeof(PacketJoinAccept), this->params.playerCount, sizeof(PackedPlayerLobby));
	}

	size_t PacketJoinAccept::packetSize() const
	{
		return sizeof(PacketJoinAccept) + static_cast<size_t>(this->params.playerCount) * sizeof(PackedPlayerLobby);
	}

	std::string PacketJoinAccept::toString() const
	{
		return "Packet JOIN_ACCEPT yourId " + std::to_string(this->yourId) + " players " + std::to_string(this->params.playerCount);
	}
	// ----------------------------------


	// ------- OPCODE_UDP_OPEN -------
	PacketUDPOpen::PacketUDPOpen(uint32_t magic, uint16_t port) :
		opcode(OPCODE_UDP_OPEN),
		magic(magic),
		port(port)
	{
	}

	std::string PacketUDPOpen::toString() const
	{
		return "Packet UDP_OPEN magic " + std::to_string(this->magic) + " port " + std::to_string(this->port);
	}
	// -------------------------------


	// ------- OPCODE_UDP_HELLO -------
	PacketUDPHello::PacketUDPHello(uint32_t magic) :
		opcode(OPCODE_UDP_HELLO),
		magic(magic)
	{
	}

	std::string PacketUDPHello::toString() const
	{
		return "Packet UDP_HELLO magic " + std::to_string(this->magic);
	}
	// --------------------------------


	// ------- OPCODE_PLAYER_JOIN -------
	PacketPlayerJoin::PacketPlayerJoin(uint8_t player, const std::string &name, const HSLColor &color) :
		opcode(OPCODE_PLAYER_JOIN),
		player(player),
		color(color)
	{
		writeFixed(this->name, sizeof(this->name), name);
	}

	std::string PacketPlayerJoin::toString() const
	{
		return "Packet PLAYER_JOIN id " + std::to_string(this->player) + " name " + fixedString(this->name, sizeof(this->name));
	}
	// ----------------------------------


	// ------- OPCODE_PLAYER_UPDATE -------
	PacketPlayerUpdate::PacketPlayerUpdate(uint8_t player, const PlayerArg &arg, const std::string &name, uint32_t index, bool admin) :
		opcode(OPCODE_PLAYER_UPDATE),
		player(player),
		data(arg, name, index, admin)
	{
	}

	std::string PacketPlayerUpdate::toString() const
	{
		return "Packet PLAYER_UPDATE id " + std::to_string(this->player) + " name " + fixedString(this->data.name, sizeof(this->data.name));
	}
	// ------------------------------------


	// ------- OPCODE_PLAYER_LEFT -------
	PacketPlayerLeft::PacketPlayerLeft(uint8_t player) :
		opcode(OPCODE_PLAYER_LEFT),
		player(player)
	{
	}

	std::string PacketPlayerLeft::toString() const
	{
		return "Packet PLAYER_LEFT id " + std::to_string(this->player);
	}
	// -----------------------------------


	// ------- OPCODE_SETTING_CHANGE -------
	PacketSettingChange::PacketSettingChange(const std::string &map, const LobbySettings &settings) :
		opcode(OPCODE_SETTING_CHANGE),
		settings(settings)
	{
		writeFixed(this->map, sizeof(this->map), map);
	}

	std::string PacketSettingChange::toString() const
	{
		return "Packet SETTING_CHANGE map " + fixedString(this->map, sizeof(this->map));
	}
	// -------------------------------------


	// ------- OPCODE_GAME_START -------
	PacketGameStart::PacketGameStart(const GameStartParams &params, bool spectator, uint32_t gameId) :
		opcode(OPCODE_GAME_START),
		spectator(spectator),
		gameId(gameId),
		startParams(params)
	{
	}

	std::shared_ptr<PacketGameStart> PacketGameStart::create(const GameStartParams &params, bool spectator, uint32_t gameId)
	{
		size_t bytes = sizeof(PacketGameStart) + params.players.size() * sizeof(PackedPlayerParams);
		auto *buffer = calloc(1, bytes);
		auto *packet = new (buffer) PacketGameStart(params, spectator, gameId);

		return {packet, free};
	}

	bool PacketGameStart::isRequest(size_t size) const
	{
		return size == sizeof(Opcode);
	}

	bool PacketGameStart::validSize(size_t size) const
	{
		if (this->isRequest(size))
			return true;
		if (size < sizeof(PacketGameStart))
			return false;
		return exactCount(size, sizeof(PacketGameStart), this->startParams.playerCount, sizeof(PackedPlayerParams));
	}

	size_t PacketGameStart::packetSize() const
	{
		return sizeof(PacketGameStart) + static_cast<size_t>(this->startParams.playerCount) * sizeof(PackedPlayerParams);
	}

	std::string PacketGameStart::toString() const
	{
		return "Packet GAME_START";
	}

	PacketGameStartRequest::PacketGameStartRequest() :
		opcode(OPCODE_GAME_START)
	{
	}
	// ---------------------------------


	// ------- OPCODE_GAME_END -------
	PacketGameEnd::PacketGameEnd() :
		opcode(OPCODE_GAME_END)
	{
	}

	std::string PacketGameEnd::toString() const
	{
		return "Packet GAME_END";
	}
	// -------------------------------


	// ------- OPCODE_FORWARD -------
	PacketForward::PacketForward(uint8_t player) :
		opcode(OPCODE_FORWARD),
		player(player)
	{
	}

	std::shared_ptr<PacketForward> PacketForward::create(uint8_t player, const void *data, size_t size)
	{
		auto *buffer = malloc(size + sizeof(PacketForward));
		auto *packet = new (buffer) PacketForward(player);

		memcpy(packet->data, data, size);
		return {packet, free};
	}

	std::string PacketForward::toString() const
	{
		return "Packet FORWARD player " + std::to_string(this->player);
	}
	// ------------------------------


	// ------- OPCODE_CANDIDATES -------
	PacketCandidates::PacketCandidates(const uint8_t v4[4], uint16_t v4Port, const uint8_t v6[16], uint16_t v6Port) :
		opcode(OPCODE_CANDIDATES),
		v4Port(v4Port),
		v6Port(v6Port)
	{
		if (v4)
			memcpy(this->v4, v4, sizeof(this->v4));
		else
			memset(this->v4, 0, sizeof(this->v4));
		if (v6)
			memcpy(this->v6, v6, sizeof(this->v6));
		else
			memset(this->v6, 0, sizeof(this->v6));
	}

	std::string PacketCandidates::toString() const
	{
		return "Packet CANDIDATES v4 port " + std::to_string(this->v4Port) + " v6 port " + std::to_string(this->v6Port);
	}
	// ---------------------------------


	// ------- OPCODE_PEER_CANDIDATES -------
	PacketPeerCandidates::PacketPeerCandidates(uint8_t player, uint32_t magic, uint8_t count) :
		opcode(OPCODE_PEER_CANDIDATES),
		player(player),
		magic(magic),
		count(count)
	{
	}

	std::vector<char> PacketPeerCandidates::create(uint8_t player, uint32_t magic, const std::vector<PackedEndpoint> &endpoints)
	{
		std::vector<char> buffer(sizeof(PacketPeerCandidates) + endpoints.size() * sizeof(PackedEndpoint));
		auto *packet = new (buffer.data()) PacketPeerCandidates(player, magic, static_cast<uint8_t>(endpoints.size()));

		if (!endpoints.empty())
			memcpy(packet->endpoints, endpoints.data(), endpoints.size() * sizeof(PackedEndpoint));
		return buffer;
	}

	bool PacketPeerCandidates::validSize(size_t size) const
	{
		if (size < sizeof(PacketPeerCandidates))
			return false;
		return size == sizeof(PacketPeerCandidates) + static_cast<size_t>(this->count) * sizeof(PackedEndpoint);
	}

	std::string PacketPeerCandidates::toString() const
	{
		return "Packet PEER_CANDIDATES player " + std::to_string(this->player) + " endpoints " + std::to_string(this->count);
	}
	// --------------------------------------


	// ------- OPCODE_SPECTATE -------
	PacketSpectate::PacketSpectate(uint32_t gameId, uint8_t source) :
		opcode(OPCODE_SPECTATE),
		gameId(gameId),
		source(source)
	{
	}

	std::string PacketSpectate::toString() const
	{
		return "Packet SPECTATE game " + std::to_string(this->gameId) + " source " + std::to_string(this->source);
	}
	// -----------------------------


	bool hasValidSize(const Packet &packet, size_t size)
	{
		if (size < sizeof(Opcode))
			return false;
		switch (packet.opcode) {
		case OPCODE_JOIN_REQUEST:
			return packet.joinRequest.validSize(size);
		case OPCODE_JOIN_ACCEPT:
			return packet.joinAccept.validSize(size);
		case OPCODE_UDP_OPEN:
			return size == sizeof(PacketUDPOpen);
		case OPCODE_UDP_HELLO:
			return size == sizeof(PacketUDPHello);
		case OPCODE_PLAYER_JOIN:
			return size == sizeof(PacketPlayerJoin);
		case OPCODE_PLAYER_UPDATE:
			return size == sizeof(PacketPlayerUpdate);
		case OPCODE_PLAYER_LEFT:
			return size == sizeof(PacketPlayerLeft);
		case OPCODE_SETTING_CHANGE:
			return size == sizeof(PacketSettingChange);
		case OPCODE_GAME_START:
			return packet.gameStart.validSize(size);
		case OPCODE_GAME_END:
			return size == sizeof(PacketGameEnd);
		case OPCODE_FORWARD:
			return size >= sizeof(PacketForward);
		case OPCODE_CANDIDATES:
			return size == sizeof(PacketCandidates);
		case OPCODE_PEER_CANDIDATES:
			return packet.peerCandidates.validSize(size);
		case OPCODE_SPECTATE:
			return size == sizeof(PacketSpectate);
		case OPCODE_COUNT:
			return false;
		default:
			switch (static_cast<ProtoCommon::Opcode>(packet.opcode)) {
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
			default:
				return true;
			}
		}
	}

	std::string Packet::toString() const
	{
		switch (this->opcode) {
		case OPCODE_JOIN_REQUEST:
			return this->joinRequest.toString();
		case OPCODE_JOIN_ACCEPT:
			return this->joinAccept.toString();
		case OPCODE_UDP_OPEN:
			return this->udpOpen.toString();
		case OPCODE_UDP_HELLO:
			return this->udpHello.toString();
		case OPCODE_PLAYER_JOIN:
			return this->playerJoin.toString();
		case OPCODE_PLAYER_UPDATE:
			return this->playerUpdate.toString();
		case OPCODE_PLAYER_LEFT:
			return this->playerLeft.toString();
		case OPCODE_SETTING_CHANGE:
			return this->settingChange.toString();
		case OPCODE_GAME_START:
			return this->gameStart.toString();
		case OPCODE_GAME_END:
			return this->gameEnd.toString();
		case OPCODE_FORWARD:
			return this->forward.toString();
		case OPCODE_CANDIDATES:
			return this->candidates.toString();
		case OPCODE_PEER_CANDIDATES:
			return this->peerCandidates.toString();
		case OPCODE_SPECTATE:
			return this->spectate.toString();
		default:
			return this->common.toString();
		}
	}
}
