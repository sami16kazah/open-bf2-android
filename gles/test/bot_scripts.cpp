// What the bots get when a mod's AI/AIDefault.ai is missing, empty or incomplete. The two functions are the engine's own,
// cut out of GameLogic.cpp by tools/test_bot_scripts.sh; the console here knows only the lines they depend on.
#include <cstdio>
#include <map>
#include <sstream>
#include <string>

static int failed, sides, bots, maps, scripts;
static std::map<std::string, std::string> files;

static bool runFile(std::string name, const std::string& folder)
{
    name = name[0] == '/' ? name.substr(1) : folder + name;
    const std::map<std::string, std::string>::const_iterator f = files.find(name);
    if (f == files.end()) return false;
    ++scripts;
    std::istringstream text(f->second);
    std::string line;
    while (std::getline(text, line))
    {
        std::istringstream words(line);
        std::string command, value;
        words >> command >> value;
        if (command == "aiSettings.setNSides") sides = std::stoi(value);
        if (command == "aiSettings.setMaxNBots") bots = std::stoi(value);
        if (command == "aiPathfinding.createMap") ++maps;
        if (command == "run") runFile(value, name.substr(0, name.rfind('/') + 1));
    }
    return true;
}
static bool runScript(const std::string& file) { return runFile(file, "mods/zcf/"); }

namespace ai {
struct IAISettings { int getNSides() const { return sides; } int getMaxNBots() const { return bots; } };
struct IAISettingsModifier { void setNSides(int n) { sides = n; } };
struct IAIPathfindingCourier { int getNumberOfVehicles() const { return maps; } };
}
struct Singletons
{
    void* getSimpleSingleton(const std::string& name) const
    {
        static ai::IAISettings settings;
        static ai::IAISettingsModifier modifier;
        static ai::IAIPathfindingCourier courier;
        return name == "IAISettings" ? static_cast<void*>(&settings) : name == "IAISettingsModifier" ? static_cast<void*>(&modifier)
             : name == "IAIPathfindingCourier" ? static_cast<void*>(&courier) : nullptr;
    }
};
static const Singletons* classManager = new Singletons;

#include "bot_scripts.inl"

static const char* const OWN = "aiSettings.setNSides 2\naiSettings.setMaxNBots 99\nrun AIPathfinding.ai\n";
static const char* const PATHS = "aiPathfinding.createMap Infantry\naiPathfinding.createMap Vehicle\n";

// mod: the played mod's AIDefault.ai (null: it has none)
static void play(const char* what, const char* mod, bool modPaths, bool base, int wantSides, int wantBots, int wantMaps, int wantScripts)
{
    files.clear();
    if (base) files["mods/bf2/AI/AIDefault.ai"] = "aiSettings.setNSides 2\naiSettings.setMaxNBots 15\nrun AIPathfinding.ai\n";
    if (base) files["mods/bf2/AI/AIPathfinding.ai"] = PATHS;
    if (mod) files["mods/zcf/AI/AIDefault.ai"] = mod;
    if (modPaths) files["mods/zcf/AI/AIPathfinding.ai"] = PATHS;
    sides = maps = scripts = 0;
    bots = -1;
    runBotSettings();
    const bool ok = sides == wantSides && bots == wantBots && maps == wantMaps && scripts == wantScripts;
    if (!ok) ++failed;
    std::printf("%s%s\n", ok ? "ok      " : "FAILED  ", what);
    if (!ok) std::printf("        got %d sides, %d bots, %d maps, %d scripts\n", sides, bots, maps, scripts);
}

int main()
{
    play("a complete mod: only its own files", OWN, true, true, 2, 99, 2, 2);
    play("no file: Battlefield 2's", nullptr, false, true, 2, 15, 2, 2);
    play("an empty file: Battlefield 2's", "", false, true, 2, 15, 2, 3);
    play("only comments: Battlefield 2's", "rem nothing\n", true, true, 2, 15, 2, 3);
    play("no line for the sides: 2, the rest is the mod's", "aiSettings.setMaxNBots 99\nrun AIPathfinding.ai\n", true, true, 2, 99, 2, 2);
    play("no path maps: the mod's own file for them", "aiSettings.setNSides 2\naiSettings.setMaxNBots 99\n", true, true, 2, 99, 2, 2);
    play("no path maps and no file: Battlefield 2's", "aiSettings.setNSides 2\naiSettings.setMaxNBots 99\n", false, true, 2, 99, 2, 2);
    play("one side, or three: 2", "aiSettings.setNSides 3\naiSettings.setMaxNBots 99\nrun AIPathfinding.ai\n", true, true, 2, 99, 2, 2);
    play("nothing anywhere: still two sides", nullptr, false, false, 2, -1, 0, 0);
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
