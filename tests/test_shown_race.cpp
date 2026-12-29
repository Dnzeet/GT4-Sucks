// An online race's replay (race/shown_race.h, docs/formats/race_flow.md "Saved replays"): the states as they were shown, kept
// while the race runs and read back; a car that leaves; the limits; damaged files.

#include "test_framework.h"

#include "gt4r/race/race_flow.h"
#include "gt4r/race/replay_file.h"
#include "gt4r/race/shown_race.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

using namespace gt4r;

namespace {

constexpr float kLap = 2000;

// Cars going round a course of kLap metres, each a little slower than the last, bumping along on their wheels.
std::vector<race::CarState> cars_at(int step, size_t cars) {
    std::vector<race::CarState> out(cars);
    for (size_t i = 0; i < cars; ++i) {
        race::CarState& c = out[i];
        const float speed = 60.0f - float(i) * 0.7f, along = 10.0f * float(cars - i) + speed * float(step) / 60, a = along / kLap * 6.2831853f, r = kLap / 6.2831853f;
        c.position = {r * std::cos(a), 20 + 3 * std::sin(a * 3) + 0.01f * std::sin(float(step) * 0.7f), r * std::sin(a)};
        const float yaw = a * 7, pitch = 0.05f * std::sin(a * 5);
        c.forward = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
        c.right = {std::cos(yaw), 0, -std::sin(yaw)};
        c.up = {c.forward.y * c.right.z - c.forward.z * c.right.y, c.forward.z * c.right.x - c.forward.x * c.right.z, c.forward.x * c.right.y - c.forward.y * c.right.x};
        if (i != 1) c.right = {-c.right.x, -c.right.y, -c.right.z}; // (as the simulation's: right against up x forward; one the other way)
        c.velocity = {speed * c.forward.x, speed * c.forward.y, speed * c.forward.z};
        c.speed = speed, c.engine_rpm = 5000 + 1500 * std::sin(float(step) * 0.05f), c.gear = 3 + step / 200 % 3;
        c.throttle = 0.8f, c.steer = 0.1f * std::sin(float(step) * 0.03f);
        c.course_v = std::fmod(along, kLap), c.lap = int(along / kLap);
        c.brake_lamps = step % 100 > 80;
        if (step % 137 == 5) c.contact = 0.4f, c.contact_kind = 2, c.contact_car = int((i + 1) % cars), c.car_hit = 0.4f;
        for (int w = 0; w < 4; ++w) {
            const float side = w & 1 ? 0.75f : -0.75f, ahead = w < 2 ? 1.3f : -1.3f;
            race::WheelState& h = c.wheels[w];
            h.center = {c.position.x + c.right.x * side + c.forward.x * ahead, c.position.y - 0.3f + c.forward.y * ahead, c.position.z + c.right.z * side + c.forward.z * ahead};
            h.spin = speed / 0.3f * float(step) / 60, h.spin_rate = speed / 0.3f, h.travel = 0.02f * std::sin(float(step + w) * 0.9f);
            h.ground = 19.5f, h.ground_given = true, h.material = 3, h.on_ground = step % 90 != w;
        }
    }
    return out;
}

float apart(const race::Vec3& a, const race::Vec3& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

std::shared_ptr<race::ShownRace> recorded(int steps, size_t cars) {
    race::ShownRaceRecorder r(cars);
    std::vector<race::ShownExtra> extra(cars);
    for (int s = 0; s < steps; ++s) {
        if (s == 100) r.event({race::ShownEvent::Kind::Finish, 0, 1, 123456789012, 65432});
        for (size_t i = 0; i < cars; ++i) extra[i] = {u8(s / 50 % 4), u8(s > 30 && i == 1 ? 128 : 255)};
        r.push(cars_at(s, cars), extra);
    }
    return r.finish();
}

bool refused(const std::function<void()>& f) {
    try {
        f();
    } catch (const FormatError&) {
        return true;
    } // (anything else fails the test)
    return false;
}

} // namespace

TEST(shown_race_round_trip) {
    constexpr int kSteps = 60 * 7 + 13; // (its last chunk is short)
    constexpr size_t kCars = 6;
    std::shared_ptr<race::ShownRace> kept = recorded(kSteps, kCars);
    CHECK(kept && kept->steps == u32(kSteps) && kept->cars == kCars && !kept->cut_short && kept->chunks.size() == 8);
    if (!kept) return;
    for (size_t i = 0; i < kCars; ++i) {
        race::ShownRacer& r = kept->racers[i];
        r.player = "Player " + std::to_string(i), r.car = "Car", r.stand_in = i == 2 ? "nsx_r_02" : "";
        r.place = u8(i + 1), r.finished = i < 4, r.retired = i == 5, r.total_ms = 100000 + s64(i), r.laps_behind = int(i) - 1;
    }
    const race::ShownRace back = race::ShownRace::decode(kept->encode());
    CHECK(back.steps == u32(kSteps) && back.racers.size() == kCars && back.events.size() == 1);
    CHECK(back.events[0].step == 100 && back.events[0].car == 1 && back.events[0].units == 123456789012 && back.events[0].best_ms == 65432);
    CHECK(back.racers[2].player == "Player 2" && back.racers[2].stand_in == "nsx_r_02" && back.racers[2].place == 3 && back.racers[3].finished && !back.racers[4].finished);
    CHECK(back.racers[5].retired && back.racers[5].total_ms == 100005 && back.racers[0].laps_behind == -1);
    float place = 0, axes = 0, wheel = 0;
    bool rest = true;
    for (int s = 0; s < kSteps; ++s) {
        static std::vector<race::ShownStep> chunk;
        if (s % int(race::ShownRace::kChunkSteps) == 0) chunk = back.chunk(size_t(s) / race::ShownRace::kChunkSteps);
        const race::ShownStep& got = chunk[size_t(s) % race::ShownRace::kChunkSteps];
        const std::vector<race::CarState> want = cars_at(s, kCars);
        for (size_t i = 0; i < kCars; ++i) {
            const race::CarState &a = want[i], &b = got.cars[i];
            place = std::max(place, apart(a.position, b.position));
            axes = std::max({axes, apart(a.right, b.right), apart(a.up, b.up), apart(a.forward, b.forward)});
            for (int w = 0; w < 4; ++w) wheel = std::max(wheel, apart(a.wheels[w].center, b.wheels[w].center)), rest = rest && a.wheels[w].on_ground == b.wheels[w].on_ground && b.wheels[w].material == 3;
            rest = rest && std::memcmp(&a.course_v, &b.course_v, 4) == 0 && a.lap == b.lap && a.gear == b.gear && a.brake_lamps == b.brake_lamps && a.contact_kind == b.contact_kind &&
                   a.contact_car == b.contact_car && std::fabs(a.engine_rpm - b.engine_rpm) <= 0.5f && std::fabs(a.speed - b.speed) < 0.001f;
            rest = rest && got.extra[i].pit == u8(s / 50 % 4) && got.extra[i].alpha == (s > 30 && i == 1 ? 128 : 255);
        }
    }
    std::printf("  %zu bytes for %d steps of %zu cars (%.0f KB a minute); at most %.2f mm, axes %.5f, wheels %.2f mm apart\n", kept->bytes(), kSteps, kCars,
                double(kept->bytes()) / kSteps * 3600 / 1000, double(place) * 1000, double(axes), double(wheel) * 1000);
    CHECK(place < 0.001f && axes < 0.0005f && wheel < 0.002f);
    CHECK(rest);
}

// The race counted again from the kept states, with the finishes as their owners sent them: every lap, time and place the same.
TEST(shown_race_counts_the_same) {
    constexpr size_t kCars = 4;
    constexpr int kSteps = 60 * 110; // (from past the line: its first crossing starts lap 1, the third ends the race)
    race::FlowSetup fs;
    fs.start = race::StartType::None, fs.laps = 2, fs.lap_length = kLap;
    race::RaceFlow live(fs, cars_at(0, kCars));
    race::ShownRaceRecorder rec(kCars, {1000, 96u << 20}); // (the whole race at once, not a step at a time: its chunks may wait)
    for (int s = 0; s < kSteps; ++s) {
        const std::vector<race::CarState> cars = cars_at(s, kCars);
        const race::RaceFlow::Events ev = live.step(cars);
        for (const size_t i : ev.finished)
            if (i > 0) { // (its owner's time, a little other than ours)
                const s64 units = live.car(i).finish_units + 7 * s64(i);
                live.claim_finish(i, units, 40000 + s64(i));
                rec.event({race::ShownEvent::Kind::Finish, 0, u8(i), units, 40000 + s64(i)});
            }
        rec.push(cars, {});
    }
    const std::shared_ptr<race::ShownRace> kept = rec.finish();
    CHECK(kept && !kept->cut_short && kept->steps == u32(kSteps) && kept->events.size() == kCars - 1);
    if (!kept) return;
    race::RaceFlow again(fs, cars_at(0, kCars));
    size_t event = 0, step = 0;
    for (size_t c = 0; c < kept->chunks.size(); ++c)
        for (const race::ShownStep& s : kept->chunk(c)) {
            again.step(s.cars);
            for (; event < kept->events.size() && kept->events[event].step == step; ++event) again.claim_finish(kept->events[event].car, kept->events[event].units, kept->events[event].best_ms);
            ++step;
        }
    const std::vector<race::RaceFlow::ResultRow> a = live.results(), b = again.results();
    CHECK(a.size() == b.size() && a.size() == kCars && a[0].finished);
    for (size_t i = 0; i < a.size() && i < b.size(); ++i)
        CHECK(a[i].car == b[i].car && a[i].finished == b[i].finished && a[i].total_ms == b[i].total_ms && a[i].best_lap_ms == b[i].best_lap_ms && a[i].laps_behind == b[i].laps_behind);
}

// A car that leaves goes far under the course from one step to the next, and values no race has are kept in range.
TEST(shown_race_car_leaves) {
    race::ShownRaceRecorder rec(3);
    for (int s = 0; s < 200; ++s) {
        std::vector<race::CarState> cars = cars_at(s, 3);
        if (s == 90) rec.event({race::ShownEvent::Kind::Left, 0, 2});
        if (s >= 90) cars[2] = {}, cars[2].position = {0, -2000, 0};
        if (s == 120) cars[1].engine_rpm = std::numeric_limits<float>::quiet_NaN(), cars[1].velocity.x = std::numeric_limits<float>::infinity(), cars[1].forward = cars[1].up = cars[1].right = {};
        rec.push(cars, {});
    }
    const std::shared_ptr<race::ShownRace> kept = rec.finish();
    CHECK(kept && kept->events.size() == 1 && kept->events[0].step == 90);
    if (!kept) return;
    const std::vector<race::ShownStep> mid = kept->chunk(1), late = kept->chunk(2);
    CHECK(mid[29].cars[2].position.y > 0 && mid[30].cars[2].position.y < -1999 && mid[31].cars[2].position.y < -1999);
    CHECK(apart(mid[30].cars[0].position, cars_at(90, 3)[0].position) < 0.001f);
    CHECK(late[0].cars[1].engine_rpm == 0 && std::isfinite(late[0].cars[1].velocity.x) && std::isfinite(late[0].cars[1].forward.z));
    CHECK(std::fabs(late[1].cars[1].speed - cars_at(121, 3)[1].speed) < 0.001f);
}

// The recorder never waits: past its limits it stops, and what it kept still plays.
TEST(shown_race_limits) {
    race::ShownRaceRecorder small(2, {16, 1});
    for (int s = 0; s < 60 * 60; ++s) {
        small.push(cars_at(s, 2), {});
        if (s % 60 == 59) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(small.stopped());
    const std::shared_ptr<race::ShownRace> kept = small.finish();
    CHECK(kept && kept->cut_short && kept->steps > 0 && kept->steps < 60 * 60 && kept->steps % race::ShownRace::kChunkSteps == 0);
    if (kept) CHECK(kept->chunk(kept->chunks.size() - 1).size() == race::ShownRace::kChunkSteps);
    race::ShownRaceRecorder none(2);
    CHECK(none.finish() == nullptr);
    race::ShownRaceRecorder many(33); // (more cars than a race has: nothing recorded, nothing thrown)
    many.push(cars_at(0, 33), {});
    CHECK(many.stopped() && many.finish() == nullptr);
    { race::ShownRaceRecorder dropped(2); dropped.push(cars_at(0, 2), {}); } // (left without its end)
    std::shared_ptr<race::ShownRace> trimmed = recorded(600, 2);
    trimmed->keep_steps(130);
    CHECK(trimmed->steps == 180 && trimmed->chunks.size() == 3 && race::ShownRace::decode(trimmed->encode()).steps == 180);
}

TEST(shown_race_damaged) {
    const std::shared_ptr<race::ShownRace> kept = recorded(200, 3);
    const Bytes good = kept->encode();
    // Cut anywhere: refused, never read past its end.
    for (size_t n = 0; n < good.size(); n += 1 + good.size() / 97) CHECK(refused([&] { race::ShownRace::decode(ByteSpan(good).first(n)); }));
    // A byte changed anywhere: refused as it is opened or as its chunk is read, or read as other values; nothing else.
    int noticed = 0, tried = 0;
    for (size_t at = 0; at < good.size(); at += 1 + good.size() / 300, ++tried) {
        Bytes bad = good;
        bad[at] ^= 0x55;
        noticed += refused([&] {
            const race::ShownRace r = race::ShownRace::decode(bad);
            for (size_t c = 0; c < r.chunks.size(); ++c)
                for (const race::ShownStep& s : r.chunk(c))
                    for (const race::CarState& car : s.cars)
                        if (!std::isfinite(car.position.x) || !std::isfinite(car.forward.x)) throw std::runtime_error("not a number");
        });
    }
    std::printf("  %d of %d changed bytes noticed\n", noticed, tried);
    CHECK(noticed * 10 > tried * 8);
}

// The file: an online race's has its own first letters and its states after the body; a run's stays as it was.
TEST(replay_file_online) {
    race::ReplayFile f;
    f.course = "tsukuba", f.laps = 2, f.title = "Online race", f.mode = "ARCADE_SINGLE_RACE", f.time_ms = 12345, f.game = race::ReplayFile::kGt4;
    f.cars = {{"_117_coupe_68", 3}, {"nsx_r_02", 0}};
    f.other.emplace_back(race::ReplayFile::kWorldRecord, Bytes{1, 2, 3, 4});
    const Bytes run = f.encode();
    CHECK(std::memcmp(run.data(), "GT4RRPL2", 8) == 0 && race::ReplayFile::decode(run).shown.empty());
    f.shown = recorded(150, 2)->encode();
    const Bytes online = f.encode();
    CHECK(std::memcmp(online.data(), "GT4RRPL3", 8) == 0 && race::ReplayFile::is_replay(online));
    race::ReplayFile g = race::ReplayFile::decode(online);
    CHECK(g.shown == f.shown && g.course == "tsukuba" && g.title == "Online race" && g.time_ms == 12345 && g.world_record() && !g.of_prologue());
    // Renamed as the Replay Theater does: the states kept.
    g.title = "Another name";
    CHECK(race::ReplayFile::decode(g.encode()).shown == f.shown && race::ReplayFile::decode(g.encode()).title == "Another name");
    CHECK(refused([&] { race::ReplayFile::decode(ByteSpan(online).first(online.size() - f.shown.size())); }));
}
