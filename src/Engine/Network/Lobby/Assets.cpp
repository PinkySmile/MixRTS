//
// Created by PinkySmile on 29/11/2026.
//

#include <mutex>
#include "Assets.hpp"
#include "Data/Faction.hpp"
#include "Data/Map.hpp"
#include "Resources/Game.hpp"

const LobbyAssetChecksums &lobbyAssetChecksums()
{
	static LobbyAssetChecksums cached;
	static std::once_flag once;

	std::call_once(once, [] {
		std::vector<std::string> names = game->modManager.getFactionList();

		for (const std::string &name : names) {
			const Faction &faction = game->modManager.getFaction(name);

			cached.factions.emplace(faction.getName(), faction.getChecksum());
		}
		for (const MapInfo &map : game->modManager.getMaps()) {
			uint32_t base = 0;

			if (!map.faction.empty()) {
				auto it = cached.factions.find(map.faction);

				if (it != cached.factions.end())
					base = it->second;
			}
			cached.maps.emplace(map.path, LoadedMap::computeChecksum(map.path, base));
		}
		game->logger.info(
			"Lobby asset checksums: " + std::to_string(cached.factions.size()) + " factions, " +
			std::to_string(cached.maps.size()) + " maps"
		);
	});
	return cached;
}
