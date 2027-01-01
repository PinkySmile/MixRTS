//
// Created for the MixRTS test target.
//
// Shared path finding tests. This file is not compiled on its own: an
// algorithm-specific source file defines PATHFINDING_COMPUTE_PATH (the
// function under test) and PATHFINDING_TEST_SUITE, then includes this file.
//
// Each test builds a small PathFindingGrid, places terrain features and
// objects on it, then checks that the returned path is valid. Optimality is
// not checked: a path only has to stay on passable tiles, follow the
// 8-connected movement the engine uses, and reach the destination when that
// destination is reachable.
//

#include <cmath>
#include <cstdint>
#include <queue>
#include <sstream>
#include <string>
#include <vector>
#include <gtest/gtest.h>
#include "Data/FindPath.hpp"
#include "Data/GridMask.hpp"
#include "Data/Map.hpp"

#ifndef PATHFINDING_COMPUTE_PATH
#error "Define PATHFINDING_COMPUTE_PATH to the path finding function under test"
#endif
#ifndef PATHFINDING_TEST_SUITE
#error "Define PATHFINDING_TEST_SUITE to the GoogleTest suite name"
#endif

#define PF_TEST(test_name) TEST(PATHFINDING_TEST_SUITE, test_name)

namespace {

constexpr uint32_t LAND_PASS =
	GRIDMASK_INFANTRY_CAN_PASS | GRIDMASK_VEHICLES_CAN_PASS;
constexpr uint32_t ALL_LAND_AND_WORM =
	LAND_PASS | GRIDMASK_WORM_CAN_PASS;
constexpr float UNIT_TILE_PENALTY = 1000.f;

struct PathTestContext {
	const PathFindingGrid *grid = nullptr;
	uint32_t mask = LAND_PASS;
	Vector2u hitBoxSize{1, 1};
	Vector2i dest{0, 0};
	size_t team = 0;
	bool stackable = false;
	bool canCrush = false;
};

int signum(int value)
{
	return (value > 0) - (value < 0);
}

pfGridType &tileAt(PathFindingGrid &grid, Vector2i pos)
{
	return grid.grid[pos.x + pos.y * static_cast<int>(grid.gridSize.x)];
}

bool inGrid(const PathFindingGrid &grid, Vector2i pos)
{
	return pos.x >= 0 && pos.y >= 0 &&
		pos.x < static_cast<int>(grid.gridSize.x) &&
		pos.y < static_cast<int>(grid.gridSize.y);
}

PathFindingGrid makeGrid(unsigned width, unsigned height, uint32_t fillMask)
{
	PathFindingGrid grid;

	grid.textureOutOfSync = true;
	grid.gridSize = {width, height};
	grid.grid.assign(static_cast<size_t>(width) * height, fillMask);
	grid.gridImage.resize(grid.gridSize, Color::Transparent);
	grid.usedSpaces.resize(MAX_TEAM_COUNT);
	for (auto &spaces : grid.usedSpaces)
		spaces.assign(static_cast<size_t>(width) * height, 0);
	return grid;
}

void setTerrain(PathFindingGrid &grid, Vector2i pos, uint32_t mask)
{
	pfGridType &tile = tileAt(grid, pos);

	tile = (tile & ~GRIDMASK_PATHFINDING) | (mask & GRIDMASK_PATHFINDING);
}

void fillRect(PathFindingGrid &grid, Vector2i topLeft, Vector2u size, uint32_t mask)
{
	for (unsigned y = 0; y < size.y; y++)
		for (unsigned x = 0; x < size.x; x++)
			setTerrain(grid, topLeft + Vector2i{static_cast<int>(x), static_cast<int>(y)}, mask);
}

void occupyTile(PathFindingGrid &grid, Vector2i pos, size_t team)
{
	unsigned index = pos.x + pos.y * grid.gridSize.x;

	grid.usedSpaces[team][index]++;
}

void placeStaticBuilding(PathFindingGrid &grid, Vector2i topLeft, Vector2u size, size_t team = 0)
{
	for (unsigned y = 0; y < size.y; y++)
		for (unsigned x = 0; x < size.x; x++) {
			Vector2i pos = topLeft + Vector2i{static_cast<int>(x), static_cast<int>(y)};

			PFGRIDMASK_ADD_UNIT(grid, pos.x, pos.y, 0);
			PFGRIDMASK_ADD_STATIC(grid, pos.x, pos.y);
			PFGRIDMASK_ADD_NON_CRUSHABLE(grid, pos.x, pos.y);
			occupyTile(grid, pos, team);
		}
}

void placeVehicle(PathFindingGrid &grid, Vector2i pos, size_t team = 0)
{
	PFGRIDMASK_ADD_UNIT(grid, pos.x, pos.y, 0);
	PFGRIDMASK_ADD_NON_CRUSHABLE(grid, pos.x, pos.y);
	occupyTile(grid, pos, team);
}

void placeInfantry(PathFindingGrid &grid, Vector2i pos, size_t team = 0)
{
	PFFreeMask slot = PFGRIDMASK_FIND_FREE_SLOT(grid, pos.x, pos.y);

	PFGRIDMASK_ADD_UNIT(grid, pos.x, pos.y, slot);
	occupyTile(grid, pos, team);
}

//! Same hard-block rules as GameObject::IsPathObstructedStatic, without the
//! ignore-object special cases: out of bounds, missing pass flags, or a
//! static object on any tile of the hitbox.
bool isObstructed(Vector2i p, void *ctx)
{
	auto *octx = static_cast<PathTestContext *>(ctx);

	if (p.x < 0 || p.y < 0)
		return true;
	if (p.x + static_cast<int>(octx->hitBoxSize.x) > static_cast<int>(octx->grid->gridSize.x))
		return true;
	if (p.y + static_cast<int>(octx->hitBoxSize.y) > static_cast<int>(octx->grid->gridSize.y))
		return true;
	for (unsigned y = 0; y < octx->hitBoxSize.y; y++)
		for (unsigned x = 0; x < octx->hitBoxSize.x; x++) {
			auto attrs = octx->grid->grid[(p.x + x) + (p.y + y) * octx->grid->gridSize.x];

			if (!(attrs & octx->mask) || PFGRIDMASK_IS_STATIC(attrs))
				return true;
		}
	return false;
}

//! Same occupancy costs as GameObject::GetTileCostMovableUnits: units do not
//! hard-block a tile, they only make it more expensive.
float getTileCost(Vector2i p, void *ctx)
{
	auto *octx = static_cast<PathTestContext *>(ctx);
	float cost = 0;

	for (unsigned y = 0; y < octx->hitBoxSize.y; y++)
		for (unsigned x = 0; x < octx->hitBoxSize.x; x++) {
			auto index = (p.x + x) + (p.y + y) * octx->grid->gridSize.x;
			auto attrs = octx->grid->grid[index];
			auto stackCount = PFGRIDMASK_STACK_COUNT(attrs);
			bool occupied = false;

			if (!octx->grid->usedSpaces[octx->team][index])
				for (size_t i = 0; i < MAX_TEAM_COUNT; i++) {
					if (i == octx->team)
						continue;
					if (octx->grid->usedSpaces[i][index]) {
						occupied = true;
						break;
					}
				}
			if (occupied && octx->canCrush) {
				if (PFGRIDMASK_GET_NON_CRUSHABLE(attrs) != 0)
					cost += UNIT_TILE_PENALTY;
			} else if (!octx->stackable) {
				if (stackCount != 0 || PFGRIDMASK_FREE_NB(attrs) != 0)
					cost += UNIT_TILE_PENALTY;
			} else if (PFGRIDMASK_FREE_NB(attrs) != 0 || stackCount >= PATHFINDING_STACK_LIMIT) {
				cost += UNIT_TILE_PENALTY;
			}
		}
	return cost;
}

std::string formatPos(Vector2i pos)
{
	std::ostringstream out;

	out << "(" << pos.x << ", " << pos.y << ")";
	return out.str();
}

std::string formatPath(const std::vector<Vector2i> &path)
{
	std::ostringstream out;

	out << "[";
	for (size_t i = 0; i < path.size(); i++) {
		if (i)
			out << ", ";
		out << formatPos(path[i]);
	}
	out << "]";
	return out.str();
}

//! True when \a to is a straight 8-connected walk from \a from, in multiples
//! of \a step. Compressed waypoints produced by the engine always look like
//! this: several identical steps in one of the eight directions.
bool isStraightWalk(Vector2i from, Vector2i to, Vector2u step)
{
	Vector2i delta = to - from;

	if (delta.x == 0 && delta.y == 0)
		return false;
	if (step.x == 0 || step.y == 0)
		return false;
	if (delta.x % static_cast<int>(step.x) != 0 || delta.y % static_cast<int>(step.y) != 0)
		return false;

	int sx = delta.x / static_cast<int>(step.x);
	int sy = delta.y / static_cast<int>(step.y);

	return sx == 0 || sy == 0 || std::abs(sx) == std::abs(sy);
}

Vector2i walkStep(Vector2i from, Vector2i to, Vector2u step)
{
	Vector2i delta = to - from;

	return {
		signum(delta.x) * static_cast<int>(step.x),
		signum(delta.y) * static_cast<int>(step.y)
	};
}

//! Destination is applicable when the same obstruction and step rules used
//! by the path finder can actually reach it from the start.
bool isReachable(Vector2i start, Vector2i dest, Vector2u step, PathTestContext &ctx)
{
	if (start == dest)
		return true;

	std::queue<Vector2i> open;
	std::vector<char> seen(ctx.grid->gridSize.x * ctx.grid->gridSize.y, 0);
	auto mark = [&](Vector2i pos) {
		if (!inGrid(*ctx.grid, pos))
			return false;
		char &flag = seen[pos.x + pos.y * ctx.grid->gridSize.x];

		if (flag)
			return false;
		flag = 1;
		return true;
	};

	if (!mark(start) && start != dest)
		return false;
	open.push(start);
	while (!open.empty()) {
		Vector2i current = open.front();

		open.pop();
		if (current == dest)
			return true;

		const Vector2i neighbors[] = {
			{current.x - static_cast<int>(step.x), current.y - static_cast<int>(step.y)},
			{current.x - static_cast<int>(step.x), current.y},
			{current.x - static_cast<int>(step.x), current.y + static_cast<int>(step.y)},
			{current.x, current.y - static_cast<int>(step.y)},
			{current.x, current.y + static_cast<int>(step.y)},
			{current.x + static_cast<int>(step.x), current.y - static_cast<int>(step.y)},
			{current.x + static_cast<int>(step.x), current.y},
			{current.x + static_cast<int>(step.x), current.y + static_cast<int>(step.y)}
		};

		for (Vector2i neighbor : neighbors) {
			if (isObstructed(neighbor, &ctx))
				continue;
			if (!mark(neighbor))
				continue;
			open.push(neighbor);
		}
	}
	return false;
}

void expectValidPath(
	const PathFindingGrid &grid,
	Vector2i start,
	Vector2i dest,
	Vector2u step,
	PathTestContext &ctx,
	const std::vector<Vector2i> &path
)
{
	Vector2i pos = start;
	bool destReachable = isReachable(start, dest, step, ctx);

	if (start == dest) {
		EXPECT_TRUE(path.empty()) << "Already at the destination, path was " << formatPath(path);
		return;
	}

	// The engine stores the path in reverse: destination (or fallback) first,
	// first step last, start omitted.
	for (auto it = path.rbegin(); it != path.rend(); ++it) {
		Vector2i waypoint = *it;

		ASSERT_TRUE(isStraightWalk(pos, waypoint, step))
			<< "Waypoint " << formatPos(waypoint) << " is not a straight walk from "
			<< formatPos(pos) << " with step " << formatPos({static_cast<int>(step.x), static_cast<int>(step.y)})
			<< "; path " << formatPath(path);

		Vector2i stride = walkStep(pos, waypoint, step);

		while (pos != waypoint) {
			pos += stride;
			EXPECT_FALSE(isObstructed(pos, &ctx))
				<< "Path entered obstructed tile " << formatPos(pos)
				<< "; path " << formatPath(path);
			ASSERT_TRUE(inGrid(grid, pos))
				<< "Path left the grid at " << formatPos(pos);
		}
	}

	if (destReachable) {
		ASSERT_FALSE(path.empty()) << "Destination " << formatPos(dest)
			<< " is reachable from " << formatPos(start) << " but the path is empty";
		EXPECT_EQ(path.front(), dest)
			<< "Destination is reachable, path should end there; path " << formatPath(path);
		EXPECT_EQ(pos, dest);
	} else if (!path.empty()) {
		EXPECT_FALSE(isObstructed(path.front(), &ctx))
			<< "Fallback path ended on an obstructed tile " << formatPos(path.front());
		EXPECT_NE(path.front(), dest)
			<< "Destination is not reachable, path must not claim to arrive there";
	}
}

std::vector<Vector2i> computePath(
	PathFindingGrid &grid,
	Vector2i start,
	Vector2i dest,
	PathTestContext ctx,
	Vector2u step = {1, 1}
)
{
	std::vector<Vector2i> path;

	ctx.grid = &grid;
	ctx.dest = dest;
	PATHFINDING_COMPUTE_PATH(grid, start, dest, step, isObstructed, getTileCost, &ctx, path);
	expectValidPath(grid, start, dest, step, ctx, path);
	return path;
}

PathTestContext vehicleCtx()
{
	PathTestContext ctx;

	ctx.mask = GRIDMASK_VEHICLES_CAN_PASS;
	ctx.stackable = false;
	ctx.canCrush = true;
	return ctx;
}

PathTestContext infantryCtx()
{
	PathTestContext ctx;

	ctx.mask = GRIDMASK_INFANTRY_CAN_PASS;
	ctx.stackable = true;
	ctx.canCrush = false;
	return ctx;
}

PathTestContext shipCtx()
{
	PathTestContext ctx;

	ctx.mask = GRIDMASK_SHIP_CAN_PASS;
	ctx.stackable = false;
	ctx.canCrush = false;
	return ctx;
}

PathTestContext wormCtx()
{
	PathTestContext ctx;

	ctx.mask = GRIDMASK_WORM_CAN_PASS;
	ctx.stackable = false;
	ctx.canCrush = false;
	return ctx;
}

} // namespace

PF_TEST(OpenLandGridReachesDestination)
{
	PathFindingGrid grid = makeGrid(8, 8, LAND_PASS);

	computePath(grid, {0, 0}, {7, 7}, vehicleCtx());
}

PF_TEST(AlreadyAtDestinationReturnsEmptyPath)
{
	PathFindingGrid grid = makeGrid(5, 5, LAND_PASS);

	computePath(grid, {2, 2}, {2, 2}, vehicleCtx());
}

PF_TEST(HorizontalAndVerticalMoves)
{
	PathFindingGrid grid = makeGrid(6, 6, LAND_PASS);

	computePath(grid, {1, 2}, {4, 2}, vehicleCtx());
	computePath(grid, {3, 0}, {3, 5}, infantryCtx());
}

PF_TEST(DiagonalMoveAcrossOpenGround)
{
	PathFindingGrid grid = makeGrid(6, 6, LAND_PASS);

	computePath(grid, {0, 0}, {5, 5}, vehicleCtx());
}

PF_TEST(WallWithGapForcesDetour)
{
	PathFindingGrid grid = makeGrid(7, 7, LAND_PASS);

	fillRect(grid, {3, 0}, {1, 6}, 0);
	computePath(grid, {1, 1}, {5, 1}, vehicleCtx());
}

PF_TEST(WaterBlocksVehiclesButNotShips)
{
	PathFindingGrid grid = makeGrid(8, 5, LAND_PASS);

	fillRect(grid, {3, 0}, {2, 5}, GRIDMASK_SHIP_CAN_PASS);
	computePath(grid, {0, 2}, {7, 2}, vehicleCtx());
	computePath(grid, {3, 2}, {4, 2}, shipCtx());
}

PF_TEST(InfantryCanUseTilesVehiclesCannot)
{
	PathFindingGrid grid = makeGrid(7, 5, LAND_PASS);

	fillRect(grid, {3, 0}, {1, 4}, GRIDMASK_INFANTRY_CAN_PASS);
	setTerrain(grid, {3, 4}, LAND_PASS);
	computePath(grid, {1, 1}, {5, 1}, vehicleCtx());
	computePath(grid, {1, 1}, {5, 1}, infantryCtx());
}

PF_TEST(SandwormUsesWormPassFlag)
{
	PathFindingGrid grid = makeGrid(6, 6, LAND_PASS);

	fillRect(grid, {2, 0}, {2, 6}, GRIDMASK_WORM_CAN_PASS);
	computePath(grid, {0, 3}, {5, 3}, vehicleCtx());
	computePath(grid, {2, 3}, {3, 3}, wormCtx());
}

PF_TEST(StaticBuildingBlocksAndForcesDetour)
{
	PathFindingGrid grid = makeGrid(8, 8, LAND_PASS);

	placeStaticBuilding(grid, {3, 2}, {2, 3});
	computePath(grid, {1, 3}, {6, 3}, vehicleCtx());
}

PF_TEST(SeveralBuildingsLeaveAValidCorridor)
{
	PathFindingGrid grid = makeGrid(10, 8, LAND_PASS);

	placeStaticBuilding(grid, {2, 0}, {2, 3});
	placeStaticBuilding(grid, {2, 5}, {2, 3});
	placeStaticBuilding(grid, {6, 2}, {2, 4});
	computePath(grid, {0, 4}, {9, 4}, vehicleCtx());
}

PF_TEST(FullyEnclosedDestinationYieldsAValidFallbackPath)
{
	PathFindingGrid grid = makeGrid(7, 7, LAND_PASS);

	fillRect(grid, {3, 3}, {3, 3}, 0);
	setTerrain(grid, {4, 4}, LAND_PASS);
	fillRect(grid, {3, 3}, {3, 1}, 0);
	fillRect(grid, {3, 5}, {3, 1}, 0);
	setTerrain(grid, {3, 4}, 0);
	setTerrain(grid, {5, 4}, 0);
	computePath(grid, {0, 0}, {4, 4}, vehicleCtx());
}

PF_TEST(DestinationOnImpassableTerrainDoesNotHaveToBeReached)
{
	PathFindingGrid grid = makeGrid(6, 6, LAND_PASS);

	setTerrain(grid, {5, 5}, 0);
	computePath(grid, {0, 0}, {5, 5}, vehicleCtx());
}

PF_TEST(VehiclesAndInfantryStayOnTheGrid)
{
	PathFindingGrid grid = makeGrid(4, 4, LAND_PASS);

	computePath(grid, {0, 0}, {3, 0}, vehicleCtx());
	computePath(grid, {3, 3}, {0, 3}, infantryCtx());
}

PF_TEST(NarrowCorridorBetweenCliffs)
{
	PathFindingGrid grid = makeGrid(9, 5, 0);

	fillRect(grid, {0, 2}, {9, 1}, LAND_PASS);
	setTerrain(grid, {4, 1}, LAND_PASS);
	setTerrain(grid, {4, 3}, LAND_PASS);
	computePath(grid, {0, 2}, {8, 2}, vehicleCtx());
}

PF_TEST(UShapedObstacle)
{
	PathFindingGrid grid = makeGrid(8, 8, LAND_PASS);

	fillRect(grid, {2, 2}, {1, 4}, 0);
	fillRect(grid, {2, 5}, {4, 1}, 0);
	fillRect(grid, {5, 2}, {1, 4}, 0);
	computePath(grid, {3, 3}, {7, 3}, vehicleCtx());
}

PF_TEST(OccupiedTilesRemainPassable)
{
	PathFindingGrid grid = makeGrid(7, 5, LAND_PASS);

	placeVehicle(grid, {3, 2}, 1);
	placeInfantry(grid, {3, 1}, 0);
	placeInfantry(grid, {3, 1}, 0);
	computePath(grid, {0, 2}, {6, 2}, vehicleCtx());
	computePath(grid, {0, 1}, {6, 1}, infantryCtx());
}

PF_TEST(FriendlyAndEnemyUnitsDoNotInvalidateThePath)
{
	PathFindingGrid grid = makeGrid(8, 6, LAND_PASS);

	placeVehicle(grid, {2, 2}, 0);
	placeVehicle(grid, {4, 2}, 1);
	placeInfantry(grid, {5, 3}, 1);
	placeStaticBuilding(grid, {3, 4}, {2, 2}, 1);
	computePath(grid, {0, 2}, {7, 2}, vehicleCtx());
}

PF_TEST(StackedInfantryShareATile)
{
	PathFindingGrid grid = makeGrid(6, 4, LAND_PASS);

	for (int i = 0; i < 4; i++)
		placeInfantry(grid, {2, 1}, 0);
	computePath(grid, {0, 1}, {5, 1}, infantryCtx());
}

PF_TEST(LargeHitBoxCannotUseAOneTileGap)
{
	PathFindingGrid grid = makeGrid(8, 8, LAND_PASS);
	PathTestContext ctx = vehicleCtx();

	ctx.hitBoxSize = {2, 2};
	fillRect(grid, {3, 0}, {2, 8}, 0);
	setTerrain(grid, {3, 4}, LAND_PASS);
	setTerrain(grid, {4, 4}, LAND_PASS);
	computePath(grid, {0, 0}, {6, 0}, ctx);
}

PF_TEST(LargeHitBoxFitsThroughAWideEnoughGap)
{
	PathFindingGrid grid = makeGrid(9, 9, LAND_PASS);
	PathTestContext ctx = vehicleCtx();

	ctx.hitBoxSize = {2, 2};
	fillRect(grid, {4, 0}, {1, 9}, 0);
	fillRect(grid, {4, 3}, {1, 3}, LAND_PASS);
	computePath(grid, {0, 1}, {7, 1}, ctx);
}

PF_TEST(MixedTerrainMaze)
{
	PathFindingGrid grid = makeGrid(8, 8, LAND_PASS);

	fillRect(grid, {1, 1}, {1, 5}, 0);
	fillRect(grid, {3, 2}, {1, 5}, 0);
	fillRect(grid, {5, 1}, {1, 5}, 0);
	fillRect(grid, {6, 6}, {2, 1}, GRIDMASK_SHIP_CAN_PASS);
	placeStaticBuilding(grid, {6, 2}, {2, 2});
	computePath(grid, {0, 0}, {7, 0}, vehicleCtx());
	computePath(grid, {0, 7}, {2, 0}, infantryCtx());
}

PF_TEST(PathAlongTheMapEdge)
{
	PathFindingGrid grid = makeGrid(6, 6, 0);

	fillRect(grid, {0, 0}, {6, 1}, LAND_PASS);
	fillRect(grid, {5, 0}, {1, 6}, LAND_PASS);
	computePath(grid, {0, 0}, {5, 5}, vehicleCtx());
}

PF_TEST(StartBesideABuilding)
{
	PathFindingGrid grid = makeGrid(7, 7, LAND_PASS);

	placeStaticBuilding(grid, {0, 0}, {2, 2});
	computePath(grid, {2, 0}, {6, 6}, vehicleCtx());
}

PF_TEST(WormCanCrossLandAndWormTerrain)
{
	PathFindingGrid grid = makeGrid(7, 5, ALL_LAND_AND_WORM);

	fillRect(grid, {3, 0}, {1, 5}, GRIDMASK_WORM_CAN_PASS);
	computePath(grid, {0, 2}, {6, 2}, wormCtx());
}
