#include "gt4r/sim/ai/pace_practice.h"

#include "base/file.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <exception>
#include <mutex>
#include <thread>

namespace gt4r::sim::ai {

using gt3r::ee::F;

namespace {

// The plans found this run of the game, for one course at a time.
struct Cache {
    std::mutex m;
    std::string course;
    PacePath path;
    std::map<std::string, std::shared_ptr<const PaceProfile>> plans;
};
Cache& cache() {
    static Cache c;
    return c;
}

template <class T> void append(std::string& k, const T& v) { k.append(reinterpret_cast<const char*>(&v), sizeof v); }

// What of a course and its drivers' file makes the line.
std::string course_key(const Session& s, const course::AiData& data) {
    std::string k;
    const course::Runway& r = s.ground().road();
    append(k, r.length);
    for (const auto& v : r.vertices) append(k, v.pos.x), append(k, v.pos.y), append(k, v.pos.z);
    for (const auto& t : r.triangles) append(k, t.v), append(k, t.bits), append(k, t.kind);
    for (const auto& w : r.wall_vertices) append(k, w.pos.x), append(k, w.pos.z), append(k, w.tag);
    for (const auto& line : data.lines)
        for (const auto& p : line) append(k, p.x), append(k, p.y), append(k, p.radius);
    return k;
}
// What of a car as raced makes its plan: its spec and equipment, and its driver's parameters that the practice takes over. (Not
// those the game varies by the place on the grid, as the yaw gain: the practice has none of them, and with them in here cars of
// one model practiced up to three times.)
std::string car_key(const Session& s, const Field& f, size_t car) {
    std::string k;
    const auto& spec = s.spec(car).bytes;
    k.append(reinterpret_cast<const char*>(spec.data()), spec.size());
    Equipment e = s.equipment(car);
    std::fill_n(e.bytes.begin() + Equipment::Variation, 9, u8(0)); // (its paint does not matter: the paint table's row, and its number in the byte after it)
    k.append(reinterpret_cast<const char*>(e.bytes.data()), e.bytes.size());
    const Params& p = f.params(car);
    append(k, p.front_weight.bits), append(k, p.downforce.bits);
    for (F g : p.grip) append(k, g.bits);
    append(k, p.aids);
    return k;
}

u64 fnv(const std::string& s, u64 h) {
    for (char c : s) h = (h ^ u8(c)) * 0x100000001B3ull;
    return h;
}
std::string hex(u64 v) {
    std::string s(16, '0');
    for (int i = 15; i >= 0; --i, v >>= 4) s[size_t(i)] = "0123456789abcdef"[v & 15];
    return s;
}
// A plan's file: named by what it was found for.
std::string plan_file(const SmartSetup& s, const std::string& course, const std::string& car) {
    const std::string k = s.build + '\n' + std::to_string(SmartOption::kRules) + '\n' + std::to_string(course.size()) + '\n' + course + car;
    return s.store + "/" + hex(fnv(k, 0xCBF29CE484222325ull)) + hex(fnv(k, 0x9E3779B97F4A7C15ull)) + ".plan";
}
// The store kept small: its oldest files go when it holds more than 2,000 (some 40 MB).
void trim_store(const std::string& folder) {
    std::vector<std::pair<s64, std::string>> files;
    for (const gt3r::HostDirEntry& f : gt3r::host_dir_entries(folder))
        if (!f.dir && f.name.ends_with(".plan")) files.push_back({f.mtime, f.name});
    if (files.size() <= 2000) return;
    std::sort(files.begin(), files.end());
    for (size_t i = 0; i + 1500 < files.size(); ++i) gt3r::host_remove(folder + "/" + files[i].second);
}
constexpr char kPlanMark[8] = {'G', 'T', '4', 'P', 'L', 'A', 'N', '1'};
// A kept file: the mark, its words and their sum. One cut short or changed is known by the sum (read: empty) and found again.
bool write_words(const std::string& file, const std::vector<u32>& words) {
    std::string d(kPlanMark, sizeof kPlanMark);
    for (u32 w : words) append(d, w);
    append(d, fnv(d, 0xCBF29CE484222325ull));
    return gt3r::write_host_file(file, gt3r::ByteSpan(reinterpret_cast<const u8*>(d.data()), d.size()));
}
std::vector<u32> read_words(const std::string& file) {
    const std::optional<gt3r::Bytes> in = gt3r::read_host_file(file);
    if (!in || in->size() < sizeof kPlanMark + 8 || in->size() % 4 != 0 || std::memcmp(in->data(), kPlanMark, sizeof kPlanMark) != 0) return {};
    const std::string d(in->begin(), in->end() - 8);
    u64 sum;
    std::memcpy(&sum, in->data() + d.size(), 8);
    if (sum != fnv(d, 0xCBF29CE484222325ull)) return {};
    std::vector<u32> w((d.size() - sizeof kPlanMark) / 4);
    if (!w.empty()) std::memcpy(w.data(), d.data() + sizeof kPlanMark, w.size() * 4);
    return w;
}

} // namespace

int SmartOption::level(const std::map<std::string, std::variant<s32, float, std::string>>& options) {
    const auto it = options.find(kKey);
    if (it == options.end()) return -1;
    const s32* v = std::get_if<s32>(&it->second);
    if (!v || *v / 100 != kRules || *v % 100 < 1 || *v % 100 > kPaceLevels) return -1;
    return *v % 100 - 1;
}

void clear_practice() {
    Cache& c = cache();
    const std::lock_guard<std::mutex> lock(c.m);
    c.course.clear(), c.path = {}, c.plans.clear();
}

bool save_plan(const std::string& file, const PaceProfile& plan) {
    std::vector<u32> w{u32(plan.scale.size()), u32(plan.aim.size()), u32(plan.wide_exit), plan.m.lat.bits, plan.m.lat_k.bits, plan.m.brake.bits, plan.brake_scale.bits};
    for (F v : plan.scale) w.push_back(v.bits);
    for (F v : plan.aim) w.push_back(v.bits);
    return write_words(file, w);
}

std::shared_ptr<PaceProfile> load_plan(const std::string& file, size_t points) {
    const std::vector<u32> w = read_words(file);
    if (w.size() < 7 || w[0] != points || (w[1] != 0 && w[1] != w[0]) || w[2] > 1 || w.size() != 7 + size_t(w[0]) + w[1]) return nullptr;
    auto p = std::make_shared<PaceProfile>();
    p->wide_exit = w[2] != 0;
    p->m.lat = F::raw(w[3]), p->m.lat_k = F::raw(w[4]), p->m.brake = F::raw(w[5]), p->brake_scale = F::raw(w[6]);
    for (size_t i = 7; i < w.size(); ++i) (i < 7 + points ? p->scale : p->aim).push_back(F::raw(w[i]));
    return p;
}

bool save_line(const std::string& file, const PacePath& path) {
    std::vector<u32> w{u32(path.p.size()), path.lap.bits};
    for (const PacePoint& p : path.p)
        for (F v : {p.x, p.y, p.tx, p.ty, p.len, p.kappa, p.room_l, p.room_r}) w.push_back(v.bits);
    return write_words(file, w);
}

PacePath load_line(const std::string& file) {
    const std::vector<u32> w = read_words(file);
    PacePath out;
    if (w.size() < 2 || w.size() != 2 + size_t(w[0]) * 8) return out;
    out.lap = F::raw(w[1]), out.p.resize(w[0]);
    size_t at = 2;
    for (PacePoint& p : out.p)
        for (F* v : {&p.x, &p.y, &p.tx, &p.ty, &p.len, &p.kappa, &p.room_l, &p.room_r}) *v = F::raw(w[at++]);
    return out;
}

std::shared_ptr<const PaceProfile> practice(Session& session, Field& field, const PacePath& path, PracticeReport* report) {
    const size_t n = path.p.size();
    auto shared = std::make_shared<PaceShared>();
    auto prof = std::make_shared<PaceProfile>();
    prof->m = field.smart_guess(0);
    const F top = session.record(0).p.top_speed;
    pace_speeds(path, *prof, top);
    shared->path = path, shared->cars = {prof};
    field.set_smart(shared);
    PaceCar& st = field.smart_car(0);
    st.seen.assign(n, 0), st.used.assign(n, F()), st.hit.assign(n, 0);
    const auto forget = [&] {
        std::fill(st.seen.begin(), st.seen.end(), u8(0)), std::fill(st.used.begin(), st.used.end(), F()), std::fill(st.hit.begin(), st.hit.end(), s8(0));
    };
    const double a_step = session.step_seconds();
    // A first part learns the speeds; a second, from the best lap's plan, keeps the car off the kerbs and edges that lap met;
    // then the quickest plans, one eased a little and one running wide onto the long straights drive two laps each as they are,
    // and the best pair decides. On a long lap each part is shorter: about 20 minutes of driving in all.
    const double budget = 1200;
    const double lap_guess = double(path.lap.host()) / 35.0;
    const int whole = std::clamp(int(budget / lap_guess), 8, 28);
    const int first = std::max(4, whole * 12 / 28), second = whole * 8 / 28, keep = whole >= 20 ? 2 : 1;
    std::vector<std::pair<double, PaceProfile>> tops; // (the quickest first)
    std::vector<s8> best_hit;
    double best_score = 1e30;
    PaceProfile best;
    int done = 0, clean = 0, part2 = -1, trial_laps = -1;
    size_t trial = 0, trials = 0;
    double trial_score = 0, trial_best = 1e30, best_lap = 0, lap_start = 0;
    bool found = false;
    std::vector<race::CarInput> in(1);
    int lap = session.cars()[0].lap;
    const double limit = std::max(budget * 2, double(path.lap.host()) / 5.0 * 4);
    // Each corner's best attempt: the lap cut in stretches at the plan's fastest points, each stretch's time a lap, and the plan
    // that drove it quickest (with 0.03 s for every point over the limit).
    std::vector<size_t> cuts;
    std::vector<double> at(n, -1);
    std::vector<std::pair<double, PaceProfile>> pieces;
    const auto cut_up = [&] {
        const size_t reach = 40;
        for (size_t i = 0; i < n; ++i) {
            bool peak = cuts.empty() || i - cuts.back() > reach;
            for (size_t q = 1; q <= reach && peak; ++q)
                if (prof->v[i] < prof->v[(i + q) % n] || prof->v[i] < prof->v[(i + n - q) % n]) peak = false;
            if (peak) cuts.push_back(i);
        }
        pieces.assign(cuts.size(), {1e30, {}});
    };
    const auto keep_pieces = [&] { // (`at`: when each point was last passed)
        for (size_t c = 0; c < cuts.size(); ++c) {
            const size_t a = cuts[c], b = cuts[(c + 1) % cuts.size()];
            double took = at[b] - at[a];
            if (at[a] < 0 || at[b] < 0 || took <= 0) continue; // (the stretch over the line: the lap before's end is gone)
            for (size_t i = a; i != b; i = (i + 1) % n) took += 0.03 * (st.seen[i] & 1);
            if (took < pieces[c].first) pieces[c] = {took, *prof};
        }
    };
    const auto put_together = [&] {
        PaceProfile p = tops[0].second;
        for (size_t c = 0; c < cuts.size(); ++c) {
            if (pieces[c].first > 1e29) continue;
            for (size_t i = cuts[c]; i != cuts[(c + 1) % cuts.size()]; i = (i + 1) % n) {
                p.scale[i] = pieces[c].second.scale[i];
                if (!p.aim.empty()) p.aim[i] = pieces[c].second.aim.empty() ? F() : pieces[c].second.aim[i];
            }
        }
        pace_speeds(path, p, top);
        return p;
    };
    const auto begin_trials = [&] {
        if (cuts.size() > 1) tops.insert(tops.begin(), {0.0, put_together()});
        PaceProfile eased = tops[0].second, wide = tops[0].second;
        for (F& v : eased.scale) v = v * F(0.985f);
        pace_speeds(path, eased, top);
        wide.wide_exit = true;
        tops.push_back({0.0, std::move(eased)}), tops.push_back({0.0, std::move(wide)});
        trials = tops.size();
        *prof = tops[0].second, trial_laps = 0, trial_score = 0;
        forget();
    };
    s32 was_idx = -1;
    double t = 0;
    for (u64 k = 0; t < limit; ++k, t = double(k) * a_step) {
        field.step(session, in);
        const int now = session.cars()[0].lap;
        if (st.driving && st.idx != was_idx) {
            if (was_idx >= 0)
                for (size_t i = size_t(was_idx); i != size_t(st.idx) && (size_t(st.idx) + n - i) % n < 20;) i = (i + 1) % n, at[i] = t;
            was_idx = st.idx;
        }
        if (now <= lap) continue;
        lap = now;
        const double seconds = t - lap_start;
        lap_start = t;
        int over = 0, off = 0;
        for (u8 f : st.seen) over += f & 1;
        for (s8 h : st.hit) off += h == 2 || h == -2;
        if (trial_laps >= 0) {
            trial_score += seconds + 0.02 * (over + off);
            ++done, forget();
            if (++trial_laps < 2) continue;
            if (trial_score < trial_best) trial_best = trial_score, best = tops[trial].second, found = true, best_lap = seconds;
            if (++trial == trials) break;
            *prof = tops[trial].second, trial_laps = 0, trial_score = 0;
            continue;
        }
        // (the first lap starts from the grid and the second at a standing start's speed; the lap a new plan came in on: none scored)
        if (done >= 2 && (part2 < 0 || done > part2)) {
            const double score = seconds + 0.1 * over + 0.02 * off;
            const auto at = std::find_if(tops.begin(), tops.end(), [&](const auto& q) { return score < q.first; });
            if (at != tops.end() || int(tops.size()) < keep) tops.insert(at, {score, *prof});
            if (int(tops.size()) > keep) tops.pop_back();
            if (score < best_score) best_score = score, best_hit = st.hit;
            if (cuts.empty()) cut_up();
            keep_pieces();
        }
        if (part2 < 0) std::fill(st.hit.begin(), st.hit.end(), s8(0)); // (the first part does not move its aim)
        pace_learn(path, *prof, st, top);
        ++done;
        clean = over == 0 ? clean + 1 : 0;
        const bool enough = part2 >= 0 ? done >= part2 + second + 1 || (clean >= 2 && done >= part2 + 4) : (clean >= 2 && done >= 4) || done >= first;
        if (!enough || tops.empty()) continue;
        if (part2 >= 0 || second < 2 || std::all_of(best_hit.begin(), best_hit.end(), [](s8 h) { return h == 0; })) {
            begin_trials();
            continue;
        }
        part2 = done, clean = 0;
        *prof = cuts.size() > 1 ? put_together() : tops[0].second;
        prof->aim.assign(n, F());
        st.hit = best_hit;
        pace_keep_off(path, *prof, st);
    }
    if (report) report->seconds = t, report->best_lap = best_lap, report->laps = done;
    if (!found) { // (its trials never ended: the quickest lap's plan eased; without a lap at all the game's driver keeps the car)
        if (tops.empty()) return nullptr;
        best = tops[0].second;
        for (F& v : best.scale) v = v * F(0.97f);
        pace_speeds(path, best, top);
    }
    return std::make_shared<const PaceProfile>(std::move(best));
}

std::shared_ptr<const PaceShared> smart_plans(const SmartSetup& s) {
    if (!s.race || !s.field || !s.data || !s.program || !s.alone || s.cars.empty()) return nullptr;
    if (!s.race->gt4_rules() || s.race->loose() || s.race->course_kind() >= 2) return nullptr; // (dirt and snow: the game's drivers, who let the car slide)
    Cache& c = cache();
    const std::string course = course_key(*s.race, *s.data);
    auto out = std::make_shared<PaceShared>();
    out->level = std::clamp(s.level, 0, kPaceLevels - 1);
    out->cars.resize(s.race->cars().size());
    std::map<std::string, std::shared_ptr<const PaceProfile>> plans;
    bool known = false;
    {
        const std::lock_guard<std::mutex> lock(c.m);
        if (c.course == course) known = true, out->path = c.path, plans = c.plans;
    }
    const unsigned most = s.threads ? s.threads : unsigned(std::clamp(int(std::thread::hardware_concurrency()) - 2, 1, 8));
    if (!known) {
        const std::string file = s.store.empty() ? std::string() : plan_file(s, course, "the line");
        if (!file.empty()) out->path = load_line(file);
        if (!out->path.ok()) {
            out->path = s.field->smart_path(most);
            if (!file.empty() && out->path.ok()) gt3r::host_make_dir(s.store), save_line(file, out->path);
        }
    }
    if (!out->path.ok()) return nullptr;
    // Each different car once, set up here, then driven, several at once.
    struct Job {
        std::string key;
        std::unique_ptr<Session> session;
        std::unique_ptr<Field> field;
        std::shared_ptr<const PaceProfile> plan;
    };
    std::vector<Job> jobs;
    std::vector<std::string> keys;
    // (what the race's cars have in common: its rules, its steps a second and the game whose tables they drive by)
    std::string common = s.rules;
    append(common, s.race->step_rate().hz), append(common, s.program->release());
    for (bool b : {s.program->ours(), s.program->specii(), s.program->prologue_values()}) append(common, b);
    for (size_t car : s.cars) {
        keys.push_back(common + car_key(*s.race, *s.field, car));
        if (plans.count(keys.back())) continue;
        if (!s.store.empty())
            if (std::shared_ptr<PaceProfile> p = load_plan(plan_file(s, course, keys.back()), out->path.p.size())) {
                pace_speeds(out->path, *p, s.race->record(car).p.top_speed);
                plans[keys.back()] = std::move(p);
                continue;
            }
        plans[keys.back()] = nullptr;
        Job j;
        j.key = keys.back(), j.session = s.alone(car);
        if (!j.session) continue;
        Pace pace;
        pace.solo = true, pace.standing_start = true, pace.random_spread = false;
        const size_t only[1] = {0};
        j.field = std::make_unique<Field>(*j.session, *s.data, *s.program, only, pace);
        j.session->set_driver_aids(0, s.field->params(car).aids, s.field->params(car).grip);
        jobs.push_back(std::move(j));
    }
    if (!jobs.empty()) {
        const StepRate rate = s.race->step_rate();
        std::atomic<size_t> next{0}, finished{0};
        std::mutex m;
        std::condition_variable cv;
        std::exception_ptr failed;
        std::vector<std::thread> pool;
        for (unsigned w = 0; w < std::min<size_t>(most, jobs.size()); ++w)
            pool.emplace_back([&] {
                const StepRate::Scope at_rate(rate);
                for (size_t k; (k = next.fetch_add(1)) < jobs.size();) {
                    try {
                        jobs[k].plan = practice(*jobs[k].session, *jobs[k].field, out->path);
                    } catch (...) {
                        const std::lock_guard<std::mutex> lock(m);
                        if (!failed) failed = std::current_exception();
                    }
                    jobs[k].field.reset(), jobs[k].session.reset();
                    const std::lock_guard<std::mutex> lock(m);
                    ++finished;
                    cv.notify_one();
                }
            });
        {
            std::unique_lock<std::mutex> lock(m);
            while (finished < jobs.size()) {
                cv.wait_for(lock, std::chrono::milliseconds(30));
                const size_t done = finished;
                lock.unlock();
                if (s.waiting) s.waiting(done, jobs.size());
                lock.lock();
            }
        }
        for (std::thread& th : pool) th.join();
        if (failed) std::rethrow_exception(failed);
        for (Job& j : jobs) plans[j.key] = j.plan;
        if (!s.store.empty()) {
            gt3r::host_make_dir(s.store);
            for (const Job& j : jobs)
                if (j.plan) save_plan(plan_file(s, course, j.key), *j.plan);
            trim_store(s.store);
        }
    }
    {
        const std::lock_guard<std::mutex> lock(c.m);
        if (c.course != course) c.course = course, c.path = out->path, c.plans.clear();
        for (const auto& [k, p] : plans) c.plans[k] = p;
    }
    // Each car's plan at the level's share of its limit.
    const int share = pace_level_share(out->level);
    std::map<const PaceProfile*, std::shared_ptr<const PaceProfile>> eased;
    for (size_t i = 0; i < s.cars.size(); ++i) {
        const std::shared_ptr<const PaceProfile>& limit = plans[keys[i]];
        if (!limit) continue;
        if (share == 1000) {
            out->cars[s.cars[i]] = limit;
            continue;
        }
        auto& e = eased[limit.get()];
        if (!e) {
            PaceProfile p = *limit;
            const F f = gt3r::ee::int_to_f(share) / F(1000.0f);
            for (F& v : p.scale) v = v * f;
            p.brake_scale = p.brake_scale * f;
            pace_speeds(out->path, p, s.race->record(s.cars[i]).p.top_speed);
            e = std::make_shared<const PaceProfile>(std::move(p));
        }
        out->cars[s.cars[i]] = e;
    }
    return out;
}

} // namespace gt4r::sim::ai
