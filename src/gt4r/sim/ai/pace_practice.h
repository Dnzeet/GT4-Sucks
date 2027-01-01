#pragma once

// The smarter drivers' practice (pace_ai.h): before the race each different car drives the course alone, and its plan is
// corrected after every lap until it is at the car's limit (Race Edition's src/sim/exact/race.cpp, pace_practice).
//
// The same cars on the same course always find the same plans, on any machine and in any number of threads: a replay needs only
// to know that the drivers were on and at which level. Plans found are kept for the run of the game (a restart, the replay
// after the race and the next race with the same cars take them at once), and in files for the next (SmartSetup::store).

#include "gt4r/sim/ai/drivers.h"

#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace gt4r::sim::ai {

// The race option that turns them on (it goes with the race's other options into its replays): the level + 1 plus 100 x the
// rules' version, which a change to the driving must raise. 0 or none: off.
struct SmartOption {
    static constexpr const char* kKey = "gt4r_smart_drivers";
    static constexpr s32 kRules = 1;
    static s32 value(int level) { return 100 * kRules + level + 1; }
    // The level asked for, -1 off (an unknown version's too).
    static int level(const std::map<std::string, std::variant<s32, float, std::string>>& options);
};

struct SmartSetup {
    const Session* race = nullptr;
    const Field* field = nullptr;
    const course::AiData* data = nullptr;
    const Program* program = nullptr;
    std::vector<size_t> cars; // the computer's cars to plan for
    int level = 3;
    std::string rules; // what else of the race changes a car's grip, as bytes (its class grips): part of what a plan is kept under
    // A session of that car alone on the race's course, at rest on the grid (asked for on the caller's thread).
    std::function<std::unique_ptr<Session>(size_t car)> alone;
    // Called on the caller's thread every few hundredths of a second while the cars practice.
    std::function<void(size_t done, size_t total)> waiting;
    unsigned threads = 0; // 0: as many as the machine has less two, at most 8
    // The folder the plans are kept in between runs of the game (empty: none), and the build that finds them: another build's
    // are not taken, as its cars may drive differently.
    std::string store, build;
};

// The plans, null where the course has no racing line for them.
std::shared_ptr<const PaceShared> smart_plans(const SmartSetup& s);

// How long a car practices (seconds of its driving), and what came of it, for checks.
struct PracticeReport {
    double seconds = 0, best_lap = 0;
    int laps = 0;
};
std::shared_ptr<const PaceProfile> practice(Session& session, Field& field, const PacePath& path, PracticeReport* report = nullptr);
void clear_practice();

// A kept plan's file: its learned part, for a path of `points` points. Load: null when it is not one, or not whole.
bool save_plan(const std::string& file, const PaceProfile& plan);
std::shared_ptr<PaceProfile> load_plan(const std::string& file, size_t points);
// The same of a course's line (load: not ok() then).
bool save_line(const std::string& file, const PacePath& path);
PacePath load_line(const std::string& file);

} // namespace gt4r::sim::ai
