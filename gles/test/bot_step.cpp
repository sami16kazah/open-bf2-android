// A bot step that its vehicle type does not allow (AIBehaviours.ai), with stand-ins around the engine's own functions, cut
// out of the sources by tools/test_bot_step.sh: BAPInterpreter.cpp, the two combiners, and BotMain.cpp's plan execution.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <map>
#include <sstream>
#include <string>
static int checks, failed;
static void check(const char* what, bool ok) { ++checks; if (!ok) ++failed; std::printf("%s%s\n", ok ? "ok      " : "FAILED  ", what); }
static std::string logged; static int lines;
static int note(std::FILE*, const char* format, ...) { char text[600]; va_list a; va_start(a, format); std::vsnprintf(text, sizeof text, format, a); va_end(a); logged = text; return ++lines; }

enum BAPStatementType : int { BAPSTParallel = 0, BAPSTSerial = 1, BAPSTMoveTo = 7, BAPSTICChangeVehicle = 29 };
enum BotLodLevel { BotLodFull = 0 };
static std::ostream& operator<<(std::ostream& out, BAPStatementType type) { return out << (type == BAPSTICChangeVehicle ? "ICChangeVehicle" : "?"); }
enum DebugType { DebugTypeError = 6 };
// The engine's Debug ends the game once an error message is complete.
struct Debug { Debug(DebugType, const char*, int, const char*) {} ~Debug() { std::printf("FAILED  the game ends here:%s\n", text.str().c_str()); std::exit(2); }
    std::ostringstream text; template <class T> Debug& operator<<(const T& v) { text << v; return *this; } };

struct IPIUnit { int type; int getEquipmentType() { return type; } };
struct Information { IPIUnit unit; bool hasUnit; IPIUnit* getUnit() { return hasUnit ? &unit : nullptr; } };
struct InformationManager { std::map<unsigned, Information> all; Information* getInformation(unsigned h) { return all.count(h) ? &all[h] : nullptr; } };
static InformationManager informations, *informationManager = &informations;
namespace guardlog { inline bool count(unsigned int& hits) { ++hits; return hits <= 5 || hits % 100 == 0; } }

struct Bot;
struct BotScript { virtual bool execute(Bot*, bool& ok, bool& finished) = 0; virtual ~BotScript() {} };
struct PlanInterpreter { virtual ~PlanInterpreter() {} virtual bool execute(BotScript*, Bot*, bool&, bool&) = 0; };
struct Bot { virtual ~Bot() {} bool isJustSpawned() { return false; } BotLodLevel getLodLevel() { return BotLodFull; } std::string getName() { return "S. Strandberg"; }
    unsigned getBotId() { return 28; } bool wounded = false; bool getManDown() { return wounded; } unsigned equipment = 1; unsigned getCurrentEquipment() { return equipment; } };
struct BotMain : Bot { PlanInterpreter* m_planInterpreter = nullptr; PlanInterpreter* getPlanInterpreter() { return m_planInterpreter; }
    BotScript* m_activePlan = nullptr; bool m_planInvalid = false; void step(); };
struct BAPStatement : BotScript { virtual BAPStatementType getId() const = 0; virtual unsigned long long getControls() { return 0; } };
struct BAPEntry { virtual bool execute(BotScript*, Bot*, bool&, bool&) = 0; };

struct BAPInterpreter : PlanInterpreter { unsigned long long active[3] = {}; unsigned long long* m_active = active; BAPEntry* row[45][3] = {}; BAPEntry** rows[45]; BAPEntry*** m_entries = rows;
    BAPInterpreter() { for (int i = 0; i < 45; ++i) rows[i] = row[i]; } void allow(int type) { active[0] |= 1ULL << type; } bool execute(BotScript*, Bot*, bool&, bool&); };
struct BAPCombinerSerial : BAPStatement { std::list<BAPStatement*> m_statements; std::list<BAPStatement*>::iterator m_current; bool m_waitForChild = true;
    BAPCombinerSerial(std::list<BAPStatement*> s) : m_statements(s) { m_current = m_statements.begin(); } BAPStatementType getId() const { return BAPSTSerial; } bool execute(Bot*, bool&, bool&); };
struct BAPCombinerParallel : BAPStatement { std::list<BAPStatement*> m_statements; std::list<BAPStatement*>::iterator m_current; std::list<bool> m_isFinished; bool m_waitForChild = false, m_neverFinish = false;
    BAPCombinerParallel(std::list<BAPStatement*> s) : m_statements(s), m_isFinished(s.size(), false) {} BAPStatementType getId() const { return BAPSTParallel; } bool execute(Bot*, bool&, bool&); };
#define printf_to_log note
#include "bot_step.inl"

struct Step : BAPStatement { BAPStatementType id; int runs = 0; Step(BAPStatementType i) : id(i) {} BAPStatementType getId() const { return id; }
    bool execute(Bot*, bool& ok, bool& finished) { ++runs; ok = true; finished = false; return true; } };

int main()
{
    informations.all[1] = Information{{3}, true}; informations.all[2] = Information{{14}, true}; informations.all[3] = Information{{0}, false};
    BAPInterpreter onFoot, other;                   // the second type may do everything but change its vehicle
    for (int type : {0, 1, 7, 29}) onFoot.allow(type);
    for (int type : {0, 1, 7}) other.allow(type);
    // BBPChange::createPlan on foot: serial(parallel(change vehicle, walk there))
    Step change(BAPSTICChangeVehicle), walk(BAPSTMoveTo); BAPCombinerParallel both({&change, &walk}); BAPCombinerSerial plan({&both});
    BotMain bot; bot.m_activePlan = &plan; bot.m_planInterpreter = &onFoot;
    bot.step();
    check("on foot the plan runs, nothing is logged", !bot.m_planInvalid && change.runs == 1 && walk.runs == 1 && lines == 0);
    bot.m_planInterpreter = &other; bot.equipment = 2; bot.wounded = true;
    bot.step();
    check("a type without the step: the game goes on and the plan is dropped", bot.m_planInvalid);
    check("the refused step itself did not run", change.runs == 1);
    check("the log names the bot, the step and the type", logged.find("S. Strandberg (bot 28) may not do step ICChangeVehicle (29) as equipment type 14, wounded, LOD 0") != std::string::npos);
    std::printf("        %s", logged.c_str());
    Step fresh(BAPSTMoveTo); BAPCombinerSerial next({&fresh}); bot.m_activePlan = &next; bot.m_planInvalid = false;
    bot.step();
    check("the next plan runs", !bot.m_planInvalid && fresh.runs == 1);
    bot.m_activePlan = &change; bot.wounded = false;
    for (unsigned e : {3u, 9u}) { bot.equipment = e; bot.step(); }
    check("equipment without a unit, or none at all, is no problem", logged.find("equipment type -1, LOD 0") != std::string::npos);
    for (int i = 0; i < 1000; ++i) bot.step();
    check("a bot that keeps trying does not fill the log", lines == 5 + 10);
    std::printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
