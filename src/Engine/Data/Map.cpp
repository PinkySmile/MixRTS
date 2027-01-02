//
// Created by PinkySmile on 10/05/2026.
//

#include <fstream>
#include <set>
#include <SFML/Graphics/RectangleShape.hpp>
#include <nlohmann/json.hpp>
#include <sol/sol.hpp>
#include "Resources/Game.hpp"
#include "Utils.hpp"
#include "Mod.hpp"
#include "Map.hpp"
#include "GameManager.hpp"

MapResource::MapResource(const std::filesystem::path &folder, const nlohmann::json &json)
{
	assert_exp(json.contains("strategy") && json["strategy"].is_string());
	assert_exp(json.contains("lots") && json["lots"].is_number());
	assert_exp(json.contains("storage") && json["storage"].is_number());
	assert_exp(json.contains("id") && json["id"].is_number());
	assert_exp(json.contains("deplete") && json["deplete"].is_number());
	assert_exp(!json.contains("must_be_surrounded") || json["must_be_surrounded"].is_boolean());
	assert_exp(!json.contains("overlay") || json["overlay"].is_boolean());
	assert_exp(json.contains("value") && json["value"].is_object());
	for (auto &[key, v] : json["value"].items())
		assert_msg(v.is_number(), "json[\"value\"][\"" + key + "\"]");

	std::string strat = json["strategy"];

	if (strat == "random") {
		assert_exp(json.contains("tile_pool") && json["tile_pool"].is_array());
		for (size_t i = 0; i < json["tile_pool"].size(); i++)
			assert_msg(json["tile_pool"][i].is_number_unsigned(), std::to_string(i));
		this->tiles = json["tile_pool"].get<std::vector<unsigned>>();
		this->strategy = MapResource::STRAT_RANDOM;
	} else if (strat == "connected") {
		assert_exp(json.contains("tiles") && json["tiles"].is_string());
		std::filesystem::path path = folder / json["tiles"];
		std::ifstream streamTiles{path, std::fstream::binary};

		this->tiles.resize(256);
		assert_exp(streamTiles);
		static_assert(256 * sizeof(unsigned) == 1024);
		assert_exp(streamTiles.read(reinterpret_cast<char *>(this->tiles.data()), 1024));
		this->strategy = MapResource::STRAT_CONNECTED;
	} else if (strat == "level") {
		assert_exp(json.contains("levels") && json["levels"].is_array());
		assert_msg(!json["levels"].empty(), "json[\"levels\"]");
		for (size_t i = 0; i < json["levels"].size(); i++) {
			auto &level = json["levels"][i];

			assert_msg(level.is_array(), "json[\"levels\"][" + std::to_string(i) + "]");
			assert_msg(!level.empty(), "json[\"levels\"][" + std::to_string(i) + "]");
			this->levels.emplace_back();
			for (size_t j = 0; j < level.size(); j++) {
				assert_msg(level[j].is_number_unsigned(), "json[\"levels\"][" + std::to_string(i) + "][" + std::to_string(j) + "]");
				this->levels.back().push_back(level[j].get<unsigned>());
			}
		}
		this->strategy = MapResource::STRAT_LEVEL;
	} else
		assert_not_reached_msg("Invalid strategy: " + strat);
	this->lots = json["lots"];
	this->storage = json["storage"];
	this->id = json["id"];
	this->deplete = json["deplete"];
	this->value = json["value"];

	if (json.contains("must_be_surrounded"))
		this->mustBeSurrounded = json["must_be_surrounded"];
	if (json.contains("overlay"))
		this->overlay = json["overlay"];
}

void MapMetadata::loadColors(const std::filesystem::path &path)
{
	std::ifstream stream{ path };
	unsigned char count;
	std::vector<sf::Color> colors;
	size_t totalSize = std::filesystem::file_size(path);

	stream.read(reinterpret_cast<char *>(&count), 1);
	colors.resize(count);
	for (size_t i = 0; i < count; i++) {
		stream.read(reinterpret_cast<char *>(&colors[i].b), 1);
		stream.read(reinterpret_cast<char *>(&colors[i].g), 1);
		stream.read(reinterpret_cast<char *>(&colors[i].r), 1);
		colors[i].a = 255;
	}
	this->mapColors.reserve(totalSize - stream.tellg());
	while (stream.read(reinterpret_cast<char *>(&count), 1)) {
		assert_exp(count < colors.size());
		this->mapColors.push_back(colors[count]);
	}
}

void MapMetadata::load(Mod &mod, const std::filesystem::path &path)
{
	std::ifstream streamMeta{path};
	nlohmann::json json;

	assert_msg(streamMeta, path.string());
	streamMeta >> json;
	assert_exp(json.contains("size") && json["size"].is_object());
	assert_exp(json["size"].contains("x") && json["size"]["x"].is_number_unsigned());
	assert_exp(json["size"].contains("y") && json["size"]["y"].is_number_unsigned());
	assert_exp(json.contains("map_colors") && json["map_colors"].is_string());
	assert_exp(json.contains("resources") && json["resources"].is_array());
	assert_exp(!json.contains("skirts_conc") || json["skirts"].is_object());
	assert_exp(!json.contains("speeds") || json["speeds"].is_object());
	assert_exp(json.contains("skirts") && json["skirts"].is_object());

	this->tileSize.x = json["size"]["x"];
	this->tileSize.y = json["size"]["y"];
	this->loadColors(path.parent_path() / json["map_colors"].get<std::string>());
	for (size_t i = 0; i < json["animations"].size(); i++) {
		auto &anim = json["animations"][i];

		assert_msg(anim.is_string(), "json[\"animations\"][" + std::to_string(i) + "]");
		TRY {
			mod.loadAnimations(anim, this->animations);
		} CATCH_AND_RETHROW("In key \"animations\"[" + std::to_string(i) + "]\n")
	}
	for (size_t i = 0; i < json["generators"].size(); i++) {
		auto &anim = json["generators"][i];

		assert_msg(anim.is_object(), "json[\"generators\"][" + std::to_string(i) + "]");
	}
	for (size_t i = 0; i < json["resources"].size(); i++) {
		auto &anim = json["resources"][i];

		assert_msg(anim.is_object(), "json[\"resources\"][" + std::to_string(i) + "]");

		TRY {
			MapResource res{path.parent_path(), anim};

			this->resources.emplace(res.id, res);
		} CATCH_AND_RETHROW("In key \"resources\"[" + std::to_string(i) + "]\n")
	}
	for (auto &[key, value] : json["speeds"].items()) {
		assert_msg(value.is_array(), "json[\"speeds\"][" + key + "]");
		for (size_t i = 0; i < value.size(); i++)
			assert_msg(value[i].is_number(), "json[\"speeds\"][" + key + "][" + std::to_string(i) + "]");
		this->speedMuls[key] = value.get<std::vector<float>>();
	}
	for (auto &[key, value] : json["skirts"].items()) {
		assert_msg(value.is_array(), "json[\"skirts\"][" + key + "]");
		for (size_t i = 0; i < value.size(); i++)
			assert_msg(value[i].is_number_unsigned(), "json[\"skirts\"][" + key + "][" + std::to_string(i) + "]");
		TRY {
			Vector2u size;
			auto pos = key.find('x');

			assert_exp(pos != std::string::npos);
			size.x = std::stoul(key.substr(0, pos));
			size.y = std::stoul(key.substr(pos + 1));
			assert_exp(!this->skirts.contains(size));
			this->skirts[size] = value.get<std::vector<unsigned>>();
			assert_exp(this->skirts[size].size() == size.x * size.y);
		} CATCH_AND_RETHROW("In key \"skirts\".\"" + key + "\"\n")
	}
	if (!json.contains("skirts_conc"))
		this->skirtsConcrete = this->skirts;
	else for (auto &[key, value] : json["skirts_conc"].items()) {
		assert_msg(value.is_array(), "json[\"skirts_conc\"][" + key + "]");
		for (size_t i = 0; i < value.size(); i++)
			assert_msg(value[i].is_number_unsigned(), "json[\"skirts_conc\"][" + key + "][" + std::to_string(i) + "]");
		TRY {
			Vector2u size;
			auto pos = key.find('x');

			assert_exp(pos != std::string::npos);
			size.x = std::stoul(key.substr(0, pos));
			size.y = std::stoul(key.substr(pos + 1));
			assert_exp(!this->skirtsConcrete.contains(size));
			this->skirtsConcrete[size] = value.get<std::vector<unsigned>>();
			assert_exp(this->skirtsConcrete[size].size() == size.x * size.y);
		} CATCH_AND_RETHROW("In key \"skirts_conc\".\"" + key + "\"\n")
	}
}

void LoadedMap::load(Mod &mod, const std::filesystem::path &path)
{
	std::ifstream streamMap{path / "map.json"};
	nlohmann::json json;

	assert_msg(streamMap, (path / "map.json").string());
	streamMap >> json;

	assert_exp(json.contains("size") && json["size"].is_object());
	assert_exp(json["size"].contains("x") && json["size"]["x"].is_number_unsigned());
	assert_exp(json["size"].contains("y") && json["size"]["y"].is_number_unsigned());
	assert_exp(json.contains("translate") && json["translate"].is_object());
	assert_exp(json["translate"].contains("x") && json["translate"]["x"].is_number_unsigned());
	assert_exp(json["translate"].contains("y") && json["translate"]["y"].is_number_unsigned());
	assert_exp(json.contains("starts") && json["starts"].is_array());
	assert_exp(json.contains("objects") && json["objects"].is_array());
	assert_exp(json.contains("tileset") && json["tileset"].is_string());

	this->grid.gridSize.x = json["size"]["x"];
	this->grid.gridSize.y = json["size"]["y"];
	this->grid.translate.x = json["translate"]["x"];
	this->grid.translate.y = json["translate"]["y"];
	for (size_t i = 0; i < json["starts"].size(); i++) {
		auto &v = json["starts"][i];

		assert_msg(v.contains("x") && v["x"].is_number_unsigned(), "json[\"starts\"][" + std::to_string(i) + "]");
		assert_msg(v.contains("y") && v["y"].is_number_unsigned(), "json[\"starts\"][" + std::to_string(i) + "]");
		this->startAreas.emplace_back(v["x"].get<unsigned>(), v["y"].get<unsigned>());
	}
	this->grid.grid.resize(this->grid.gridSize.x * this->grid.gridSize.y);
	this->originalIndices.resize(this->grid.gridSize.x * this->grid.gridSize.y);
	this->usedSpaces.resize(MAX_TEAM_COUNT);
	for (auto &s : this->usedSpaces)
		s.resize(this->grid.gridSize.x * this->grid.gridSize.y, 0);
	this->minimap.resize(this->grid.gridSize);

	std::string tileset = json["tileset"].get<std::string>();

	TRY {
		this->metadata.load(mod, path / tileset / "metadata.json");
	} CATCH_AND_RETHROW("While loading map metadata " + (path / tileset / "metadata.json").string() + "\n")
	this->grid.tileSize = this->metadata.tileSize;
	assert_exp(this->renderCache.resize({
		this->grid.tileSize.x * this->grid.gridSize.x,
		this->grid.tileSize.y * this->grid.gridSize.y
	}));
	assert_exp(this->overlayCache.resize({
		this->grid.tileSize.x * this->grid.gridSize.x,
		this->grid.tileSize.y * this->grid.gridSize.y
	}));
	assert_exp(this->tileSet.loadFromFile(path / tileset / "tilesheet.png"));

	std::filesystem::path attributesPath = path / tileset / "tileattrs.dat";
	size_t attributesSize = std::filesystem::file_size(attributesPath);
	auto tileSetSize = this->tileSet.getSize();

	assert_exp(tileSetSize.x % this->grid.tileSize.x == 0);
	assert_exp(tileSetSize.y % this->grid.tileSize.y == 0);
	assert_exp(attributesSize / 4 == (tileSetSize.x / this->grid.tileSize.x) * (tileSetSize.y / this->grid.tileSize.y));

	std::ifstream streamTiles{path / "tiles.dat", std::fstream::binary};

	assert_exp(streamTiles);
	assert_exp(streamTiles.read(reinterpret_cast<char *>(this->originalIndices.data()), this->originalIndices.size() * sizeof(*this->originalIndices.data())));
	this->displayedIndices = this->originalIndices;

	std::ifstream streamAttributes{attributesPath, std::fstream::binary};
	std::vector<uint32_t> attributes;

	attributes.resize(attributesSize / 4);
	assert_exp(streamAttributes);
	assert_exp(streamAttributes.read(reinterpret_cast<char *>(attributes.data()), attributes.size() * sizeof(*attributes.data())));

	for (size_t i = 0; i < this->grid.grid.size(); i++) {
		this->grid.grid[i] = attributes[this->originalIndices[i] & 0xFFFFFF] | (this->originalIndices[i] & 0xFF000000);
		this->displayedIndices[i] &= 0xFFFFFF;
	}
	this->buildCache();

	for (auto &jobj : json["objects"]) {
		ObjectParam param;

		assert_exp(jobj.contains("type") && jobj["type"].is_string());
		assert_exp(jobj.contains("x") && jobj["x"].is_number());
		assert_exp(jobj.contains("y") && jobj["y"].is_number());

		param.type = RESOURCE(mod.getName(), jobj["type"]);
		param.pos = { jobj["x"], jobj["y"] };
		this->objects.push_back(param);
	}

	this->grid.pathFindingGrid.gridSize = this->grid.gridSize;
	this->grid.pathFindingGrid.grid.resize(this->grid.pathFindingGrid.gridSize.x * this->grid.pathFindingGrid.gridSize.y);
	for (size_t i = 0; i < this->grid.grid.size(); i++)
		this->grid.pathFindingGrid.grid[i] = this->grid.grid[i] & GRIDMASK_PATHFINDING;
	this->grid.pathFindingGrid.gridImage.resize(this->grid.pathFindingGrid.gridSize, Color::Transparent);
	for (unsigned y = 0; y < this->grid.pathFindingGrid.gridSize.y; y++)
		for (unsigned x = 0; x < this->grid.pathFindingGrid.gridSize.x; x++)
			this->grid.pathFindingGrid.gridImage.setPixel({x, y}, __getPFDebugColor(this->grid.pathFindingGrid.grid[x + y * this->grid.pathFindingGrid.gridSize.x]));
	this->grid.pathFindingGrid.textureOutOfSync = true;
	this->grid.pathFindingGrid.usedSpaces.resize(MAX_TEAM_COUNT);
	for (auto &s : this->grid.pathFindingGrid.usedSpaces)
		s.resize(this->grid.pathFindingGrid.gridSize.x * this->grid.pathFindingGrid.gridSize.y, 0);


	this->pathFindingGrid.gridSize = {
		this->grid.gridSize.x * this->grid.tileSize.x,
		this->grid.gridSize.y * this->grid.tileSize.y
	};
	this->pathFindingGrid.grid.resize(this->pathFindingGrid.gridSize.x * this->pathFindingGrid.gridSize.y);
	for (size_t i = 0; i < this->pathFindingGrid.gridSize.x * this->pathFindingGrid.gridSize.y; i++) {
		size_t x = i % this->pathFindingGrid.gridSize.x / this->grid.tileSize.x;
		size_t y = i / this->pathFindingGrid.gridSize.x / this->grid.tileSize.y;

		this->pathFindingGrid.grid[i] = this->grid.grid[x + y * this->grid.gridSize.x] & GRIDMASK_PATHFINDING;
	}
	this->pathFindingGrid.gridImage.resize(this->pathFindingGrid.gridSize, Color::Transparent);
	for (unsigned y = 0; y < this->pathFindingGrid.gridSize.y; y++)
		for (unsigned x = 0; x < this->pathFindingGrid.gridSize.x; x++)
			this->pathFindingGrid.gridImage.setPixel({x, y}, __getPFDebugColor(this->pathFindingGrid.grid[x + y * this->pathFindingGrid.gridSize.x]));
	this->pathFindingGrid.usedSpaces.resize(MAX_TEAM_COUNT);
	for (auto &s : this->pathFindingGrid.usedSpaces)
		s.resize(static_cast<size_t>(this->pathFindingGrid.gridSize.x) * this->pathFindingGrid.gridSize.y, 0);
	this->pathFindingGrid.textureOutOfSync = true;
}

void LoadedMap::spawnObjects(size_t faction)
{
	this->neutral = faction;
	for (auto &obj : this->objects)
		this->manager->spawnObject(NEUTRAL_OWNER, obj.pos, "", obj.type);
	this->objects.clear();
}

void LoadedMap::buildCache()
{
	this->renderCache.clear(sf::Color::Transparent);
	this->overlayCache.clear(sf::Color::Transparent);
	for (unsigned y = 0; y < this->grid.gridSize.y; y++)
		for (unsigned x = 0; x < this->grid.gridSize.x; x++)
			this->refreshTile(x, y, false, false);
	this->renderCache.display();
	this->overlayCache.display();
}

#define HAS_RESOURCE(x_, y_) ((x_) >= this->grid.gridSize.x || (y_) >= this->grid.gridSize.y ? true : GRID_RESOURCE_TYPE(this->grid.grid[(x_) + (y_) * this->grid.gridSize.x]) != 0)
uint32_t LoadedMap::getResourceTile(const MapResource &r, unsigned x, unsigned y, uint32_t old, bool reload) const
{
	uint32_t index;

	switch (r.strategy) {
	case MapResource::STRAT_RANDOM:
		if (!reload || std::ranges::find(r.tiles, old) == r.tiles.end())
			return r.tiles[game->gameRandom() % r.tiles.size()];
		return old;
	case MapResource::STRAT_LEVEL: {
		unsigned count = GRID_RESOURCE_COUNT(this->grid.grid[x + y * this->grid.gridSize.x]);
		unsigned frame = 0;

		if (r.levels.size() > 1) {
			unsigned maxCount = r.lots > 1 ? r.lots - 1 : 1;

			if (count > maxCount)
				count = maxCount;
			frame = count * (r.levels.size() - 1) / maxCount;
		}

		auto &variants = r.levels[frame];

		return variants[(x + y) % variants.size()];
	}
	case MapResource::STRAT_CONNECTED:
		index = 0;
		index |= HAS_RESOURCE(x - 1, y + 1) << 0;
		index |= HAS_RESOURCE(x,     y + 1) << 1;
		index |= HAS_RESOURCE(x + 1, y + 1) << 2;
		index |= HAS_RESOURCE(x - 1, y)     << 3;
		index |= HAS_RESOURCE(x + 1, y)     << 4;
		index |= HAS_RESOURCE(x - 1, y - 1) << 5;
		index |= HAS_RESOURCE(x,     y - 1) << 6;
		index |= HAS_RESOURCE(x + 1, y - 1) << 7;
		return r.tiles[index];
	default:
		return old;
	}
}
#undef HAS_RESOURCE

void LoadedMap::refreshTile(unsigned int x, unsigned int y, bool commit, bool reload)
{
	auto textureSize = this->tileSet.getSize();
	uint32_t &index = this->displayedIndices[x + y * this->grid.gridSize.x];
	uint32_t old = index;
	size_t attrs = this->grid.grid[x + y * this->grid.gridSize.x];
	unsigned res = GRID_RESOURCE_TYPE(attrs);

	index = this->originalIndices[x + y * this->grid.gridSize.x] & 0xFFFFFF;
	textureSize.x /= this->grid.tileSize.x;
	this->sprite.setPosition({
		static_cast<float>(x * this->grid.tileSize.x),
		static_cast<float>(y * this->grid.tileSize.y)
	});

	uint32_t terrain = index;
	bool overlay = false;

	if (res != 0) {
		assert_exp(this->metadata.resources.contains(res));

		auto &r = this->metadata.resources.at(res);

		index = getResourceTile(r, x, y, old, reload);
		overlay = r.overlay;
	}
	this->sprite.setTextureRect({
		sf::Vector2i(
			(overlay ? terrain : index) % textureSize.x * this->grid.tileSize.x,
			(overlay ? terrain : index) / textureSize.x * this->grid.tileSize.y
		),
		sf::Vector2i(this->grid.tileSize)
	});
	this->renderCache.draw(this->sprite);

	sf::RectangleShape clearRect{sf::Vector2f(this->grid.tileSize)};

	clearRect.setPosition({
		static_cast<float>(x * this->grid.tileSize.x),
		static_cast<float>(y * this->grid.tileSize.y)
	});
	clearRect.setFillColor(sf::Color::Transparent);
	this->overlayCache.draw(clearRect, sf::BlendNone);
	if (overlay) {
		this->sprite.setTextureRect({
			sf::Vector2i(
				index % textureSize.x * this->grid.tileSize.x,
				index / textureSize.x * this->grid.tileSize.y
			),
			sf::Vector2i(this->grid.tileSize)
		});
		this->overlayCache.draw(this->sprite);
	}
	this->minimap.setPixel({x, y}, this->metadata.mapColors[index]);
	if (index != old && reload) {
		if (x != 0 && y != 0)
			this->refreshTile(x - 1, y - 1, false, true);
		if (x != 0)
			this->refreshTile(x - 1, y, false, true);
		if (x != 0 && y < this->grid.gridSize.y - 1)
			this->refreshTile(x - 1, y + 1, false, true);
		if (y != 0)
			this->refreshTile(x, y - 1, false, true);
		if (x != 0 && y < this->grid.gridSize.y - 1)
			this->refreshTile(x, y + 1, false, true);
		if (x != this->grid.gridSize.x - 1 && y != 0)
			this->refreshTile(x + 1, y - 1, false, true);
		if (x != this->grid.gridSize.x - 1)
			this->refreshTile(x + 1, y, false, true);
		if (x != this->grid.gridSize.x - 1 && y < this->grid.gridSize.y - 1)
			this->refreshTile(x + 1, y + 1, false, true);
	}
	if (commit) {
		this->renderCache.display();
		this->overlayCache.display();
	}
}

float LoadedMap::getSpeedMul(const std::vector<std::string> &tags, unsigned terrain) const
{
	for (auto &tag : tags) {
		auto it = this->metadata.speedMuls.find(tag);

		if (it == this->metadata.speedMuls.end())
			continue;
		if (terrain >= it->second.size())
			break;
		return it->second[terrain];
	}
	return 1.f;
}

sf::Image LoadedMap::renderDetailedPreview(const std::string &relPath)
{
	LoadedMap map;
	std::pair<Mod *, std::filesystem::path> path = game->modManager.getPath(relPath);

	map.load(*path.first, path.second);
	map.buildCache();

	sf::Image preview = map.renderCache.getTexture().copyToImage();
	sf::Image overlays = map.overlayCache.getTexture().copyToImage();

	assert_exp(preview.copy(overlays, {0, 0}, {}, true));
	return preview;
}

void MapResource::pushUserType(sol::state &state)
{
	state.new_enum<Strategy>("MapResource_Strategy", {
		{"RANDOM",    STRAT_RANDOM},
		{"CONNECTED", STRAT_CONNECTED},
		{"LEVEL",     STRAT_LEVEL},
	});

	sol::usertype<MapResource> type = state.new_usertype<MapResource>("MapResource");

	type["strategy"] = &MapResource::strategy;
	type["tiles"] = &MapResource::tiles;
	type["lots"] = &MapResource::lots;
	type["storage"] = &MapResource::storage;
	type["id"] = &MapResource::id;
	type["deplete"] = &MapResource::deplete;
	type["value"] = &MapResource::value;
	type["must_be_surrounded"] = &MapResource::mustBeSurrounded;
	type["overlay"] = &MapResource::overlay;
	type["levels"] = &MapResource::levels;
}

void MapState::Quad::pushUserType(sol::state &state)
{
	sol::usertype<Quad> type = state.new_usertype<Quad>("MapState_Quad");

	type["pt1"] = &Quad::pt1;
	type["pt2"] = &Quad::pt2;
	type["pt3"] = &Quad::pt3;
	type["pt4"] = &Quad::pt4;
}

void MapState::pushUserType(sol::state &state)
{
	Quad::pushUserType(state);

	sol::usertype<MapState> type = state.new_usertype<MapState>("MapState");

	type["tile_size"] = &MapState::tileSize;
	type["grid_size"] = &MapState::gridSize;
	type["translate"] = &MapState::translate;
	type["clamped_position"] = [](const MapState &self, const Quad &abs) {
		Vector2i topLeft;
		Vector2i bottomRight;

		self.clampedPosition(abs, topLeft, bottomRight);
		return std::make_tuple(topLeft, bottomRight);
	};
	type["update_placement_grid"] = sol::overload(
		sol::resolve<void(const Vector2i &, unsigned, int)>(&MapState::updatePlacementGrid),
		sol::resolve<void(const Quad &, unsigned, int)>(&MapState::updatePlacementGrid)
	);
	type["reset_grid_bits"] = sol::overload(
		sol::resolve<void(const Vector2i &, uint32_t)>(&MapState::resetGridBits),
		sol::resolve<void(const Quad &, uint32_t)>(&MapState::resetGridBits)
	);
	type["set_grid_bits"] = sol::overload(
		sol::resolve<void(const Vector2i &, uint32_t)>(&MapState::setGridBits),
		sol::resolve<void(const Quad &, uint32_t)>(&MapState::setGridBits)
	);
	type["has_any_grid_bits"] = &MapState::hasAnyGridBits;
	type["has_all_grid_bits"] = &MapState::hasAllGridBits;
	type["has_exactly_some_grid_bits"] = &MapState::hasExactlySomeGridBits;
	type["any_has_any_grid_bits"] = &MapState::anyHasAnyGridBits;
	type["any_has_all_grid_bits"] = &MapState::anyHasAllGridBits;
	type["any_has_exactly_some_grid_bits"] = &MapState::anyHasExactlySomeGridBits;
	type["all_has_any_grid_bits"] = &MapState::allHasAnyGridBits;
	type["all_has_all_grid_bits"] = &MapState::allHasAllGridBits;
	type["all_has_exactly_some_grid_bits"] = &MapState::allHasExactlySomeGridBits;
	type["abs_to_tile_coord"] = &MapState::absToTileCoord;
	type["abs_to_rel_coord"] = &MapState::absToRelCoord;
	type["rel_coord_to_abs"] = &MapState::relCoordToAbs;
	type["index_to_rel_pos"] = &MapState::indexToRelPos;
	type["top_left_coord_to_abs"] = sol::overload(
		sol::resolve<Vector2i(const Vector2i &) const>(&MapState::topLeftCoordToAbs),
		sol::resolve<Vector2i(size_t) const>(&MapState::topLeftCoordToAbs)
	);
	type["tile_coord_to_abs"] = sol::overload(
		sol::resolve<MapState::Quad(const Vector2i &) const>(&MapState::tileCoordToAbs),
		sol::resolve<MapState::Quad(size_t) const>(&MapState::tileCoordToAbs)
	);
	// NOTE: grid, pathFindingGrid and placementGrid are raw internal bit
	// arrays (packed collision/placement data) that aren't exposed directly,
	// same reasoning as GameObject::getTileData().
}

void MapInfo::load(const Mod &mod, const std::filesystem::path &path)
{
	std::ifstream streamMap{path / "map.json"};
	nlohmann::json json;

	assert_msg(streamMap, (path / "map.json").string());
	streamMap >> json;

	assert_exp(json.contains("name") && json["name"].is_string());
	assert_exp(json.contains("origin") && json["origin"].is_string());
	assert_exp(json.contains("author") && json["author"].is_string());
	assert_exp(json.contains("size") && json["size"].is_object());
	assert_exp(json["size"].contains("x") && json["size"]["x"].is_number_unsigned());
	assert_exp(json["size"].contains("y") && json["size"]["y"].is_number_unsigned());

	this->name = json["name"];
	this->origin = json["origin"];
	this->author = json["author"];
	this->gridSize.x = json["size"]["x"];
	this->gridSize.y = json["size"]["y"];
	for (size_t i = 0; i < json["starts"].size(); i++) {
		auto &v = json["starts"][i];

		assert_msg(v.contains("x") && v["x"].is_number_unsigned(), "json[\"starts\"][" + std::to_string(i) + "]");
		assert_msg(v.contains("y") && v["y"].is_number_unsigned(), "json[\"starts\"][" + std::to_string(i) + "]");
		this->startAreas.emplace_back(v["x"].get<unsigned>(), v["y"].get<unsigned>());
	}
	assert_exp(this->preview.loadFromFile(path / "preview.png"));

	std::string tileset = json["tileset"].get<std::string>();
	std::filesystem::path p1 = path / tileset / "metadata.json";
	std::ifstream streamMeta{p1};
	nlohmann::json json1;

	assert_msg(streamMeta, p1.string());
	streamMeta >> json1;
	assert_exp(json1.contains("size") && json1["size"].is_object());
	assert_exp(json1["size"].contains("x") && json1["size"]["x"].is_number_unsigned());
	assert_exp(json1["size"].contains("y") && json1["size"]["y"].is_number_unsigned());
	assert_exp(json1.contains("faction") && json1["faction"].is_string());

	this->faction = RESOURCE(mod.getName(), json1["faction"]);
	this->tileSize.x = json1["size"]["x"];
	this->tileSize.y = json1["size"]["y"];
}

void MapInfo::load(const std::string &relPath)
{
	std::pair<Mod *, std::filesystem::path> path = game->modManager.getPath(relPath);

	this->load(*path.first, path.second);
	this->path = relPath;
}

uint32_t LoadedMap::computeChecksum(const std::string &relPath, uint32_t crc)
{
	std::pair<Mod *, std::filesystem::path> path = game->modManager.getPath(relPath);
	std::ifstream streamMap{path.second / "map.json"};
	nlohmann::json json;

	assert_msg(streamMap, (path.second / "map.json").string());
	streamMap >> json;
	assert_exp(json.contains("tileset") && json["tileset"].is_string());

	std::filesystem::path tileset = path.second / json["tileset"].get<std::string>();

	crc = crc32File(path.second / "map.json", crc, true);
	crc = crc32File(path.second / "tiles.dat", crc, false);
	crc = crc32File(tileset / "metadata.json", crc, true);
	crc = crc32File(tileset / "tileattrs.dat", crc, false);

	std::ifstream streamMeta{tileset / "metadata.json"};
	nlohmann::json metadata;
	std::set<std::filesystem::path> tiles;

	assert_msg(streamMeta, (tileset / "metadata.json").string());
	streamMeta >> metadata;
	if (metadata.contains("resources") && metadata["resources"].is_array())
		for (auto &res : metadata["resources"])
			if (res.is_object() && res.contains("tiles") && res["tiles"].is_string())
				tiles.insert(tileset / res["tiles"].get<std::string>());
	for (const auto &tile : tiles)
		crc = crc32File(tile, crc, false);
	return crc;
}
