// docs/bot-navigation.md. The surface comes from Recast, square by square; this file joins the squares, follows the ground's
// height, keeps what can be reached, and writes the engine's two files.

#include "NavBuilder.h"

#include "Recast.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <unordered_map>

namespace navmesh {
namespace {

const int kTile = 64;                       // cells to a side of a square
const int kCoarse = 2;                      // open ground, without any object, is cut into cells this many times as large
const unsigned char kGround = 1;            // the engine's materials (Material.cpp): Ground
const unsigned char kDeepWater = 4;         //   and DeepWater
const unsigned char kFirstPart = 8;         // areas from here on: ground (or water) in the box of a destroyable part
const float kNoWater = -1.0e6f;
const std::uint32_t kNone = 0xFFFFFFFFu;

// A corner in cells from the level's corner; whole numbers on the lines between two squares.
struct Vertex
{
    double x, z;
    float y;
};

struct Loop
{
    int first, count;
    unsigned char material;
    unsigned short part;                    // 0: none
};

// What one square of the level gives.
struct Tile
{
    int x, z;
    std::vector<Vertex> vertices;
    std::vector<int> corners;
    std::vector<Loop> loops;
};

struct FreeHeightfield { void operator()(rcHeightfield* p) const { rcFreeHeightField(p); } };
struct FreeCompact { void operator()(rcCompactHeightfield* p) const { rcFreeCompactHeightfield(p); } };
struct FreeContours { void operator()(rcContourSet* p) const { rcFreeContourSet(p); } };
struct FreePolyMesh { void operator()(rcPolyMesh* p) const { rcFreePolyMesh(p); } };

double cross(const Vertex& a, const Vertex& b, double x, double z)
{
    return (b.x - a.x) * (z - a.z) - (b.z - a.z) * (x - a.x);
}

class Builder
{
public:
    Builder(const Survey& survey, const Settings& settings) : m_in(survey), m_set(settings) {}

    bool run(const std::vector<Point>& seeds, Result& result);

private:
    // the level
    void prepareWater();
    float waterAt(float x, float z) const;
    float bottomAt(float x, float z, float& slope) const;
    float groundAt(float x, float z, float& slope) const;
    void prepareBounds();
    void sortTriangles();
    bool insideRow(double z, std::vector<double>& crossings, std::vector<double>& cuts) const;

    // one square
    bool buildTile(Tile& tile) const;

    // the whole
    void join(std::vector<Tile>& tiles);
    void neighbours();
    void keepReached(const std::vector<Point>& seeds, Result& result);
    void makeClusters(float area, int polygons);
    bool makePortals();
    void portalCosts();
    void makeNodes();
    void node(std::size_t self, float x, float z, float size, int depth, const std::vector<int>& polygons);
    bool touches(int polygon, float x, float z, float size) const;
    void write(Result& result) const;

    int root(int vertex);
    void weld(int a, int b);
    Point centre(int polygon) const;
    float material(int type, int polygon) const { return m_set.costs[type].material[m_polygons[polygon].material]; }

    const Survey& m_in;
    const Settings& m_set;

    std::vector<float> m_water;             // as Survey::water, with the water meshes in it
    float m_x, m_z;                         // the corner the cells count from
    int m_tilesX, m_tilesZ;
    std::vector<std::vector<int> > m_solids;        // for each square, the triangles that reach into it

    struct Polygon
    {
        int first, count;
        unsigned char material;
        unsigned short part;
        int cluster;
    };
    std::vector<Vertex> m_cells;            // while joining
    std::vector<int> m_parent;
    std::vector<int> m_loop;                // corners of all polygons
    std::vector<std::uint32_t> m_neighbour; // one to a corner: beyond the edge to the next corner
    std::vector<Polygon> m_polygons;
    std::vector<Point> m_points;            // in the world
    std::vector<Point> m_normals;
    std::vector<float> m_areas;

    struct Cluster
    {
        std::vector<int> polygons;
        std::vector<int> crossings;
    };
    std::vector<Cluster> m_clusters;
    // A way over from one cluster to the next: one place on the edge of both.
    struct Crossing
    {
        int cluster[2], polygon[2];
        Point at;
    };
    std::vector<Crossing> m_crossings;
    std::vector<float> m_costs;
    std::vector<unsigned int> m_firstCost;

    struct Node
    {
        std::uint32_t child[4];
        unsigned char leaf, count;
        unsigned char unused[2];
        std::uint32_t first;
    };
    std::vector<Node> m_nodes;
    std::vector<std::uint32_t> m_leaves;
    float m_minX, m_minZ, m_maxX, m_maxZ, m_size;
};

// ---------------------------------------------------------------------------------------------------------------------------
// The level

void Builder::prepareWater()
{
    m_water = m_in.water;
    if (m_water.empty())
        m_water.push_back(kNoWater);
    if (m_in.waterMeshes.empty())
        return;
    const int width = m_in.width - 1, depth = m_in.depth - 1;
    if (m_water.size() == 1)
        m_water.assign(static_cast<std::size_t>(width) * depth, m_water[0]);
    for (std::size_t i = 0; i + 2 < m_in.waterMeshes.size(); i += 3)
    {
        const Point* const p = &m_in.waterMeshes[i];
        const float lowX = std::min(p[0].x, std::min(p[1].x, p[2].x)), highX = std::max(p[0].x, std::max(p[1].x, p[2].x));
        const float lowZ = std::min(p[0].z, std::min(p[1].z, p[2].z)), highZ = std::max(p[0].z, std::max(p[1].z, p[2].z));
        const float level = std::max(p[0].y, std::max(p[1].y, p[2].y));
        const float area = (p[1].x - p[0].x) * (p[2].z - p[0].z) - (p[2].x - p[0].x) * (p[1].z - p[0].z);
        if (std::fabs(area) < 0.01f)                            // a side of the body of water
            continue;
        const int x0 = std::max(0, static_cast<int>(std::floor((lowX - m_in.originX) / m_in.step)));
        const int z0 = std::max(0, static_cast<int>(std::floor((lowZ - m_in.originZ) / m_in.step)));
        const int x1 = std::min(width - 1, static_cast<int>(std::floor((highX - m_in.originX) / m_in.step)));
        const int z1 = std::min(depth - 1, static_cast<int>(std::floor((highZ - m_in.originZ) / m_in.step)));
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
            {
                // the square's middle, or half a square beside the triangle
                const float at[2] = {m_in.originX + (x + 0.5f) * m_in.step, m_in.originZ + (z + 0.5f) * m_in.step};
                bool inside = true;
                for (int e = 0; e < 3 && inside; ++e)
                {
                    const Point& a = p[e];
                    const Point& b = p[(e + 1) % 3];
                    const float dx = b.x - a.x, dz = b.z - a.z, length = std::sqrt(dx * dx + dz * dz);
                    const float side = (dx * (at[1] - a.z) - dz * (at[0] - a.x)) * (area > 0 ? 1.0f : -1.0f);
                    inside = side >= -0.5f * m_in.step * length;
                }
                if (inside)
                {
                    float& water = m_water[static_cast<std::size_t>(z) * width + x];
                    water = std::max(water, level);
                }
            }
    }
}

float Builder::waterAt(float x, float z) const
{
    if (m_water.size() == 1)
        return m_water[0];
    const int width = m_in.width - 1, depth = m_in.depth - 1;
    const int i = std::min(width - 1, std::max(0, static_cast<int>(std::floor((x - m_in.originX) / m_in.step))));
    const int j = std::min(depth - 1, std::max(0, static_cast<int>(std::floor((z - m_in.originZ) / m_in.step))));
    return m_water[static_cast<std::size_t>(j) * width + i];
}

// The ground's height, also under water, and how steep it is (rise over run).
float Builder::bottomAt(float x, float z, float& slope) const
{
    const float u = std::min(m_in.width - 1.001f, std::max(0.0f, (x - m_in.originX) / m_in.step));
    const float v = std::min(m_in.depth - 1.001f, std::max(0.0f, (z - m_in.originZ) / m_in.step));
    const int i = static_cast<int>(u), j = static_cast<int>(v);
    const float* const h = &m_in.heights[static_cast<std::size_t>(j) * m_in.width + i];
    const float s = u - i, t = v - j, a = h[0], b = h[1], c = h[m_in.width], d = h[m_in.width + 1];
    const bool first = s + t < 1;                               // two triangles to a square
    const float dx = first ? b - a : d - c, dz = first ? c - a : d - b;
    slope = std::sqrt(dx * dx + dz * dz) / m_in.step;
    return first ? a + s * dx + t * dz : d - (1 - s) * dx - (1 - t) * dz;
}

// Its height, or that of the bed a swimmer needs, and how steep it is.
float Builder::groundAt(float x, float z, float& slope) const
{
    const float y = bottomAt(x, z, slope), bed = waterAt(x, z) - m_set.waterDepth;
    if (y >= bed)
        return y;
    slope = 0;
    return bed;
}

void Builder::prepareBounds()
{
    const float groundX = m_in.originX + (m_in.width - 1) * m_in.step, groundZ = m_in.originZ + (m_in.depth - 1) * m_in.step;
    float lowX = groundX, lowZ = groundZ, highX = m_in.originX, highZ = m_in.originZ;
    bool any = false;
    for (std::size_t i = 0; i < m_in.areas.size(); ++i)
        if (!m_in.areas[i].excludes)
            for (std::size_t c = 0; c + 1 < m_in.areas[i].corners.size(); c += 2)
            {
                any = true;
                lowX = std::min(lowX, m_in.areas[i].corners[c]);
                highX = std::max(highX, m_in.areas[i].corners[c]);
                lowZ = std::min(lowZ, m_in.areas[i].corners[c + 1]);
                highZ = std::max(highZ, m_in.areas[i].corners[c + 1]);
            }
    if (!any)
    {
        lowX = m_in.originX, lowZ = m_in.originZ, highX = groundX, highZ = groundZ;
    }
    lowX = std::max(lowX, m_in.originX);
    lowZ = std::max(lowZ, m_in.originZ);
    highX = std::min(highX, groundX);
    highZ = std::min(highZ, groundZ);
    m_x = std::floor(lowX);
    m_z = std::floor(lowZ);
    const float side = kTile * m_set.cell;
    m_tilesX = std::max(0, static_cast<int>(std::ceil((highX - m_x) / side)));
    m_tilesZ = std::max(0, static_cast<int>(std::ceil((highZ - m_z) / side)));
}

void Builder::sortTriangles()
{
    m_solids.assign(static_cast<std::size_t>(m_tilesX) * m_tilesZ, std::vector<int>());
    const float side = kTile * m_set.cell;
    const float border = (std::ceil(m_set.radius / m_set.cell) + 3) * m_set.cell;
    for (std::size_t i = 0; i + 2 < m_in.solids.size(); i += 3)
    {
        const Point* const p = &m_in.solids[i];
        const float lowX = std::min(p[0].x, std::min(p[1].x, p[2].x)), highX = std::max(p[0].x, std::max(p[1].x, p[2].x));
        const float lowZ = std::min(p[0].z, std::min(p[1].z, p[2].z)), highZ = std::max(p[0].z, std::max(p[1].z, p[2].z));
        if (!(lowX > -1.0e6f && highX < 1.0e6f && lowZ > -1.0e6f && highZ < 1.0e6f))
            continue;
        const int x0 = std::max(0, static_cast<int>(std::floor((lowX - border - m_x) / side)));
        const int z0 = std::max(0, static_cast<int>(std::floor((lowZ - border - m_z) / side)));
        const int x1 = std::min(m_tilesX - 1, static_cast<int>(std::floor((highX + border - m_x) / side)));
        const int z1 = std::min(m_tilesZ - 1, static_cast<int>(std::floor((highZ + border - m_z) / side)));
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
                m_solids[static_cast<std::size_t>(z) * m_tilesX + x].push_back(static_cast<int>(i));
    }
}

// Where a line along x at `z` goes in and out of the areas: of the including ones, and of the others. False: no area says
// where to be.
bool Builder::insideRow(double z, std::vector<double>& crossings, std::vector<double>& cuts) const
{
    crossings.clear();
    cuts.clear();
    bool any = false;
    std::vector<double> one;
    for (std::size_t i = 0; i < m_in.areas.size(); ++i)
    {
        const std::vector<float>& c = m_in.areas[i].corners;
        const std::size_t count = c.size() / 2;
        any = any || !m_in.areas[i].excludes;
        one.clear();
        for (std::size_t a = 0, b = count - 1; a < count; b = a++)
            if ((c[a * 2 + 1] > z) != (c[b * 2 + 1] > z))
                one.push_back(c[a * 2] + (z - c[a * 2 + 1]) * (c[b * 2] - c[a * 2]) / (c[b * 2 + 1] - c[a * 2 + 1]));
        std::sort(one.begin(), one.end());
        std::vector<double>& out = m_in.areas[i].excludes ? cuts : crossings;
        out.insert(out.end(), one.begin(), one.end());
    }
    return any;
}

bool within(const std::vector<double>& pairs, double x)
{
    for (std::size_t i = 0; i + 1 < pairs.size(); i += 2)
        if (pairs[i] <= x && x <= pairs[i + 1])
            return true;
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------------
// One square

// Splits Recast's polygons until none is further from the ground than it may be.
class Refiner
{
public:
    // `cellX`, `cellZ`: the field's corner; `scale`: how many cells one of the field's is wide
    Refiner(const Settings& set, const rcCompactHeightfield& field, Tile& tile, double cellX, double cellZ, int scale)
        : m_set(set), m_field(field), m_tile(tile), m_cellX(cellX), m_cellZ(cellZ), m_scale(1.0 / scale) {}

    // The ground (or floor) at this place, of those there the one nearest to `y`: between the four cells around.
    float surface(double x, double z, float y) const
    {
        const double u = (x - m_cellX) * m_scale - 0.5, v = (z - m_cellZ) * m_scale - 0.5;
        const int i = static_cast<int>(std::floor(u)), j = static_cast<int>(std::floor(v));
        const double s = u - i, t = v - j;
        double sum = 0, weight = 0;
        for (int k = 0; k < 4; ++k)
        {
            const int cx = i + (k & 1), cz = j + (k >> 1);
            const double w = ((k & 1) ? s : 1 - s) * ((k >> 1) ? t : 1 - t);
            if (cx < 0 || cz < 0 || cx >= m_field.width || cz >= m_field.height || w < 1.0e-4)
                continue;
            const rcCompactCell& cell = m_field.cells[cx + cz * m_field.width];
            float best = 3.0f;
            bool found = false;
            for (unsigned int n = cell.index, end = cell.index + cell.count; n < end; ++n)
            {
                if (m_field.areas[n] == RC_NULL_AREA)
                    continue;
                const float off = m_field.bmin[1] + m_field.spans[n].y * m_field.ch - y;
                if (std::fabs(off) < std::fabs(best))
                    best = off, found = true;
            }
            if (found)
                sum += w * best, weight += w;
        }
        return weight > 0 ? y + static_cast<float>(sum / weight) : y;
    }

    int add(double x, double z, float y)
    {
        const Vertex v = {x, z, y};
        m_tile.vertices.push_back(v);
        return static_cast<int>(m_tile.vertices.size()) - 1;
    }

    // The polygon with these corners, its edges split where the ground needs it.
    void polygon(std::vector<int> corners, unsigned char material, unsigned short part)
    {
        // Recast leaves one with a dent now and then: cut triangles off until there is none
        while (corners.size() > 3 && !convex(corners))
        {
            const std::size_t count = corners.size();
            std::size_t ear = 0;
            while (ear < count && !isEar(corners, ear))
                ++ear;
            if (ear == count)
                break;
            const int triangle[3] = {corners[(ear + count - 1) % count], corners[ear], corners[(ear + 1) % count]};
            polygon(std::vector<int>(triangle, triangle + 3), material, part);
            corners.erase(corners.begin() + ear);
        }
        std::vector<int> loop;
        for (std::size_t i = 0; i < corners.size(); ++i)
            edge(corners[i], corners[(i + 1) % corners.size()], loop);
        emit(loop, material, part, 0);
    }

private:
    // Twice the area to the right of a, b, c; Recast's polygons go round to the right.
    double turn(int a, int b, int c) const
    {
        return -cross(m_tile.vertices[a], m_tile.vertices[b], m_tile.vertices[c].x, m_tile.vertices[c].z);
    }

    bool convex(const std::vector<int>& corners) const
    {
        const std::size_t count = corners.size();
        for (std::size_t i = 0; i < count; ++i)
            if (turn(corners[i], corners[(i + 1) % count], corners[(i + 2) % count]) < 0)
                return false;
        return true;
    }

    bool isEar(const std::vector<int>& corners, std::size_t at) const
    {
        const std::size_t count = corners.size();
        const int a = corners[(at + count - 1) % count], b = corners[at], c = corners[(at + 1) % count];
        if (turn(a, b, c) <= 0)
            return false;
        for (std::size_t i = 0; i < count; ++i)
        {
            const int p = corners[i];
            if (p != a && p != b && p != c && turn(a, b, p) >= 0 && turn(b, c, p) >= 0 && turn(c, a, p) >= 0)
                return false;
        }
        return true;
    }

    // Appends `a` and the corners between it and `b`. The same edge gets the same corners from both sides.
    void edge(int a, int b, std::vector<int>& loop)
    {
        const std::pair<int, int> key(std::min(a, b), std::max(a, b));
        std::map<std::pair<int, int>, std::vector<int> >::iterator known = m_edges.find(key);
        if (known == m_edges.end())
        {
            std::vector<int> between;
            // from the lower corner on, whatever its number: the square next door does the same
            const Vertex &p = m_tile.vertices[key.first], &q = m_tile.vertices[key.second];
            const bool forward = p.x != q.x ? p.x < q.x : p.z < q.z;
            split(forward ? key.first : key.second, forward ? key.second : key.first, between, 0);
            if (!forward)
                std::reverse(between.begin(), between.end());
            known = m_edges.insert(std::make_pair(key, between)).first;
        }
        loop.push_back(a);
        if (a < b)
            loop.insert(loop.end(), known->second.begin(), known->second.end());
        else
            loop.insert(loop.end(), known->second.rbegin(), known->second.rend());
    }

    void split(int a, int b, std::vector<int>& out, int depth)
    {
        const Vertex p = m_tile.vertices[a], q = m_tile.vertices[b];
        const double length = std::sqrt((q.x - p.x) * (q.x - p.x) + (q.z - p.z) * (q.z - p.z));
        if (length * m_set.cell < 1.0 || depth > 6)
            return;
        const int steps = std::max(2, static_cast<int>(length));
        float worst = 0;
        double at = 0;
        for (int i = 1; i < steps; ++i)
        {
            const double t = static_cast<double>(i) / steps;
            const float y = static_cast<float>(p.y + (q.y - p.y) * t);
            const float off = std::fabs(surface(p.x + (q.x - p.x) * t, p.z + (q.z - p.z) * t, y) - y);
            if (off > worst)
                worst = off, at = t;
        }
        if (worst <= m_set.heightError)
        {
            if (length * m_set.cell <= m_set.maxEdge)
                return;
            at = 0.5;
        }
        at = std::min(1 - 1 / length, std::max(1 / length, at));
        double x = p.x + (q.x - p.x) * at, z = p.z + (q.z - p.z) * at;
        // whole cells on the line to the next square
        if (p.x == q.x && onLine(p.x))
        {
            z = std::floor(z + 0.5);
            if (z <= std::min(p.z, q.z) || z >= std::max(p.z, q.z))
                return;
            at = (z - p.z) / (q.z - p.z);
        }
        else if (p.z == q.z && onLine(p.z))
        {
            x = std::floor(x + 0.5);
            if (x <= std::min(p.x, q.x) || x >= std::max(p.x, q.x))
                return;
            at = (x - p.x) / (q.x - p.x);
        }
        const float y = static_cast<float>(p.y + (q.y - p.y) * at);
        const int middle = add(x, z, surface(x, z, y));
        split(a, middle, out, depth + 1);
        out.push_back(middle);
        split(middle, b, out, depth + 1);
    }

    static bool onLine(double cell)
    {
        const double line = cell / kTile;
        return line == std::floor(line);
    }

    void emit(const std::vector<int>& loop, unsigned char material, unsigned short part, int depth)
    {
        const std::size_t count = loop.size();
        double area = 0, cx = 0, cz = 0, cy = 0;
        const Vertex origin = m_tile.vertices[loop[0]];
        for (std::size_t i = 0; i < count; ++i)
        {
            const Vertex &a = m_tile.vertices[loop[i]], &b = m_tile.vertices[loop[(i + 1) % count]];
            const double part2 = (a.x - origin.x) * (b.z - origin.z) - (b.x - origin.x) * (a.z - origin.z);
            area += part2;
            cx += part2 * (a.x + b.x - 2 * origin.x);
            cz += part2 * (a.z + b.z - 2 * origin.z);
            cy += a.y;
        }
        if (std::fabs(area) < 1.0e-6)
            return;
        cx = origin.x + cx / (3 * area);
        cz = origin.z + cz / (3 * area);
        cy /= count;
        // the plane through the middle of the corners (least squares, y over x and z)
        double xx = 0, xz = 0, zz = 0, xy = 0, zy = 0, mx = 0, mz = 0;
        for (std::size_t i = 0; i < count; ++i)
            mx += m_tile.vertices[loop[i]].x / count, mz += m_tile.vertices[loop[i]].z / count;
        for (std::size_t i = 0; i < count; ++i)
        {
            const Vertex& a = m_tile.vertices[loop[i]];
            const double dx = a.x - mx, dz = a.z - mz, dy = a.y - cy;
            xx += dx * dx, xz += dx * dz, zz += dz * dz, xy += dx * dy, zy += dz * dy;
        }
        const double det = xx * zz - xz * xz;
        const double sx = std::fabs(det) > 1.0e-9 ? (xy * zz - zy * xz) / det : 0;
        const double sz = std::fabs(det) > 1.0e-9 ? (zy * xx - xy * xz) / det : 0;
        float off = 0;
        for (std::size_t i = 0; i < count; ++i)
        {
            const Vertex& a = m_tile.vertices[loop[i]];
            off = std::max(off, static_cast<float>(std::fabs(cy + sx * (a.x - mx) + sz * (a.z - mz) - a.y)));
        }
        const double metres = std::fabs(area) * 0.5 * m_set.cell * m_set.cell;
        bool good = off <= m_set.heightError * 0.75f && count <= 12;
        if (good && metres > 2)
        {
            double lowX = origin.x, highX = origin.x, lowZ = origin.z, highZ = origin.z;
            for (std::size_t i = 0; i < count; ++i)
            {
                const Vertex& a = m_tile.vertices[loop[i]];
                lowX = std::min(lowX, a.x), highX = std::max(highX, a.x), lowZ = std::min(lowZ, a.z), highZ = std::max(highZ, a.z);
            }
            const double step = 1.0 / m_set.cell;
            for (double z = lowZ + step * 0.5; z < highZ && good; z += step)
                for (double x = lowX + step * 0.5; x < highX && good; x += step)
                {
                    bool inside = true;
                    for (std::size_t i = 0; i < count && inside; ++i)
                        inside = cross(m_tile.vertices[loop[i]], m_tile.vertices[loop[(i + 1) % count]], x, z) * area > 0;
                    if (!inside)
                        continue;
                    const float y = static_cast<float>(cy + sx * (x - mx) + sz * (z - mz));
                    good = std::fabs(surface(x, z, y) - y) <= m_set.heightError;
                }
        }
        if ((good && !(part && depth == 0)) || (count == 3 && (metres < 0.5 || depth >= 4)))
        {
            Loop out = {static_cast<int>(m_tile.corners.size()), static_cast<int>(count), material, part};
            m_tile.corners.insert(m_tile.corners.end(), loop.begin(), loop.end());
            m_tile.loops.push_back(out);
            return;
        }
        // a corner in the middle, and a triangle to each edge
        const float y = static_cast<float>(cy + sx * (cx - mx) + sz * (cz - mz));
        const int middle = add(cx, cz, surface(cx, cz, y));
        std::vector<int> triangle;
        for (std::size_t i = 0; i < count; ++i)
        {
            const int a = loop[i], b = loop[(i + 1) % count];
            triangle.clear();
            if (depth < 4 && metres > 2)
            {
                edge(middle, a, triangle);
                triangle.push_back(a);
                edge(b, middle, triangle);
            }
            else
            {
                triangle.push_back(middle);
                triangle.push_back(a);
                triangle.push_back(b);
            }
            emit(triangle, material, part, depth + 1);
        }
    }

    const Settings& m_set;
    const rcCompactHeightfield& m_field;
    Tile& m_tile;
    double m_cellX, m_cellZ, m_scale;
    std::map<std::pair<int, int>, std::vector<int> > m_edges;
};

bool Builder::buildTile(Tile& tile) const
{
    const std::vector<int>& solids = m_solids[static_cast<std::size_t>(tile.z) * m_tilesX + tile.x];
    const int scale = solids.empty() ? kCoarse : 1;
    const float cell = m_set.cell * scale, high = m_set.cellHeight;
    const int radius = static_cast<int>(std::ceil(m_set.radius / cell - 0.01f));
    const int border = radius + 3, size = kTile / scale + 2 * border;
    const int cellX = tile.x * kTile - border * scale, cellZ = tile.z * kTile - border * scale;
    const float lowX = m_x + cellX * m_set.cell, lowZ = m_z + cellZ * m_set.cell;
    const float highX = lowX + size * cell, highZ = lowZ + size * cell;

    // is any of it inside?
    std::vector<unsigned char> inside(static_cast<std::size_t>(size) * size, 1);
    {
        std::vector<double> in, out;
        bool any = false;
        for (int z = 0; z < size; ++z)
        {
            const bool limited = insideRow(lowZ + (z + 0.5) * cell, in, out);
            for (int x = 0; x < size; ++x)
            {
                const double at = lowX + (x + 0.5) * cell;
                const bool yes = (!limited || within(in, at)) && !within(out, at);
                inside[static_cast<std::size_t>(z) * size + x] = yes;
                any = any || (yes && x >= border && z >= border && x < size - border && z < size - border);
            }
        }
        if (!any)
            return true;
    }

    // the ground, no lower than a swimmer's feet: its height at the corners of the cells
    const float steepest = std::tan(m_set.slope);
    const int corners1 = size + 1;
    std::vector<float> ground(static_cast<std::size_t>(corners1) * corners1);
    std::vector<unsigned char> flat(static_cast<std::size_t>(size) * size);
    float lowY = 1.0e9f, highY = -1.0e9f;
    for (int z = 0; z < corners1; ++z)
        for (int x = 0; x < corners1; ++x)
        {
            float slope = 0;
            const float y = groundAt(lowX + x * cell, lowZ + z * cell, slope);
            ground[static_cast<std::size_t>(z) * corners1 + x] = y;
            lowY = std::min(lowY, y);
            highY = std::max(highY, y);
            if (x < size && z < size)
            {
                groundAt(lowX + (x + 0.5f) * cell, lowZ + (z + 0.5f) * cell, slope);
                flat[static_cast<std::size_t>(z) * size + x] = slope <= steepest;
            }
        }
    std::vector<float> points;
    std::vector<int> triangles;
    std::vector<unsigned char> areas;
    for (std::size_t i = 0; i < solids.size(); ++i)
    {
        const Point* const p = &m_in.solids[solids[i]];
        const int first = static_cast<int>(points.size() / 3);
        for (int k = 0; k < 3; ++k)
        {
            const float y = std::max(p[k].y, waterAt(p[k].x, p[k].z) - m_set.waterDepth);
            points.push_back(p[k].x);
            points.push_back(y);
            points.push_back(p[k].z);
            lowY = std::min(lowY, y);
            highY = std::max(highY, y);
        }
        // the game's meshes go the other way round
        triangles.push_back(first);
        triangles.push_back(first + 2);
        triangles.push_back(first + 1);
    }
    const int count = static_cast<int>(triangles.size() / 3);
    areas.assign(count, RC_NULL_AREA);

    rcContext context(false);
    if (count)
        rcMarkWalkableTriangles(&context, std::max(m_set.slope, m_set.stairs) * 57.29578f, &points[0],
                                static_cast<int>(points.size() / 3), &triangles[0], count, &areas[0]);
    for (int i = 0; i < count; ++i)
        if (areas[i] != RC_NULL_AREA)
            areas[i] = kGround;

    // heights in steps that are the same for all squares
    const float low[3] = {lowX, std::floor(lowY / high) * high - high, lowZ};
    const float top[3] = {highX, highY + m_set.headroom + high, highZ};
    const int headroom = static_cast<int>(std::ceil(m_set.headroom / high));
    // one cell to the next on the steepest slope is no kerb
    const float rise = std::max(steepest, std::tan(m_set.stairs));
    const int climb = static_cast<int>(std::max(m_set.step, cell * rise * 1.1f + high) / high + 0.01f);
    std::unique_ptr<rcHeightfield, FreeHeightfield> field(rcAllocHeightfield());
    if (!field || !rcCreateHeightfield(&context, *field, size, size, low, top, cell, high))
        return false;
    for (int z = 0; z < size; ++z)
        for (int x = 0; x < size; ++x)
        {
            const float* const g = &ground[static_cast<std::size_t>(z) * corners1 + x];
            const float under = std::min(std::min(g[0], g[1]), std::min(g[corners1], g[corners1 + 1]));
            const float over = std::max(std::max(g[0], g[1]), std::max(g[corners1], g[corners1 + 1]));
            const int from = std::max(0, static_cast<int>(std::floor((under - low[1]) / high)));
            const int to = std::max(from + 1, static_cast<int>(std::ceil((over - low[1]) / high)));
            if (to < RC_SPAN_MAX_HEIGHT
                && !rcAddSpan(&context, *field, x, z, static_cast<unsigned short>(from), static_cast<unsigned short>(to),
                              flat[static_cast<std::size_t>(z) * size + x] ? kGround : RC_NULL_AREA, climb))
                return false;
        }
    if (count && !rcRasterizeTriangles(&context, &points[0], static_cast<int>(points.size() / 3), &triangles[0], &areas[0], count, *field, climb))
        return false;
    // Not rcFilterLedgeSpans: it takes a slope that rises more than one step over two cells for a ledge. The edge of a drop
    // is one all the same: rcErodeWalkableArea keeps the radius from wherever a cell has no next one.
    rcFilterLowHangingWalkableObstacles(&context, climb, *field);
    rcFilterWalkableLowHeightSpans(&context, headroom, *field);
    std::unique_ptr<rcCompactHeightfield, FreeCompact> compact(rcAllocCompactHeightfield());
    if (!compact || !rcBuildCompactHeightfield(&context, headroom, climb, *field, *compact))
        return false;
    field.reset();
    if (radius > 0 && !rcErodeWalkableArea(&context, radius, *compact))
        return false;

    // outside; water; the boxes of the parts
    std::vector<unsigned short> parts;
    for (std::size_t i = 0; i < m_in.parts.size(); ++i)
    {
        const Part& part = m_in.parts[i];
        float reach = 0;
        for (int k = 0; k < 8; ++k)
        {
            const float c[3] = {(k & 1) ? part.high.x : part.low.x, (k & 2) ? part.high.y : part.low.y, (k & 4) ? part.high.z : part.low.z};
            reach = std::max(reach, c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
        }
        reach = std::sqrt(reach) + 2 * cell;
        if (part.place[12] + reach > lowX && part.place[12] - reach < highX && part.place[14] + reach > lowZ
            && part.place[14] - reach < highZ && parts.size() + kFirstPart < 250)
            parts.push_back(static_cast<unsigned short>(i));
    }
    std::vector<unsigned char> deep(compact->spanCount, 0);
    for (int z = 0; z < size; ++z)
        for (int x = 0; x < size; ++x)
        {
            const rcCompactCell& one = compact->cells[x + z * size];
            if (!one.count)
                continue;
            const float at[2] = {lowX + (x + 0.5f) * cell, lowZ + (z + 0.5f) * cell};
            const bool yes = inside[static_cast<std::size_t>(z) * size + x] != 0;
            // no deep water where a tank still drives through: the hand-made meshes of the original draw the line at 1 m
            float slope = 0;
            const float water = waterAt(at[0], at[1]);
            const float under = water - bottomAt(at[0], at[1], slope) > std::max(m_set.ford, m_set.waterDepth) ? water - m_set.waterDepth + 2.5f * high : -1.0e9f;
            for (unsigned int i = one.index, end = one.index + one.count; i < end; ++i)
            {
                unsigned char& area = compact->areas[i];
                if (area == RC_NULL_AREA)
                    continue;
                if (!yes)
                {
                    area = RC_NULL_AREA;
                    continue;
                }
                const float y = low[1] + compact->spans[i].y * high;
                if (y <= under)
                    area = kDeepWater, deep[i] = 1;
                for (std::size_t p = 0; p < parts.size(); ++p)
                {
                    const Part& part = m_in.parts[parts[p]];
                    const float d[3] = {at[0] - part.place[12], y - part.place[13], at[1] - part.place[14]};
                    const float c[3] = {d[0] * part.place[0] + d[1] * part.place[1] + d[2] * part.place[2],
                                        d[0] * part.place[4] + d[1] * part.place[5] + d[2] * part.place[6],
                                        d[0] * part.place[8] + d[1] * part.place[9] + d[2] * part.place[10]};
                    if (c[0] >= part.low.x - cell && c[0] <= part.high.x + cell && c[1] >= part.low.y - 0.3f
                        && c[1] <= part.high.y + 0.3f && c[2] >= part.low.z - cell && c[2] <= part.high.z + cell)
                    {
                        area = static_cast<unsigned char>(kFirstPart + p);
                        break;
                    }
                }
            }
        }

    if (!rcBuildDistanceField(&context, *compact) || !rcBuildRegions(&context, *compact, border, 40 / (scale * scale), 400 / (scale * scale)))
        return false;
    std::unique_ptr<rcContourSet, FreeContours> contours(rcAllocContourSet());
    if (!contours || !rcBuildContours(&context, *compact, 1.3f, static_cast<int>(m_set.maxEdge / cell), *contours, RC_CONTOUR_TESS_WALL_EDGES))
        return false;
    if (!contours->nconts)
        return true;
    std::unique_ptr<rcPolyMesh, FreePolyMesh> mesh(rcAllocPolyMesh());
    const int most = 8;
    if (!mesh || !rcBuildPolyMesh(&context, *contours, most, *mesh))
        return false;

    Refiner refiner(m_set, *compact, tile, cellX, cellZ, scale);
    for (int i = 0; i < mesh->nverts; ++i)
    {
        const unsigned short* const v = &mesh->verts[i * 3];
        // from the corner of the square without its border
        const double x = tile.x * kTile + v[0] * scale, z = tile.z * kTile + v[2] * scale;
        refiner.add(x, z, refiner.surface(x, z, low[1] + v[1] * high));
    }
    std::vector<int> corners;
    for (int i = 0; i < mesh->npolys; ++i)
    {
        const unsigned short* const p = &mesh->polys[i * 2 * most];
        corners.clear();
        for (int k = 0; k < most && p[k] != RC_MESH_NULL_IDX; ++k)
            corners.push_back(p[k]);
        if (corners.size() < 3)
            continue;
        const unsigned char area = mesh->areas[i];
        unsigned char material = area == kDeepWater ? kDeepWater : kGround;
        unsigned short part = 0;
        if (area >= kFirstPart)
            part = static_cast<unsigned short>(parts[area - kFirstPart] + 1);
        refiner.polygon(corners, material, part);
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------------
// The squares together

int Builder::root(int vertex)
{
    while (m_parent[vertex] != vertex)
    {
        m_parent[vertex] = m_parent[m_parent[vertex]];
        vertex = m_parent[vertex];
    }
    return vertex;
}

void Builder::weld(int a, int b)
{
    a = root(a);
    b = root(b);
    if (a == b)
        return;
    if (b < a)
        std::swap(a, b);
    m_parent[b] = a;
}

// Two squares know nothing of each other: along the line between them each gets the other's corners, so that every edge has
// exactly one on the other side.
void Builder::join(std::vector<Tile>& tiles)
{
    struct Side
    {
        int polygon, edge;                  // the corner it starts at, in the polygon
        int from, to;                       // corners, in the order of the line
        int low, high;                      // cells along the line
        std::vector<std::pair<int, int> > between;      // cell, corner
    };
    std::map<std::pair<int, int>, std::vector<Side> > lines[2];         // (axis and line, square along it): lower side, upper side
    std::vector<int> loop;
    std::vector<Polygon> polygons;
    for (std::size_t t = 0; t < tiles.size(); ++t)
    {
        Tile& tile = tiles[t];
        const int base = static_cast<int>(m_cells.size()), first = static_cast<int>(loop.size());
        m_cells.insert(m_cells.end(), tile.vertices.begin(), tile.vertices.end());
        for (std::size_t i = 0; i < tile.corners.size(); ++i)
            loop.push_back(base + tile.corners[i]);
        for (std::size_t i = 0; i < tile.loops.size(); ++i)
        {
            const Loop& one = tile.loops[i];
            const int id = static_cast<int>(polygons.size());
            const Polygon polygon = {first + one.first, one.count, one.material, one.part, -1};
            polygons.push_back(polygon);
            for (int e = 0; e < one.count; ++e)
            {
                const int a = loop[polygon.first + e], b = loop[polygon.first + (e + 1) % one.count];
                const Vertex &p = m_cells[a], &q = m_cells[b];
                for (int axis = 0; axis < 2; ++axis)
                {
                    const double c = axis ? p.z : p.x, d = axis ? q.z : q.x;
                    const int own = axis ? tile.z : tile.x;
                    if (c != d || (c != own * kTile && c != (own + 1) * kTile))
                        continue;
                    const double u = axis ? p.x : p.z, v = axis ? q.x : q.z;
                    Side side;
                    side.polygon = id;
                    side.edge = e;
                    side.from = u < v ? a : b;
                    side.to = u < v ? b : a;
                    side.low = static_cast<int>(std::floor(std::min(u, v) + 0.5));
                    side.high = static_cast<int>(std::floor(std::max(u, v) + 0.5));
                    if (side.low == side.high)
                        continue;
                    const int line = static_cast<int>(c) / kTile;
                    lines[line == own ? 1 : 0][std::make_pair(line * 2 + axis, axis ? tile.x : tile.z)].push_back(side);
                }
            }
        }
        Tile empty = {tile.x, tile.z, std::vector<Vertex>(), std::vector<int>(), std::vector<Loop>()};
        std::swap(tile, empty);
    }
    m_parent.resize(m_cells.size());
    for (std::size_t i = 0; i < m_parent.size(); ++i)
        m_parent[i] = static_cast<int>(i);

    std::unordered_map<int, std::vector<std::pair<int, std::vector<int> > > > more;        // polygon: edge, its new corners
    const float reach = m_set.step + m_set.heightError;
    for (std::map<std::pair<int, int>, std::vector<Side> >::iterator line = lines[0].begin(); line != lines[0].end(); ++line)
    {
        const std::map<std::pair<int, int>, std::vector<Side> >::iterator other = lines[1].find(line->first);
        if (other == lines[1].end())
            continue;
        std::vector<Side>&a = line->second, &b = other->second;
        for (std::size_t i = 0; i < a.size(); ++i)
            for (std::size_t j = 0; j < b.size(); ++j)
            {
                Side &p = a[i], &q = b[j];
                const int low = std::max(p.low, q.low), high = std::min(p.high, q.high);
                if (low >= high)
                    continue;
                const float middle = (low + high) * 0.5f;
                const float y0 = m_cells[p.from].y + (m_cells[p.to].y - m_cells[p.from].y) * (middle - p.low) / (p.high - p.low);
                const float y1 = m_cells[q.from].y + (m_cells[q.to].y - m_cells[q.from].y) * (middle - q.low) / (q.high - q.low);
                if (std::fabs(y0 - y1) > reach)
                    continue;
                if (p.low == q.low)
                    weld(p.from, q.from);
                else if (p.low < q.low)
                    p.between.push_back(std::make_pair(q.low, q.from));
                else
                    q.between.push_back(std::make_pair(p.low, p.from));
                if (p.high == q.high)
                    weld(p.to, q.to);
                else if (p.high > q.high)
                    p.between.push_back(std::make_pair(q.high, q.to));
                else
                    q.between.push_back(std::make_pair(p.high, p.to));
            }
        for (int side = 0; side < 2; ++side)
        {
            std::vector<Side>& all = side ? b : a;
            for (std::size_t i = 0; i < all.size(); ++i)
            {
                Side& one = all[i];
                if (one.between.empty())
                    continue;
                std::sort(one.between.begin(), one.between.end());
                std::vector<int> corners;
                for (std::size_t k = 0; k < one.between.size(); ++k)
                {
                    if (k && one.between[k].first == one.between[k - 1].first)
                        weld(one.between[k].second, one.between[k - 1].second);
                    else
                        corners.push_back(one.between[k].second);
                }
                if (loop[polygons[one.polygon].first + one.edge] != one.from)
                    std::reverse(corners.begin(), corners.end());
                more[one.polygon].push_back(std::make_pair(one.edge, corners));
            }
        }
    }

    // corners that became one: their mean height
    {
        std::vector<double> sum(m_cells.size(), 0);
        std::vector<int> count(m_cells.size(), 0);
        for (std::size_t i = 0; i < m_cells.size(); ++i)
            sum[root(static_cast<int>(i))] += m_cells[i].y, ++count[root(static_cast<int>(i))];
        for (std::size_t i = 0; i < m_cells.size(); ++i)
            if (count[i])
                m_cells[i].y = static_cast<float>(sum[i] / count[i]);
    }
    std::vector<int> corners;
    for (std::size_t i = 0; i < polygons.size(); ++i)
    {
        const Polygon& polygon = polygons[i];
        const std::unordered_map<int, std::vector<std::pair<int, std::vector<int> > > >::const_iterator extra = more.find(static_cast<int>(i));
        corners.clear();
        for (int e = 0; e < polygon.count; ++e)
        {
            corners.push_back(root(loop[polygon.first + e]));
            if (extra != more.end())
                for (std::size_t k = 0; k < extra->second.size(); ++k)
                    if (extra->second[k].first == e)
                        for (std::size_t c = 0; c < extra->second[k].second.size(); ++c)
                            corners.push_back(root(extra->second[k].second[c]));
        }
        corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
        while (corners.size() > 1 && corners.front() == corners.back())
            corners.pop_back();
        if (corners.size() < 3 || corners.size() > 200)
            continue;
        double area = 0;
        for (std::size_t c = 0; c < corners.size(); ++c)
        {
            const Vertex &a = m_cells[corners[c]], &b = m_cells[corners[(c + 1) % corners.size()]];
            area += a.x * b.z - b.x * a.z;
        }
        if (area > 0)                       // the way round the engine's point test wants
            std::reverse(corners.begin(), corners.end());
        Polygon out = polygon;
        out.first = static_cast<int>(m_loop.size());
        out.count = static_cast<int>(corners.size());
        m_loop.insert(m_loop.end(), corners.begin(), corners.end());
        m_polygons.push_back(out);
    }
    m_points.resize(m_cells.size());
    for (std::size_t i = 0; i < m_cells.size(); ++i)
    {
        const Point p = {static_cast<float>(m_x + m_cells[i].x * m_set.cell), m_cells[i].y, static_cast<float>(m_z + m_cells[i].z * m_set.cell)};
        m_points[i] = p;
    }
    std::vector<Vertex>().swap(m_cells);
    std::vector<int>().swap(m_parent);
}

void Builder::neighbours()
{
    m_neighbour.assign(m_loop.size(), kNone);
    std::unordered_map<std::uint64_t, std::pair<int, int> > open;       // edge as seen from its other side: polygon, corner
    open.reserve(m_loop.size());
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
    {
        const Polygon& polygon = m_polygons[i];
        for (int e = 0; e < polygon.count; ++e)
        {
            const std::uint64_t a = m_loop[polygon.first + e], b = m_loop[polygon.first + (e + 1) % polygon.count];
            const std::unordered_map<std::uint64_t, std::pair<int, int> >::iterator other = open.find(a << 32 | b);
            if (other != open.end())
            {
                m_neighbour[polygon.first + e] = other->second.first;
                m_neighbour[m_polygons[other->second.first].first + other->second.second] = static_cast<std::uint32_t>(i);
                open.erase(other);
            }
            else
                open[b << 32 | a] = std::make_pair(static_cast<int>(i), e);
        }
    }
}

Point Builder::centre(int polygon) const
{
    Point sum = {0, 0, 0};
    const Polygon& p = m_polygons[polygon];
    for (int e = 0; e < p.count; ++e)
    {
        const Point& c = m_points[m_loop[p.first + e]];
        sum.x += c.x / p.count, sum.y += c.y / p.count, sum.z += c.z / p.count;
    }
    return sum;
}

float edgeDistance(const Point& a, const Point& b, const Point& p)
{
    const float dx = b.x - a.x, dz = b.z - a.z, length = dx * dx + dz * dz;
    float t = length > 0 ? ((p.x - a.x) * dx + (p.z - a.z) * dz) / length : 0;
    t = std::min(1.0f, std::max(0.0f, t));
    const float x = a.x + dx * t - p.x, z = a.z + dz * t - p.z;
    return std::sqrt(x * x + z * z);
}

void Builder::keepReached(const std::vector<Point>& seeds, Result& result)
{
    // which piece each polygon belongs to
    std::vector<int> piece(m_polygons.size(), -1);
    int pieces = 0;
    std::vector<int> stack;
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
    {
        if (piece[i] >= 0)
            continue;
        stack.push_back(static_cast<int>(i));
        piece[i] = pieces;
        while (!stack.empty())
        {
            const Polygon polygon = m_polygons[stack.back()];
            stack.pop_back();
            for (int e = 0; e < polygon.count; ++e)
            {
                const std::uint32_t next = m_neighbour[polygon.first + e];
                if (next != kNone && piece[next] < 0)
                    piece[next] = pieces, stack.push_back(static_cast<int>(next));
            }
        }
        ++pieces;
    }
    std::vector<double> size(pieces, 0);
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
    {
        const Polygon& polygon = m_polygons[i];
        double twice = 0;
        for (int e = 0; e < polygon.count; ++e)
        {
            const Point &a = m_points[m_loop[polygon.first + e]], &b = m_points[m_loop[polygon.first + (e + 1) % polygon.count]];
            twice += (a.x - m_x) * (b.z - m_z) - (b.x - m_x) * (a.z - m_z);
        }
        size[piece[i]] += std::fabs(twice) * 0.5;
    }
    // the nearest one to each start point
    const float square = 16.0f;
    std::unordered_map<std::int64_t, std::vector<int> > grid;
    std::vector<float> nearest(seeds.size(), 1.0e9f);
    std::vector<int> found(seeds.size(), -1);
    for (std::size_t s = 0; s < seeds.size(); ++s)
    {
        const std::int64_t x = static_cast<std::int64_t>(std::floor(seeds[s].x / square)), z = static_cast<std::int64_t>(std::floor(seeds[s].z / square));
        for (int k = 0; k < 9; ++k)
            grid[(x + k % 3 - 1) * 100000 + z + k / 3 - 1].push_back(static_cast<int>(s));
    }
    std::vector<int> near;
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
    {
        const Polygon& polygon = m_polygons[i];
        if (size[piece[i]] < m_set.smallestPiece)
            continue;
        near.clear();
        for (int e = 0; e < polygon.count; ++e)
        {
            const Point& c = m_points[m_loop[polygon.first + e]];
            const std::unordered_map<std::int64_t, std::vector<int> >::const_iterator at =
                grid.find(static_cast<std::int64_t>(std::floor(c.x / square)) * 100000 + static_cast<std::int64_t>(std::floor(c.z / square)));
            if (at != grid.end())
                near.insert(near.end(), at->second.begin(), at->second.end());
        }
        std::sort(near.begin(), near.end());
        near.erase(std::unique(near.begin(), near.end()), near.end());
        for (std::size_t n = 0; n < near.size(); ++n)
        {
            const Point& seed = seeds[near[n]];
            float distance = 1.0e9f, height = 0;
            bool inside = true;
            for (int e = 0; e < polygon.count; ++e)
            {
                const Point &a = m_points[m_loop[polygon.first + e]], &b = m_points[m_loop[polygon.first + (e + 1) % polygon.count]];
                distance = std::min(distance, edgeDistance(a, b, seed));
                inside = inside && (b.x - a.x) * (seed.z - a.z) - (b.z - a.z) * (seed.x - a.x) <= 0;
                height += a.y / polygon.count;
            }
            if (inside)
                distance = 0;
            const float up = seed.y - height;               // a start point is often a little above its ground
            if (up < -2.5f || up > 6.0f || distance > m_set.seedDistance)
                continue;
            distance += std::fabs(up) * 0.5f;
            if (distance < nearest[near[n]])
                nearest[near[n]] = distance, found[near[n]] = static_cast<int>(i);
        }
    }
    std::vector<char> keep(pieces, 0);
    result.seeds = static_cast<int>(seeds.size());
    result.reached = 0;
    for (std::size_t s = 0; s < seeds.size(); ++s)
        if (found[s] >= 0)
            keep[piece[found[s]]] = 1, ++result.reached;

    std::vector<int> number(m_polygons.size(), -1), point(m_points.size(), -1);
    std::vector<Polygon> polygons;
    std::vector<int> loop;
    std::vector<std::uint32_t> neighbour;
    std::vector<Point> points;
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
        if (keep[piece[i]])
            number[i] = static_cast<int>(polygons.size()), polygons.push_back(m_polygons[i]);
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
    {
        if (number[i] < 0)
            continue;
        Polygon& polygon = polygons[number[i]];
        const int first = polygon.first;
        polygon.first = static_cast<int>(loop.size());
        for (int e = 0; e < polygon.count; ++e)
        {
            int& corner = point[m_loop[first + e]];
            if (corner < 0)
                corner = static_cast<int>(points.size()), points.push_back(m_points[m_loop[first + e]]);
            loop.push_back(corner);
            const std::uint32_t next = m_neighbour[first + e];
            neighbour.push_back(next == kNone ? kNone : static_cast<std::uint32_t>(number[next]));
        }
    }
    m_polygons.swap(polygons);
    m_loop.swap(loop);
    m_neighbour.swap(neighbour);
    m_points.swap(points);

    m_normals.resize(m_polygons.size());
    m_areas.resize(m_polygons.size());
    result.area = 0;
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
    {
        const Polygon& polygon = m_polygons[i];
        double nx = 0, ny = 0, nz = 0;
        const Point o = m_points[m_loop[polygon.first]];
        for (int e = 0; e < polygon.count; ++e)
        {
            const Point &a = m_points[m_loop[polygon.first + e]], &b = m_points[m_loop[polygon.first + (e + 1) % polygon.count]];
            const double ax = a.x - o.x, ay = a.y - o.y, az = a.z - o.z, bx = b.x - o.x, by = b.y - o.y, bz = b.z - o.z;
            nx += ay * bz - az * by;
            ny += az * bx - ax * bz;
            nz += ax * by - ay * bx;
        }
        const double length = std::sqrt(nx * nx + ny * ny + nz * nz);
        const double sign = ny < 0 ? -1 : 1;
        const Point normal = {static_cast<float>(length > 0 ? sign * nx / length : 0), static_cast<float>(length > 0 ? sign * ny / length : 1),
                              static_cast<float>(length > 0 ? sign * nz / length : 0)};
        m_normals[i] = normal;
        m_areas[i] = static_cast<float>(std::fabs(ny) * 0.5);
        result.area += m_areas[i];
    }
}

// ---------------------------------------------------------------------------------------------------------------------------
// The route graph: polygons in groups ("clusters"), and the ways from one group to the next ("portals")

void Builder::makeClusters(float area, int most)
{
    const std::size_t count = m_polygons.size();
    for (std::size_t i = 0; i < count; ++i)
        m_polygons[i].cluster = -1;
    // water apart from land, and each destroyable part by itself
    std::vector<int> kind(count);
    std::vector<Point> middle(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        kind[i] = m_polygons[i].part * 2 + (m_polygons[i].material == kDeepWater ? 1 : 0);
        middle[i] = centre(static_cast<int>(i));
    }
    std::vector<std::vector<int> > clusters;
    std::vector<float> size;
    const float far = std::sqrt(area) * 0.75f;
    typedef std::pair<float, int> Next;
    for (std::size_t start = 0; start < count; ++start)
    {
        if (m_polygons[start].cluster >= 0)
            continue;
        const int id = static_cast<int>(clusters.size());
        clusters.push_back(std::vector<int>());
        size.push_back(0);
        std::priority_queue<Next, std::vector<Next>, std::greater<Next> > open;
        open.push(Next(0.0f, static_cast<int>(start)));
        while (!open.empty() && static_cast<int>(clusters[id].size()) < most && size[id] < area)
        {
            const int polygon = open.top().second;
            open.pop();
            if (m_polygons[polygon].cluster >= 0)
                continue;
            m_polygons[polygon].cluster = id;
            clusters[id].push_back(polygon);
            size[id] += m_areas[polygon];
            for (int e = 0; e < m_polygons[polygon].count; ++e)
            {
                const std::uint32_t next = m_neighbour[m_polygons[polygon].first + e];
                if (next == kNone || m_polygons[next].cluster >= 0 || kind[next] != kind[start])
                    continue;
                const float dx = middle[next].x - middle[start].x, dz = middle[next].z - middle[start].z;
                const float distance = std::sqrt(dx * dx + dz * dz);
                if (distance <= far)
                    open.push(Next(distance, static_cast<int>(next)));
            }
        }
    }
    // the crumbs between them go to a neighbour
    std::vector<std::pair<float, int> > small;
    for (std::size_t i = 0; i < clusters.size(); ++i)
        if (static_cast<int>(clusters[i].size()) < most / 4 && size[i] < area / 4)
            small.push_back(std::make_pair(size[i], static_cast<int>(i)));
    std::sort(small.begin(), small.end());
    for (std::size_t s = 0; s < small.size(); ++s)
    {
        const int id = small[s].second;
        if (static_cast<int>(clusters[id].size()) >= most / 4 || size[id] >= area / 4)
            continue;
        std::map<int, float> border;
        for (std::size_t i = 0; i < clusters[id].size(); ++i)
        {
            const Polygon& polygon = m_polygons[clusters[id][i]];
            for (int e = 0; e < polygon.count; ++e)
            {
                const std::uint32_t next = m_neighbour[polygon.first + e];
                if (next == kNone || m_polygons[next].cluster == id || kind[next] != kind[clusters[id][0]])
                    continue;
                const int other = m_polygons[next].cluster;
                if (static_cast<int>(clusters[other].size() + clusters[id].size()) > most * 3 / 2 || size[other] + size[id] > area * 1.5f)
                    continue;
                const Point &a = m_points[m_loop[polygon.first + e]], &b = m_points[m_loop[polygon.first + (e + 1) % polygon.count]];
                border[other] += std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
            }
        }
        int best = -1;
        float longest = 0;
        for (std::map<int, float>::const_iterator b = border.begin(); b != border.end(); ++b)
            if (b->second > longest)
                longest = b->second, best = b->first;
        if (best < 0)
            continue;
        for (std::size_t i = 0; i < clusters[id].size(); ++i)
            m_polygons[clusters[id][i]].cluster = best;
        clusters[best].insert(clusters[best].end(), clusters[id].begin(), clusters[id].end());
        size[best] += size[id];
        clusters[id].clear();
        size[id] = 0;
    }
    m_clusters.clear();
    for (std::size_t i = 0; i < clusters.size(); ++i)
    {
        if (clusters[i].empty())
            continue;
        for (std::size_t p = 0; p < clusters[i].size(); ++p)
            m_polygons[clusters[i][p]].cluster = static_cast<int>(m_clusters.size());
        m_clusters.push_back(Cluster());
        m_clusters.back().polygons.swap(clusters[i]);
    }
}

// False when there are more than the engine's 16-bit numbers hold.
bool Builder::makePortals()
{
    struct Edge
    {
        int polygon[2], corner[2];
        Point middle;
        float length;
    };
    std::map<std::pair<int, int>, std::vector<Edge> > borders;
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
    {
        const Polygon& polygon = m_polygons[i];
        for (int e = 0; e < polygon.count; ++e)
        {
            const std::uint32_t next = m_neighbour[polygon.first + e];
            if (next == kNone || m_polygons[next].cluster <= polygon.cluster)
                continue;
            const int a = m_loop[polygon.first + e], b = m_loop[polygon.first + (e + 1) % polygon.count];
            const Point &p = m_points[a], &q = m_points[b];
            const Edge edge = {{static_cast<int>(i), static_cast<int>(next)}, {a, b},
                               {(p.x + q.x) * 0.5f, (p.y + q.y) * 0.5f, (p.z + q.z) * 0.5f},
                               std::sqrt((p.x - q.x) * (p.x - q.x) + (p.z - q.z) * (p.z - q.z))};
            borders[std::make_pair(polygon.cluster, m_polygons[next].cluster)].push_back(edge);
        }
    }
    m_crossings.clear();
    for (std::size_t i = 0; i < m_clusters.size(); ++i)
        m_clusters[i].crossings.clear();
    for (std::map<std::pair<int, int>, std::vector<Edge> >::iterator border = borders.begin(); border != borders.end(); ++border)
    {
        std::vector<Edge>& edges = border->second;
        std::vector<int> group(edges.size());
        for (std::size_t i = 0; i < edges.size(); ++i)
            group[i] = static_cast<int>(i);
        for (bool changed = true; changed;)
        {
            changed = false;
            for (std::size_t i = 0; i < edges.size(); ++i)
                for (std::size_t j = i + 1; j < edges.size(); ++j)
                    if (group[i] != group[j]
                        && (edges[i].corner[0] == edges[j].corner[0] || edges[i].corner[0] == edges[j].corner[1]
                            || edges[i].corner[1] == edges[j].corner[0] || edges[i].corner[1] == edges[j].corner[1]))
                        group[i] = group[j] = std::min(group[i], group[j]), changed = true;
        }
        for (std::size_t g = 0; g < edges.size(); ++g)
        {
            float x = 0, z = 0, length = 0;
            for (std::size_t i = 0; i < edges.size(); ++i)
                if (group[i] == static_cast<int>(g))
                    x += edges[i].middle.x * edges[i].length, z += edges[i].middle.z * edges[i].length, length += edges[i].length;
            if (length <= 0)
                continue;
            x /= length;
            z /= length;
            int best = -1;
            float nearest = 1.0e9f;
            for (std::size_t i = 0; i < edges.size(); ++i)
            {
                if (group[i] != static_cast<int>(g))
                    continue;
                // in the middle of the way over, but not where it is narrow
                const float dx = edges[i].middle.x - x, dz = edges[i].middle.z - z;
                const float distance = std::sqrt(dx * dx + dz * dz) - std::min(edges[i].length, 4.0f) * 0.5f;
                if (distance < nearest)
                    nearest = distance, best = static_cast<int>(i);
            }
            const Edge& edge = edges[best];
            const Crossing crossing = {{border->first.first, border->first.second}, {edge.polygon[0], edge.polygon[1]}, edge.middle};
            const int id = static_cast<int>(m_crossings.size());
            m_crossings.push_back(crossing);
            m_clusters[border->first.first].crossings.push_back(id);
            m_clusters[border->first.second].crossings.push_back(id);
        }
    }
    const std::size_t types = m_set.costs.size();
    std::size_t costs = 0;
    for (std::size_t i = 0; i < m_clusters.size(); ++i)
        costs += m_clusters[i].crossings.size() * (m_clusters[i].crossings.size() + 1) / 2 * types;
    return m_clusters.size() < 65000 && m_crossings.size() * 2 * types < 65000 && costs < 65000;
}

// From each way into a cluster to each other one, for each cost type: over the middles of the edges, as the engine's search goes.
void Builder::portalCosts()
{
    m_costs.clear();
    m_firstCost.assign(m_clusters.size(), 0);
    std::vector<int> gateOf(m_loop.size(), -1);
    typedef std::pair<float, int> Next;
    for (std::size_t c = 0; c < m_clusters.size(); ++c)
    {
        const Cluster& cluster = m_clusters[c];
        const int portals = static_cast<int>(cluster.crossings.size());
        m_firstCost[c] = static_cast<unsigned int>(m_costs.size());
        if (portals < 2)
            continue;
        // the places between which it goes: inner edges, then the portals
        std::vector<Point> at;
        std::map<int, std::vector<int> > places;            // of each polygon
        for (std::size_t i = 0; i < cluster.polygons.size(); ++i)
        {
            const Polygon& polygon = m_polygons[cluster.polygons[i]];
            for (int e = 0; e < polygon.count; ++e)
            {
                const std::uint32_t next = m_neighbour[polygon.first + e];
                if (next == kNone || m_polygons[next].cluster != static_cast<int>(c) || static_cast<int>(next) < cluster.polygons[i])
                    continue;
                const Point &a = m_points[m_loop[polygon.first + e]], &b = m_points[m_loop[polygon.first + (e + 1) % polygon.count]];
                const Point middle = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
                places[cluster.polygons[i]].push_back(static_cast<int>(at.size()));
                places[static_cast<int>(next)].push_back(static_cast<int>(at.size()));
                at.push_back(middle);
            }
        }
        const int inner = static_cast<int>(at.size());
        std::vector<std::vector<int> > polygonsOf(inner + portals);
        for (int p = 0; p < portals; ++p)
        {
            const Crossing& crossing = m_crossings[cluster.crossings[p]];
            places[crossing.polygon[crossing.cluster[0] == static_cast<int>(c) ? 0 : 1]].push_back(inner + p);
            at.push_back(crossing.at);
        }
        for (std::map<int, std::vector<int> >::const_iterator p = places.begin(); p != places.end(); ++p)
            for (std::size_t i = 0; i < p->second.size(); ++i)
                polygonsOf[p->second[i]].push_back(p->first);
        for (std::size_t type = 0; type < m_set.costs.size(); ++type)
            for (int from = 0; from < portals; ++from)
            {
                std::vector<float> cost(at.size(), 1.0e9f);
                std::priority_queue<Next, std::vector<Next>, std::greater<Next> > open;
                cost[inner + from] = 0;
                open.push(Next(0.0f, inner + from));
                while (!open.empty())
                {
                    const Next next = open.top();
                    open.pop();
                    if (next.first > cost[next.second])
                        continue;
                    for (std::size_t p = 0; p < polygonsOf[next.second].size(); ++p)
                    {
                        const int polygon = polygonsOf[next.second][p];
                        const float price = material(static_cast<int>(type), polygon);
                        if (price < 0)
                            continue;
                        const std::vector<int>& others = places[polygon];
                        for (std::size_t o = 0; o < others.size(); ++o)
                        {
                            const Point &a = at[next.second], &b = at[others[o]];
                            const float sum = next.first + price * std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)
                                                                             + (a.z - b.z) * (a.z - b.z));
                            if (sum < cost[others[o]])
                                cost[others[o]] = sum, open.push(Next(sum, others[o]));
                        }
                    }
                }
                for (int to = from + 1; to < portals; ++to)
                    m_costs.push_back(cost[inner + to] < 1.0e9f ? cost[inner + to] : -1.0f);
            }
    }
}

// ---------------------------------------------------------------------------------------------------------------------------
// The tree the engine finds a polygon with, and the files

bool Builder::touches(int id, float x, float z, float size) const
{
    const float slack = 0.02f;
    const float low[2] = {x - slack, z - slack}, high[2] = {x + size + slack, z + size + slack};
    const Polygon& polygon = m_polygons[id];
    bool left = true, right = true, below = true, above = true;
    for (int e = 0; e < polygon.count; ++e)
    {
        const Point& c = m_points[m_loop[polygon.first + e]];
        left = left && c.x < low[0];
        right = right && c.x > high[0];
        below = below && c.z < low[1];
        above = above && c.z > high[1];
    }
    if (left || right || below || above)
        return false;
    for (int e = 0; e < polygon.count; ++e)
    {
        // the whole square on the outer side of one edge
        const Point &a = m_points[m_loop[polygon.first + e]], &b = m_points[m_loop[polygon.first + (e + 1) % polygon.count]];
        const float dx = b.x - a.x, dz = b.z - a.z;
        const float nearX = dz > 0 ? high[0] : low[0], nearZ = dx > 0 ? low[1] : high[1];
        if (dx * (nearZ - a.z) - dz * (nearX - a.x) > 0)
            return false;
    }
    return true;
}

void Builder::node(std::size_t self, float x, float z, float size, int depth, const std::vector<int>& polygons)
{
    if (polygons.size() <= 4 || (depth >= 9 && polygons.size() <= 60) || depth >= 13)
    {
        Node& leaf = m_nodes[self];
        leaf.leaf = 1;
        leaf.count = static_cast<unsigned char>(std::min<std::size_t>(255, polygons.size()));
        leaf.first = static_cast<std::uint32_t>(m_leaves.size());
        for (int i = 0; i < leaf.count; ++i)
            m_leaves.push_back(static_cast<std::uint32_t>(polygons[i]));
        return;
    }
    const float half = size * 0.5f;
    for (int child = 0; child < 4; ++child)
    {
        const float cx = x + ((child & 2) ? half : 0), cz = z + ((child & 1) ? half : 0);
        std::vector<int> in;
        for (std::size_t i = 0; i < polygons.size(); ++i)
            if (touches(polygons[i], cx, cz, half))
                in.push_back(polygons[i]);
        if (in.empty())
            continue;
        const std::size_t next = m_nodes.size();
        m_nodes[self].child[child] = static_cast<std::uint32_t>(next);
        m_nodes.push_back(Node());
        std::memset(&m_nodes.back(), 0, sizeof(Node));
        node(next, cx, cz, half, depth + 1, in);
    }
}

void Builder::makeNodes()
{
    m_minX = m_minZ = 1.0e9f;
    m_maxX = m_maxZ = -1.0e9f;
    for (std::size_t i = 0; i < m_points.size(); ++i)
    {
        m_minX = std::min(m_minX, m_points[i].x), m_maxX = std::max(m_maxX, m_points[i].x);
        m_minZ = std::min(m_minZ, m_points[i].z), m_maxZ = std::max(m_maxZ, m_points[i].z);
    }
    m_size = std::max(m_maxX - m_minX, m_maxZ - m_minZ);
    std::vector<int> all(m_polygons.size());
    for (std::size_t i = 0; i < all.size(); ++i)
        all[i] = static_cast<int>(i);
    m_nodes.assign(1, Node());
    std::memset(&m_nodes[0], 0, sizeof(Node));
    m_leaves.clear();
    node(0, m_minX, m_minZ, m_size, 0, all);
}

class Bytes
{
public:
    explicit Bytes(std::vector<unsigned char>& out) : m_out(out) {}
    void raw(const void* data, std::size_t size)
    {
        const unsigned char* const p = static_cast<const unsigned char*>(data);
        m_out.insert(m_out.end(), p, p + size);
    }
    void number(std::uint32_t value) { raw(&value, 4); }
    void small(std::uint32_t value) { const std::uint16_t v = static_cast<std::uint16_t>(value); raw(&v, 2); }
    void real(float value) { raw(&value, 4); }
    void byte(unsigned char value) { m_out.push_back(value); }

private:
    std::vector<unsigned char>& m_out;
};

void Builder::write(Result& result) const
{
    // QuadTree::readFromFile, after QuadTreeManager's number of islands
    Bytes tree(result.tree);
    tree.number(1);
    tree.number(3);
    tree.real(m_minX), tree.real(m_minZ), tree.real(m_maxX), tree.real(m_maxZ), tree.real(m_size);
    tree.number(static_cast<std::uint32_t>(m_nodes.size()));
    tree.raw(&m_nodes[0], m_nodes.size() * sizeof(Node));
    tree.number(static_cast<std::uint32_t>(m_polygons.size()));
    for (std::size_t i = 0; i < m_polygons.size(); ++i)
    {
        tree.byte(static_cast<unsigned char>(m_polygons[i].count));
        tree.byte(m_polygons[i].material);
        tree.small(m_polygons[i].cluster);
        tree.number(m_polygons[i].first);
        tree.raw(&m_normals[i], 12);
    }
    tree.number(static_cast<std::uint32_t>(m_leaves.size()));
    tree.raw(&m_leaves[0], m_leaves.size() * 4);
    tree.number(static_cast<std::uint32_t>(m_points.size()));
    tree.raw(&m_points[0], m_points.size() * 12);
    tree.number(static_cast<std::uint32_t>(m_loop.size()));
    tree.raw(&m_loop[0], m_loop.size() * 4);
    tree.number(static_cast<std::uint32_t>(m_neighbour.size()));
    tree.raw(&m_neighbour[0], m_neighbour.size() * 4);

    // ClusterGraph::readFromFile
    Bytes graph(result.graph);
    const std::size_t types = m_set.costs.size();
    graph.number(5);
    graph.number(static_cast<std::uint32_t>(m_clusters.size()));
    std::uint32_t firstPolygon = 0, firstPortal = 0;
    for (std::size_t i = 0; i < m_clusters.size(); ++i)
    {
        graph.number(firstPolygon);
        graph.number(static_cast<std::uint32_t>(m_clusters[i].polygons.size()));
        graph.small(firstPortal);
        graph.small(static_cast<std::uint32_t>(m_clusters[i].crossings.size()));
        graph.small(m_firstCost[i]);
        graph.byte(1);
        graph.byte(0);
        firstPolygon += static_cast<std::uint32_t>(m_clusters[i].polygons.size());
        firstPortal += static_cast<std::uint32_t>(m_clusters[i].crossings.size() * types);
    }
    graph.number(firstPolygon);
    for (std::size_t i = 0; i < m_clusters.size(); ++i)
        for (std::size_t p = 0; p < m_clusters[i].polygons.size(); ++p)
            graph.number(m_clusters[i].polygons[p]);
    graph.number(firstPortal);
    for (std::size_t i = 0; i < m_clusters.size(); ++i)
        for (std::size_t type = 0; type < types; ++type)
            for (std::size_t p = 0; p < m_clusters[i].crossings.size(); ++p)
            {
                const Crossing& crossing = m_crossings[m_clusters[i].crossings[p]];
                const int own = crossing.cluster[0] == static_cast<int>(i) ? 0 : 1;
                const bool open = material(static_cast<int>(type), crossing.polygon[0]) >= 0 && material(static_cast<int>(type), crossing.polygon[1]) >= 0;
                const Point nowhere = {0, 0, 0};
                graph.raw(open ? &crossing.at : &nowhere, 12);
                graph.small(open ? crossing.cluster[1 - own] : 0xFFFF);
                graph.small(0);
                // the same polygon in the lists of both clusters: getCorrespongingPortalInNeighbour finds one by the other
                graph.number(open ? crossing.polygon[0] : kNone);
            }
    graph.number(static_cast<std::uint32_t>(m_costs.size()));
    if (!m_costs.empty())
        graph.raw(&m_costs[0], m_costs.size() * 4);
}

bool Builder::run(const std::vector<Point>& seeds, Result& result)
{
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    if (m_in.width < 2 || m_in.depth < 2 || m_in.heights.size() < static_cast<std::size_t>(m_in.width) * m_in.depth || m_set.costs.empty())
    {
        result.error = "no ground";
        return false;
    }
    prepareWater();
    prepareBounds();
    sortTriangles();
    std::vector<Tile> tiles(static_cast<std::size_t>(m_tilesX) * m_tilesZ);
    for (std::size_t i = 0; i < tiles.size(); ++i)
        tiles[i].x = static_cast<int>(i) % m_tilesX, tiles[i].z = static_cast<int>(i) / m_tilesX;
    std::atomic<int> next(0), failed(0);
    const int count = static_cast<int>(tiles.size());
    int threads = m_set.threads > 0 ? m_set.threads : static_cast<int>(std::thread::hardware_concurrency());
    threads = std::max(1, std::min(threads, 16));
    const auto work = [&]() {
        for (int i = next++; i < count && !failed; i = next++)
            if (!buildTile(tiles[i]))
                failed = 1;
    };
    std::vector<std::thread> others;
    for (int i = 1; i < threads; ++i)
        others.push_back(std::thread(work));
    work();
    for (std::size_t i = 0; i < others.size(); ++i)
        others[i].join();
    std::vector<std::vector<int> >().swap(m_solids);
    if (failed)
    {
        result.error = "not enough memory";
        return false;
    }
    join(tiles);
    neighbours();
    keepReached(seeds, result);
    if (m_polygons.empty())
    {
        result.error = "no ground a start point stands on";
        return false;
    }
    float area = m_set.clusterArea;
    int most = m_set.clusterPolygons;
    bool fits = false;
    for (int i = 0; i < 8 && !fits; ++i, area *= 1.6f, most = most * 8 / 5)
    {
        makeClusters(area, most);
        fits = makePortals();
    }
    if (!fits)
    {
        result.error = "too large";
        return false;
    }
    portalCosts();
    makeNodes();
    write(result);
    result.polygons = static_cast<int>(m_polygons.size());
    result.vertices = static_cast<int>(m_points.size());
    result.clusters = static_cast<int>(m_clusters.size());
    result.portals = static_cast<int>(m_crossings.size());
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return true;
}

} // namespace

// The slope, headroom and radius of the two are the level's own (aiPathFinding.* in its AI files); these are only the usual ones.
Settings Settings::infantry()
{
    Settings s;
    s.cell = 0.25f;
    s.cellHeight = 0.05f;
    s.slope = 43.0f * 0.0174533f;
    s.stairs = 46.0f * 0.0174533f;
    s.step = 0.3f;
    s.headroom = 1.9f;
    s.radius = 0.25f;
    s.waterDepth = 0.5f;
    s.ford = 0;
    s.maxEdge = 8.0f;
    s.heightError = 0.55f;
    s.clusterArea = 300.0f;
    s.clusterPolygons = 40;
    s.seedDistance = 5.0f;
    s.smallestPiece = 60.0f;
    s.threads = 0;
    return s;
}

Settings Settings::vehicle()
{
    Settings s = infantry();
    s.cell = 0.4f;
    s.cellHeight = 0.1f;
    s.slope = 20.0f * 0.0174533f;
    s.stairs = 0;
    s.ford = 1.0f;
    s.step = 0.5f;
    s.headroom = 3.5f;
    s.radius = 2.4f;
    s.maxEdge = 14.0f;
    s.heightError = 0.6f;
    s.clusterArea = 900.0f;
    s.seedDistance = 12.0f;
    s.smallestPiece = 2500.0f;
    return s;
}

bool build(const Survey& survey, const Settings& settings, const std::vector<Point>& seeds, Result& result)
{
    result = Result();
    Builder builder(survey, settings);
    return builder.run(seeds, result);
}

} // namespace navmesh
