// Two crashes of the engine with stand-ins around its own functions, cut out of the sources by tools/test_squad_water.sh:
// a new squad while all nine are taken (HudSquad.cpp, BF2HudManager.cpp), and water that stands still (Terrain.cpp).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <string>
#include <vector>
static int checks, failed;
static void check(const char* what, bool ok) { ++checks; if (!ok) ++failed; std::printf("%s%s\n", ok ? "ok      " : "FAILED  ", what); }

// ---- squads: team 1's players by squad, and what the game says
static std::map<int, int> members;                 // squad -> players
static std::map<int, std::string> names;           // squad -> its name
static std::vector<std::string> said, sent;
struct ISquadInfo { std::string name; const std::string& getSquadName() const { return name; } };
struct Player { int squad = 0; bool commander = false; int getTeam() { return 1; } int getSquadId() { return squad; } int getId() { return 7; } bool getIsCommander() { return commander; } };
static Player me; static Player* local = &me;
namespace world {
using IPlayer = Player;
struct Players {
    Player* getLocalHumanPlayer() { return local; }
    int getNrOfPlayersInSquad(int, int s) { return members.count(s) ? members[s] : 0; }
    std::vector<int> getPlayersInSquad(int t, int s) { return std::vector<int>(std::size_t(getNrOfPlayersInSquad(t, s))); }
};
static Players all; static Players* playerManager = &all;
}
struct ISquadManager {
    std::map<int, ISquadInfo> infos;
    ISquadInfo* getSquadInfo(int, int s) { if (!names.count(s)) return nullptr; infos[s].name = names[s]; return &infos[s]; }
    void setSquadName(int, int squad, int, const std::string& name, bool) { sent.push_back(std::to_string(squad) + " " + name); members[squad] = 1; names[squad] = name; me.squad = squad; }
};
static ISquadManager squads; static void* squadManager = &squads;
struct Sound { void playSound(const std::string&) {} }; static Sound sound; static Sound* g_bfSound = &sound;
struct HudSquad {
    bool m_createVisible = false;
    void finishSquadCreate(); std::string getAvailableSquadName(int team, unsigned int index); void setCreateMode(bool) { m_createVisible = false; }
    void leaveAndReinvite() { if (--members[me.squad] <= 0) { members.erase(me.squad); names.erase(me.squad); } me.squad = 0; }
};
struct BF2HudManager {
    std::string m_field0c0; HudSquad* m_field138 = nullptr;
    int findEmptySquad(int team); void createSquad(std::string name);
    void setSquadEditText(const std::string& s) { m_field0c0 = s; } std::string getSquadEditText() { return m_field0c0; }
    void submitSquadCreate() { createSquad(m_field0c0); m_field0c0 = ""; }
    std::wstring getLocalizedString(const char* s) { return std::wstring(s, s + std::char_traits<char>::length(s)); }
    void addServerChat(const std::wstring& s, int) { said.push_back(std::string(s.begin(), s.end())); }
};
static HudSquad squad; static BF2HudManager manager, *hudManager = &manager;
#include "squads.inl"
static void fill(int count) { members.clear(); names.clear(); said.clear(); sent.clear(); me = Player(); squad = HudSquad(); manager.m_field0c0 = "";
    for (int i = 1; i <= count; ++i) { members[i] = 4; names[i] = defaultSquadNames[i]; } }

// ---- water
struct EngineTexture { int number; };
namespace dx9rend { using ::EngineTexture; }
struct TerrainWaterFrameList {
    TerrainWaterFrameList() {} EngineTexture* frames[16]; int frameCount; float phase;
#include "water_phase.inl"
    EngineTexture* currentFrame() const; EngineTexture* nextFrame() const; float frameBlend() const;
};
#include "water.inl"

int main()
{
    manager.m_field138 = &squad;
    fill(3); squad.finishSquadCreate();
    check("a free squad: the fourth, with its name", sent == std::vector<std::string>{"4 " + defaultSquadNames[4]} && said.empty());
    fill(9); squad.finishSquadCreate();
    check("all nine taken: a message, no squad", sent.empty() && said == std::vector<std::string>{"HUD_HUD_SQUAD_MAX_REACHED"});
    fill(9); me.squad = 5; squad.finishSquadCreate();
    check("in a full game's squad with others: stays in it", sent.empty() && said.size() == 1 && me.squad == 5 && members[5] == 4);
    fill(9); me.squad = 5; members[5] = 1; squad.finishSquadCreate();
    check("alone in one of nine: takes it again", sent.size() == 1 && sent[0].rfind("5 ", 0) == 0 && said.empty());
    fill(9); manager.createSquad("");
    check("the console's way, all taken: nothing", sent.empty());
    fill(9); me.squad = 9; members[9] = 1; manager.createSquad("");
    check("the console's way, alone in the ninth: the ninth", sent == std::vector<std::string>{"9 " + defaultSquadNames[9]});
    fill(9); local = nullptr; squad.finishSquadCreate(); local = &me;
    check("no player: nothing", sent.empty());
    fill(0); check("a name far outside is the last one", squad.getAvailableSquadName(1, 0xFFFFFFFFu) == defaultSquadNames[26]);
    fill(3); names[1] = defaultSquadNames[25]; names[2] = defaultSquadNames[26];
    check("the last names taken: no name after them", squad.getAvailableSquadName(1, 25) == defaultSquadNames[26]);

    EngineTexture t[16]; for (int i = 0; i < 16; ++i) t[i].number = i;
    TerrainWaterFrameList w; for (int i = 0; i < 16; ++i) w.frames[i] = &t[i];
    w.frameCount = 8;
    const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    bool still = true;
    for (float p : {inf, -inf, nan, 1.0f, 2.0e9f, -2.0e9f, -1.0f}) { w.phase = p; w.keepInCycle(); still &= w.phase == 0.0f && w.currentFrame() == &t[0] && w.nextFrame() == &t[1] && w.frameBlend() == 0.0f; }
    check("a phase that is no number: the first picture, still", still);
    bool same = true, inside = true;
    for (int count = 1; count <= 16; ++count) for (int i = 0; i < 4096; ++i) {
        w.frameCount = count; const float p = float(i) / 4096; w.phase = p; w.keepInCycle(); same &= w.phase == p;
        w.phase = -p; w.keepInCycle(); inside &= w.phase >= 0 && w.phase < 1 && w.currentFrame()->number < count && w.nextFrame()->number < count;
    }
    w.phase = std::nextafter(1.0f, 0.0f); w.keepInCycle(); for (int count = 1; count <= 16; ++count) { w.frameCount = count; inside &= w.currentFrame()->number < count; }
    w.phase = -1.0e-12f; w.keepInCycle(); inside &= w.phase == 0.0f;
    check("a normal phase stays as it is", same);
    check("no phase leaves the pictures", inside);
    std::printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
