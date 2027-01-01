// The smarter drivers (sim/ai/pace_ai.h): the racing line and the plan on a made-up road, the option's values, and with a
// disc their laps against the game's own drivers', the same race twice, and copies of a field.

#include "test_framework.h"

#include "base/file.h"

#include "gt4r/sim/ai/pace_practice.h"
#include "gt4r/sim/ai/run.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>

using namespace gt4r;
using gt3r::ee::F;

namespace {

Disc* gt4_disc() {
    for (Disc* d : test::reference_discs())
        if (d->info().game == Game::GT4 && sim::Program::load(*d).known()) return d;
    return nullptr;
}

// A flat oval, 12 m wide: two straights of 300 m joined by half circles of 60 m radius, walls 1 m past its edges when asked.
constexpr double kStraight = 300, kRadius = 60, kHalfWidth = 6, kPi = 3.14159265358979;
double off_center(double x, double y) { // (from the oval's middle line)
    const double cx = x < 0 ? 0 : x > kStraight ? kStraight : x;
    return std::hypot(x - cx, y) - kRadius;
}
sim::ai::PacePath oval(unsigned threads = 1) {
    std::vector<F> xs, ys;
    for (int i = 0; i < 300; ++i) xs.push_back(F(float(i))), ys.push_back(F(float(-kRadius)));
    const int arc = int(kPi * kRadius);
    for (int i = 0; i < arc; ++i) {
        const double a = -kPi / 2 + kPi * i / arc;
        xs.push_back(F(float(kStraight + kRadius * std::cos(a)))), ys.push_back(F(float(kRadius * std::sin(a))));
    }
    for (int i = 0; i < 300; ++i) xs.push_back(F(float(kStraight - i))), ys.push_back(F(float(kRadius)));
    for (int i = 0; i < arc; ++i) {
        const double a = kPi / 2 + kPi * i / arc;
        xs.push_back(F(float(kRadius * std::cos(a)))), ys.push_back(F(float(kRadius * std::sin(a))));
    }
    sim::ai::PaceRoad road;
    road.threads = threads;
    road.ground = [](F x, F y, F, sim::ai::PaceRoad::Ground& g) {
        g.height = F(0.0f), g.road = std::fabs(off_center(x.host(), y.host())) < kHalfWidth, g.kerb = false;
        return true;
    };
    return sim::ai::pace_path(xs, ys, F(0.0f), F(float(2 * kStraight + 2 * kPi * kRadius)), road);
}

bool same(const sim::ai::FieldRun& a, const sim::ai::FieldRun& b) {
    if (a.seconds != b.seconds || a.cars.size() != b.cars.size()) return false;
    for (size_t i = 0; i < a.cars.size(); ++i)
        if (a.cars[i].laps != b.cars[i].laps || a.cars[i].top_speed != b.cars[i].top_speed || a.cars[i].incidents.car_hits != b.cars[i].incidents.car_hits) return false;
    return true;
}
std::vector<sim::ai::FieldCar> stock(Disc& disc, const std::vector<std::string>& labels) {
    db::SpecDb db = sim::ai::open_specdb(disc);
    const sim::Program program = sim::Program::load(disc);
    std::vector<sim::ai::FieldCar> cars(labels.size());
    for (size_t i = 0; i < labels.size(); ++i) {
        cars[i].name = labels[i];
        CHECK(sim::stock_car(db, program, labels[i], cars[i].entry.equipment));
    }
    return cars;
}

} // namespace

TEST(smart_drivers_racing_line) {
    const sim::ai::PacePath path = oval();
    CHECK(path.ok());
    if (!path.ok()) return;
    double length = 0, tightest = 0, turned = 0;
    bool on = true;
    const sim::ai::PacePoint* at = nullptr;
    for (const sim::ai::PacePoint& p : path.p) {
        length += p.len.host(), turned += p.kappa.host() * p.len.host();
        if (const double k = std::fabs(double(p.kappa.host())); tightest < k) tightest = k, at = &p;
        if (std::fabs(off_center(p.x.host(), p.y.host())) > kHalfWidth) on = false;
        if (p.room_l.host() < 0 || p.room_r.host() < 0) on = false;
    }
    std::printf("  %zu points, %.1f m, tightest %.1f m at (%.1f, %.1f)\n", path.p.size(), length, 1 / tightest, double(at->x.host()), double(at->y.host()));
    CHECK(on);                                  // on the road all the way round
    CHECK(std::fabs(turned - 2 * kPi) < 0.05);  // once round, to the left
    CHECK(1 / tightest > 50);                   // (a line hugging the inside: 55 m)
    CHECK(length < 2 * kStraight + 2 * kPi * kRadius + 25);
}

TEST(smart_drivers_plan) {
    const sim::ai::PacePath path = oval();
    CHECK(path.ok());
    if (!path.ok()) return;
    sim::ai::PaceProfile prof;
    prof.m = {F(10.0f), F(0.0f), F(9.0f)};
    sim::ai::pace_speeds(path, prof, F(50.0f));
    CHECK(prof.v.size() == path.p.size());
    float least = 1e9f, most = 0;
    bool within = true;
    for (size_t i = 0; i < prof.v.size(); ++i) {
        const float v = prof.v[i].host(), next = prof.v[(i + 1) % prof.v.size()].host();
        least = std::min(least, v), most = std::max(most, v);
        if (v * v * std::fabs(path.p[i].kappa.host()) > 10.5f) within = false;                  // the corner's grip
        if ((v * v - next * next) / (2 * path.p[i].len.host()) > 9.5f) within = false;          // the brakes
    }
    CHECK(within);
    CHECK(most <= 50.001f && most > 45);
    CHECK(least > 20 && least < 32); // (60 m at 10 m/s2: 24.5 m/s; the line is a little wider)
    // Practice: a lap within the limit raises the plan, a point over it lowers it.
    sim::ai::PaceCar st;
    st.seen.assign(path.p.size(), 2), st.used.assign(path.p.size(), F(0.6f));
    const std::vector<F> before = prof.v;
    CHECK(sim::ai::pace_learn(path, prof, st, F(50.0f)) == 0);
    size_t slowest = 0;
    for (size_t i = 0; i < before.size(); ++i)
        if (before[i] < before[slowest]) slowest = i;
    CHECK(before[slowest] < prof.v[slowest]);
    const std::vector<F> raised = prof.v;
    st.seen.assign(path.p.size(), 2), st.used.assign(path.p.size(), F(1.0f)), st.seen[slowest] = 3;
    CHECK(sim::ai::pace_learn(path, prof, st, F(50.0f)) == 1);
    CHECK(prof.v[slowest] < raised[slowest]);
}

TEST(smart_drivers_option) {
    std::map<std::string, std::variant<s32, float, std::string>> options;
    CHECK(sim::ai::SmartOption::level(options) == -1);
    for (int level = 0; level < sim::ai::kPaceLevels; ++level) {
        options[sim::ai::SmartOption::kKey] = sim::ai::SmartOption::value(level);
        CHECK(sim::ai::SmartOption::level(options) == level);
        if (level) CHECK(sim::ai::pace_level_share(level - 1) < sim::ai::pace_level_share(level));
    }
    for (s32 bad : {0, 100, 105, 9901, -1}) {
        options[sim::ai::SmartOption::kKey] = bad;
        CHECK(sim::ai::SmartOption::level(options) == -1);
    }
    options[sim::ai::SmartOption::kKey] = std::string("101");
    CHECK(sim::ai::SmartOption::level(options) == -1);
}

TEST(smart_drivers_kept_plan) {
    const sim::ai::PacePath path = oval();
    sim::ai::PaceProfile plan;
    plan.m = {F(10.0f), F(0.001f), F(9.0f)}, plan.wide_exit = true, plan.brake_scale = F(0.9f);
    sim::ai::pace_speeds(path, plan, F(50.0f));
    for (size_t i = 0; i < plan.scale.size(); ++i) plan.scale[i] = F(1.0f + float(i % 7) * 0.01f);
    plan.aim.assign(plan.scale.size(), F(-0.25f));
    const std::string file = "smart_drivers_test.plan";
    CHECK(sim::ai::save_plan(file, plan));
    const std::shared_ptr<sim::ai::PaceProfile> back = sim::ai::load_plan(file, path.p.size());
    CHECK(back != nullptr);
    if (back) {
        bool same = back->scale.size() == plan.scale.size() && back->aim.size() == plan.aim.size() && back->wide_exit && back->brake_scale.bits == plan.brake_scale.bits &&
                    back->m.lat.bits == plan.m.lat.bits && back->m.lat_k.bits == plan.m.lat_k.bits && back->m.brake.bits == plan.m.brake.bits;
        for (size_t i = 0; same && i < plan.scale.size(); ++i) same = back->scale[i].bits == plan.scale[i].bits && back->aim[i].bits == plan.aim[i].bits;
        CHECK(same);
    }
    CHECK(sim::ai::load_plan(file, path.p.size() + 1) == nullptr); // (another line's)
    std::optional<gt3r::Bytes> bytes = gt3r::read_host_file(file);
    CHECK(bytes.has_value());
    if (bytes) {
        (*bytes)[60] ^= 1;
        CHECK(gt3r::write_host_file(file, *bytes));
        CHECK(sim::ai::load_plan(file, path.p.size()) == nullptr); // (a changed byte)
        bytes->resize(bytes->size() / 2);
        CHECK(gt3r::write_host_file(file, *bytes));
        CHECK(sim::ai::load_plan(file, path.p.size()) == nullptr); // (cut short)
    }
    std::remove(file.c_str());
    CHECK(sim::ai::load_plan(file, path.p.size()) == nullptr);
}

TEST(smart_drivers_kept_line) {
    const sim::ai::PacePath path = oval();
    const auto same = [](const sim::ai::PacePath& a, const sim::ai::PacePath& b) {
        if (a.p.size() != b.p.size() || a.lap.bits != b.lap.bits) return false;
        return std::equal(a.p.begin(), a.p.end(), b.p.begin(), [](const sim::ai::PacePoint& p, const sim::ai::PacePoint& q) { return std::memcmp(&p, &q, sizeof p) == 0; });
    };
    CHECK(same(path, oval(3))); // (the road asked on three threads: the same line)
    const std::string file = "smart_drivers_test_line.plan";
    CHECK(sim::ai::save_line(file, path));
    CHECK(same(sim::ai::load_line(file), path));
    CHECK(sim::ai::load_plan(file, path.p.size()) == nullptr);
    std::remove(file.c_str());
    CHECK(!sim::ai::load_line(file).ok());
}

TEST(smart_drivers_disc_race) {
    Disc* disc = gt4_disc();
    if (!disc) SKIP("needs the Gran Turismo 4 disc (GT4R_DISC)");
    const std::vector<sim::ai::FieldCar> cars = stock(*disc, {"civic_r_98", "nsx_r_02", "civic_r_98"});
    const sim::ai::SmartRun pro{3, {}, 2};
    sim::ai::clear_practice();
    const sim::ai::FieldRun off = sim::ai::run_field(*disc, "tsukuba", cars, 2);
    const sim::ai::FieldRun on = sim::ai::run_field(*disc, "tsukuba", cars, 2, {}, 0, {}, {}, pro);
    CHECK(on.smart_cars == 3);
    for (size_t i = 0; i < cars.size(); ++i) {
        CHECK(on.cars[i].finished && off.cars[i].finished);
        std::printf("  %-12s %.2f s, the game's driver %.2f s\n", cars[i].name.c_str(), on.cars[i].total, off.cars[i].total);
        CHECK(on.cars[i].total < off.cars[i].total);
    }
    // The race again, its practice done again on another number of threads (as a replay loaded later does): to the bit.
    sim::ai::clear_practice();
    CHECK(same(on, sim::ai::run_field(*disc, "tsukuba", cars, 2, {}, 0, {}, {}, {3, {}, 1})));
    // Off again after it: the game's drivers as before.
    CHECK(same(off, sim::ai::run_field(*disc, "tsukuba", cars, 2)));
}
