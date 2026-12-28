// Runs NavBuilder on a survey file without a game: tools for development, not part of the app.
//   navtest <survey> <foot|vehicle> <output folder> [name=value ...]       writes Infantry.qtr/.clb or Vehicle.qtr/.clb
// The survey file comes from navmesh/test/survey.py, which reads a level of the player's own copy.

#include "../NavBuilder.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace {

struct File
{
    std::FILE* f;
    explicit File(const char* path) : f(std::fopen(path, "rb")) {}
    ~File() { if (f) std::fclose(f); }
    int number() { int v = 0; if (std::fread(&v, 4, 1, f) != 1) std::exit(2); return v; }
    float real() { float v = 0; if (std::fread(&v, 4, 1, f) != 1) std::exit(2); return v; }
    template <class T> void list(std::vector<T>& out)
    {
        out.resize(static_cast<std::size_t>(number()));
        if (!out.empty() && std::fread(&out[0], sizeof(T), out.size(), f) != out.size()) std::exit(2);
    }
};

void save(const std::string& path, const std::vector<unsigned char>& data)
{
    std::FILE* const f = std::fopen(path.c_str(), "wb");
    if (!f) std::exit(3);
    std::fwrite(&data[0], 1, data.size(), f);
    std::fclose(f);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 4) return 1;
    File in(argv[1]);
    if (!in.f) return 1;
    navmesh::Survey level;
    level.originX = in.real(), level.originZ = in.real(), level.step = in.real();
    level.width = in.number(), level.depth = in.number();
    in.list(level.heights);
    in.list(level.water);
    in.list(level.solids);
    in.list(level.waterMeshes);
    const int parts = in.number();
    for (int i = 0; i < parts; ++i)
    {
        navmesh::Part part;
        for (int k = 0; k < 16; ++k) part.place[k] = in.real();
        part.low.x = in.real(), part.low.y = in.real(), part.low.z = in.real();
        part.high.x = in.real(), part.high.y = in.real(), part.high.z = in.real();
        level.parts.push_back(part);
    }
    const int areas = in.number();
    for (int i = 0; i < areas; ++i)
    {
        navmesh::Area area;
        area.excludes = in.number() != 0;
        in.list(area.corners);
        level.areas.push_back(area);
    }
    std::vector<navmesh::Point> foot, vehicle;
    in.list(foot);
    in.list(vehicle);
    const bool drives = !std::strcmp(argv[2], "vehicle");
    navmesh::Settings set = drives ? navmesh::Settings::vehicle() : navmesh::Settings::infantry();
    const float infantry[9] = {-1, 1, 1, 1.5f, 6, 1000, 1, 1000, 1}, tank[9] = {-1, 1, 1, 1.5f, -1, 1000, 1, 1000, 1},
                armed[9] = {-1, 1, 1, 1, 2, 1000, 1, 1000, 1}, boat[9] = {-1, -1, -1, -1, 1, 1000, 1, 1000, 1};
    navmesh::Costs costs;
    if (drives)
    {
        std::memcpy(costs.material, tank, sizeof(tank)), set.costs.push_back(costs);
        std::memcpy(costs.material, armed, sizeof(armed)), set.costs.push_back(costs);
        std::memcpy(costs.material, boat, sizeof(boat)), set.costs.push_back(costs);
    }
    else
        std::memcpy(costs.material, infantry, sizeof(infantry)), set.costs.push_back(costs);
    std::map<std::string, float*> names;
    names["cell"] = &set.cell, names["cellHeight"] = &set.cellHeight, names["slope"] = &set.slope, names["stairs"] = &set.stairs, names["step"] = &set.step;
    names["headroom"] = &set.headroom, names["radius"] = &set.radius, names["maxEdge"] = &set.maxEdge;
    names["heightError"] = &set.heightError, names["clusterArea"] = &set.clusterArea, names["seedDistance"] = &set.seedDistance;
    for (int i = 4; i < argc; ++i)
        if (char* const value = std::strchr(argv[i], '='))
        {
            *value = 0;
            if (!std::strcmp(argv[i], "threads")) set.threads = std::atoi(value + 1);
            else if (names.count(argv[i])) *names[argv[i]] = static_cast<float>(std::atof(value + 1));
        }
    navmesh::Result out;
    const bool good = navmesh::build(level, set, drives ? vehicle : foot, out);
    std::printf("%s %s: %d polygons, %d corners, %d clusters, %d portals, %.1f ha, seeds %d/%d, tree %.1f MB, graph %.1f MB, %.1f s %s\n",
                argv[2], good ? "ok" : "FAILED", out.polygons, out.vertices, out.clusters, out.portals, out.area / 1.0e4, out.reached, out.seeds,
                out.tree.size() / 1.0e6, out.graph.size() / 1.0e6, out.seconds, out.error.c_str());
    if (!good) return 4;
    const std::string base = std::string(argv[3]) + (drives ? "/Vehicle" : "/Infantry");
    save(base + ".qtr", out.tree);
    save(base + ".clb", out.graph);
    return 0;
}
