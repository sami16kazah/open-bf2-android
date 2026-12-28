// Makes the bots' navigation files (AIPathFinding/<name>.qtr and .clb, the formats of the engine's QuadTree and
// ClusterGraph) for a whole level from its ground, objects and water: docs/bot-navigation.md.
//
// Only Recast (navmesh/recast) and the standard library: the engine's side is AI/AIPathFinding/NavMesh/NavMeshMaker.cpp,
// and navmesh/test/navtest.cpp runs it on a survey file without a game.

#ifndef OPENBF2_ANDROID_NAVMESH_NAVBUILDER_H
#define OPENBF2_ANDROID_NAVMESH_NAVBUILDER_H

#include <string>
#include <vector>

namespace navmesh {

struct Point
{
    float x, y, z;
};

// A destroyable object the navigation follows (a bridge, a gate): its box in its own coordinates.
struct Part
{
    float place[16];        // rows as the engine's Mat4: x, y, z axis, position
    Point low, high;
};

// Where soldiers and land vehicles may be. Without any including area the whole ground counts.
struct Area
{
    std::vector<float> corners;     // x, z, x, z, ...
    bool excludes;
};

// The level.
struct Survey
{
    // the ground: width * depth heights, row by row along x
    float originX, originZ, step;
    int width, depth;
    std::vector<float> heights;
    // the water's level: one for the whole level, or one for each of the (width - 1) * (depth - 1) squares
    std::vector<float> water;
    // objects: three points to a triangle, in world coordinates, wound as in the game's collision meshes
    std::vector<Point> solids;
    // rivers and pools that are objects: likewise
    std::vector<Point> waterMeshes;
    std::vector<Part> parts;
    std::vector<Area> areas;

    Survey() : originX(0), originZ(0), step(1), width(0), depth(0) {}
};

// What one way of the engine's cost types pays per metre on each of the nine materials; negative: cannot go there.
struct Costs
{
    float material[9];
};

struct Settings
{
    float cell, cellHeight;         // the size of Recast's cells
    float slope;                    // the steepest ground, in radians
    float stairs;                   // the steepest side of an object: stairs are steeper than the ground may be
    float step;                     // the highest kerb
    float headroom;
    float radius;                   // the distance kept from walls
    float waterDepth;               // the mesh lies this far below the water where that is deeper
    float ford;                     // deeper water is "deep water" (at least waterDepth): soldiers swim, land vehicles stay out
    float maxEdge;                  // the longest edge of a polygon
    float heightError;              // how far a polygon may be from the ground
    float clusterArea;              // the polygons of one cluster of the route graph: at most this many square metres
    int clusterPolygons;            //   and this many
    float seedDistance;             // a start point stands on the mesh, or at most this far from it
    float smallestPiece;            // ground of fewer square metres that leads nowhere is left out, start point or not
    int threads;                    // 0: as many as the processor runs
    std::vector<Costs> costs;       // one for each cost type of the map, in its order

    // The two maps of the engine.
    static Settings infantry();
    static Settings vehicle();
};

struct Result
{
    std::vector<unsigned char> tree, graph;         // the .qtr and .clb files
    int polygons, vertices, clusters, portals;
    float area;                                     // square metres
    int seeds, reached;                             // the start points, and those on or next to the mesh
    double seconds;
    std::string error;                              // why there is none

    Result() : polygons(0), vertices(0), clusters(0), portals(0), area(0), seeds(0), reached(0), seconds(0) {}
};

// `seeds`: where somebody starts or has to go (spawn points, control points, vehicle spawners). Only the ground that is
// connected to one of them is kept. False, with Result::error, when nothing came out.
bool build(const Survey& survey, const Settings& settings, const std::vector<Point>& seeds, Result& result);

} // namespace navmesh

#endif
