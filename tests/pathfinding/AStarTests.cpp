//
// Created for the MixRTS test target.
//
// Instantiates the shared path finding tests against AStar::computePath.
//

#include "Data/FindPath.hpp"

#define PATHFINDING_COMPUTE_PATH AStar::computePath
#define PATHFINDING_TEST_SUITE AStarPathFinding
#include "PathFindingTestTemplate.cpp"
