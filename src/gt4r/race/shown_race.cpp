#include "gt4r/race/shown_race.h"

#include "base/gzip.h"
#include "base/log.h"
#include "gt4r/race/race_log.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace gt4r::race {

namespace {

// A car's columns. The numbers are the steps each value is kept in, to the metre, second, radian or 1.
constexpr float kPlace = 4096, kTurn = 32768, kVelocity = 512, kSpeed = 1024, kPedal = 1024, kAngle = 8192, kRate = 64, kUnit = 1024, kForce = 256;
constexpr size_t kBodyColumns = 40, kWheelColumns = 16, kColumns = kBodyColumns + 4 * kWheelColumns;
constexpr size_t kTurnColumn = 3; // the body's turn, four columns: the same turn has two signs, so the nearer to the last is kept

s32 whole(float v, float k) {
    const float x = v * k;
    if (!(x > -1.0e9f)) return std::isnan(x) ? 0 : -1000000000; // (a value no race has: kept in range)
    return x < 1.0e9f ? s32(std::lround(x)) : 1000000000;
}
float back(s32 v, float k) { return float(v) / k; }

struct Quat {
    float w = 1, x = 0, y = 0, z = 0;
};
float dot3(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
// The body's right points against up x forward: the simulation's cars' does (sim::Session).
bool mirrored(const CarState& c) {
    const Vec3 &u = c.up, &f = c.forward;
    return dot3(c.right, {u.y * f.z - u.z * f.y, u.z * f.x - u.x * f.z, u.x * f.y - u.y * f.x}) < 0;
}
Vec3 against(const Vec3& v) { return {-v.x, -v.y, -v.z}; }
// The turn whose axes are the body's (right, up, forward the rotated x, y, z), its right turned about where it is mirrored.
Quat turn_of(CarState c) {
    if (mirrored(c)) c.right = against(c.right);
    const float m00 = c.right.x, m10 = c.right.y, m20 = c.right.z, m01 = c.up.x, m11 = c.up.y, m21 = c.up.z, m02 = c.forward.x, m12 = c.forward.y, m22 = c.forward.z;
    Quat q;
    if (const float t = m00 + m11 + m22; t > 0) {
        const float s = std::sqrt(t + 1) * 2;
        q = {s / 4, (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(std::max(1 + m00 - m11 - m22, 1e-12f)) * 2;
        q = {(m21 - m12) / s, s / 4, (m01 + m10) / s, (m02 + m20) / s};
    } else if (m11 > m22) {
        const float s = std::sqrt(std::max(1 + m11 - m00 - m22, 1e-12f)) * 2;
        q = {(m02 - m20) / s, (m01 + m10) / s, s / 4, (m12 + m21) / s};
    } else {
        const float s = std::sqrt(std::max(1 + m22 - m00 - m11, 1e-12f)) * 2;
        q = {(m10 - m01) / s, (m02 + m20) / s, (m12 + m21) / s, s / 4};
    }
    const float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (!(n > 1e-6f) || !std::isfinite(n)) return {};
    return {q.w / n, q.x / n, q.y / n, q.z / n};
}
void set_axes(CarState& c, Quat q) {
    const float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (!(n > 1e-6f)) q = {};
    else q = {q.w / n, q.x / n, q.y / n, q.z / n};
    const auto [w, x, y, z] = q;
    c.right = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)};
    c.up = {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)};
    c.forward = {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)};
}

using Row = std::array<s32, kColumns>;

Row row_of(const CarState& c, const ShownExtra& e) {
    Row r{};
    size_t k = 0;
    auto put = [&](s32 v) { r[k++] = v; };
    put(whole(c.position.x, kPlace)), put(whole(c.position.y, kPlace)), put(whole(c.position.z, kPlace));
    const Quat q = turn_of(c);
    put(whole(q.w, kTurn)), put(whole(q.x, kTurn)), put(whole(q.y, kTurn)), put(whole(q.z, kTurn));
    put(whole(c.velocity.x, kVelocity)), put(whole(c.velocity.y, kVelocity)), put(whole(c.velocity.z, kVelocity));
    put(whole(c.speed, kSpeed)), put(whole(c.engine_rpm, 2)), put(c.gear);
    u32 flags = 0;
    int bit = 0;
    auto flag = [&](bool on) { flags |= u32(on) << bit++; };
    flag(c.clutch_closed), flag(c.brake_lamps), flag(c.reverse_lamps), flag(c.landed), flag(c.body_placed), flag(c.jolt), flag(c.nod_given), flag(c.rolling);
    for (const WheelState& w : c.wheels) flag(w.on_ground), flag(w.ground_given);
    flag(mirrored(c));
    put(s32(flags));
    put(whole(c.throttle, kPedal)), put(whole(c.brake, kPedal)), put(whole(c.steer, kPedal));
    for (float v : c.flaps) put(whole(v, kUnit));
    for (float v : c.speed_parts) put(whole(v, kUnit));
    put(std::bit_cast<s32>(std::isfinite(c.course_v) ? c.course_v : 0.0f));
    put(c.lap);
    put(whole(c.contact, kUnit)), put(c.contact_kind), put(c.contact_car), put(whole(c.wall_hit, 1)), put(whole(c.car_hit, kUnit));
    put(whole(c.ground_drop, kPlace));
    put(whole(c.jolt_forward, kUnit)), put(whole(c.jolt_side, kUnit)), put(whole(c.nod, kTurn));
    put(whole(c.accel_side, kForce)), put(whole(c.accel_up, kForce));
    put(e.pit), put(e.alpha);
    for (const WheelState& w : c.wheels) {
        const Vec3 d{w.center.x - c.position.x, w.center.y - c.position.y, w.center.z - c.position.z}; // (in the body's axes)
        put(whole(dot3(d, c.right), kPlace)), put(whole(dot3(d, c.up), kPlace)), put(whole(dot3(d, c.forward), kPlace));
        put(whole(w.steer, kAngle)), put(whole(w.spin, 512)), put(whole(w.spin_rate, kRate)), put(whole(w.travel, kPlace));
        put(whole(w.slip, 256)), put(whole(w.slip_angle, kUnit)), put(whole(w.slip_ratio, kUnit)), put(whole(w.slip_speed, kRate));
        put(whole(w.brake_heat, kUnit)), put(whole(w.ground, 1024)), put(w.surface), put(w.material), put(whole(w.smoke, 256));
    }
    return r;
}

void read_row(const Row& r, CarState& c, ShownExtra& e) {
    size_t k = 0;
    auto get = [&] { return r[k++]; };
    c.position.x = back(get(), kPlace), c.position.y = back(get(), kPlace), c.position.z = back(get(), kPlace);
    Quat q;
    q.w = back(get(), kTurn), q.x = back(get(), kTurn), q.y = back(get(), kTurn), q.z = back(get(), kTurn);
    set_axes(c, q);
    c.velocity.x = back(get(), kVelocity), c.velocity.y = back(get(), kVelocity), c.velocity.z = back(get(), kVelocity);
    c.speed = back(get(), kSpeed), c.engine_rpm = back(get(), 2), c.gear = std::clamp(get(), -1, 15);
    const u32 flags = u32(get());
    int bit = 0;
    auto flag = [&] { return (flags >> bit++ & 1) != 0; };
    c.clutch_closed = flag(), c.brake_lamps = flag(), c.reverse_lamps = flag(), c.landed = flag(), c.body_placed = flag(), c.jolt = flag(), c.nod_given = flag(), c.rolling = flag();
    for (WheelState& w : c.wheels) w.on_ground = flag(), w.ground_given = flag();
    if (flag()) c.right = against(c.right);
    c.throttle = back(get(), kPedal), c.brake = back(get(), kPedal), c.steer = back(get(), kPedal);
    for (float& v : c.flaps) v = back(get(), kUnit);
    for (float& v : c.speed_parts) v = back(get(), kUnit);
    c.course_v = std::bit_cast<float>(get());
    if (!std::isfinite(c.course_v)) c.course_v = 0;
    c.lap = std::clamp(get(), -1, 100000);
    c.contact = back(get(), kUnit), c.contact_kind = u8(std::clamp(get(), 0, 2)), c.contact_car = std::clamp(get(), -1, int(ShownRace::kMaxCars) - 1);
    c.wall_hit = back(get(), 1), c.car_hit = back(get(), kUnit), c.ground_drop = back(get(), kPlace);
    c.jolt_forward = back(get(), kUnit), c.jolt_side = back(get(), kUnit), c.nod = back(get(), kTurn);
    c.accel_side = back(get(), kForce), c.accel_up = back(get(), kForce);
    e.pit = u8(get()), e.alpha = u8(get());
    for (WheelState& w : c.wheels) {
        const float x = back(get(), kPlace), y = back(get(), kPlace), z = back(get(), kPlace);
        w.center = {c.position.x + c.right.x * x + c.up.x * y + c.forward.x * z, c.position.y + c.right.y * x + c.up.y * y + c.forward.y * z,
                    c.position.z + c.right.z * x + c.up.z * y + c.forward.z * z};
        w.steer = back(get(), kAngle), w.spin = back(get(), 512), w.spin_rate = back(get(), kRate), w.travel = back(get(), kPlace);
        w.slip = back(get(), 256), w.slip_angle = back(get(), kUnit), w.slip_ratio = back(get(), kUnit), w.slip_speed = back(get(), kRate);
        w.brake_heat = back(get(), kUnit), w.ground = back(get(), 1024), w.surface = u8(get()), w.material = u8(get()), w.smoke = back(get(), 256);
    }
}

u32 zigzag(u32 v) { return v << 1 ^ (0u - (v >> 31)); }
u32 unzigzag(u32 v) { return v >> 1 ^ (0u - (v & 1)); }
void put_number(Bytes& b, u32 v) {
    for (; v >= 0x80; v >>= 7) b.push_back(u8(v | 0x80));
    b.push_back(u8(v));
}
u32 get_number(ByteReader& r) {
    u32 v = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        const u8 b = r.u8v();
        v |= u32(b & 0x7F) << shift;
        if (!(b & 0x80)) return v;
    }
    throw FormatError("online replay: a bad number");
}
size_t number_size(u32 v) { return v < 0x80 ? 1 : v < 0x4000 ? 2 : v < 0x200000 ? 3 : v < 0x10000000 ? 4 : 5; }

// A column: u8 its kind (0 one value throughout, 1 each value's difference, 2 each difference's), then the numbers. The sums wrap.
void put_column(Bytes& b, std::span<const s32> v) {
    if (std::all_of(v.begin(), v.end(), [&](s32 x) { return x == v[0]; })) {
        b.push_back(0), put_number(b, zigzag(u32(v[0])));
        return;
    }
    size_t one = 0, two = 0;
    u32 last = 0, step = 0;
    for (s32 x : v) {
        const u32 d = u32(x) - last;
        one += number_size(zigzag(d)), two += number_size(zigzag(d - step));
        last = u32(x), step = d;
    }
    const bool second = two < one;
    b.push_back(second ? 2 : 1);
    last = step = 0;
    for (s32 x : v) {
        const u32 d = u32(x) - last;
        put_number(b, zigzag(second ? d - step : d));
        last = u32(x), step = d;
    }
}
void get_column(ByteReader& r, std::span<s32> v) {
    const u8 kind = r.u8v();
    if (kind == 0) {
        std::fill(v.begin(), v.end(), s32(unzigzag(get_number(r))));
        return;
    }
    if (kind > 2) throw FormatError("online replay: a column of a kind not known");
    u32 last = 0, step = 0;
    for (s32& x : v) {
        u32 d = unzigzag(get_number(r));
        if (kind == 2) d += step;
        last += d, step = d, x = s32(last);
    }
}

Bytes pack_steps(std::span<const ShownStep> steps) {
    if (steps.empty() || steps.size() > ShownRace::kChunkSteps) throw FormatError("online replay: a chunk of no such size");
    const size_t cars = steps[0].cars.size(), n = steps.size();
    std::vector<Row> rows(n);
    std::vector<s32> column(n);
    Bytes b;
    b.push_back(u8(n)), b.push_back(u8(cars));
    for (size_t c = 0; c < cars; ++c) {
        for (size_t i = 0; i < n; ++i) {
            rows[i] = row_of(steps[i].cars.at(c), c < steps[i].extra.size() ? steps[i].extra[c] : ShownExtra{});
            if (i == 0) continue;
            s64 along = 0;
            for (size_t k = kTurnColumn; k < kTurnColumn + 4; ++k) along += s64(rows[i][k]) * rows[i - 1][k];
            if (along < 0)
                for (size_t k = kTurnColumn; k < kTurnColumn + 4; ++k) rows[i][k] = -rows[i][k];
        }
        for (size_t k = 0; k < kColumns; ++k) {
            for (size_t i = 0; i < n; ++i) column[i] = rows[i][k];
            put_column(b, column);
        }
    }
    ByteWriter w;
    w.u32v(u32(b.size()));
    w.bytes(gt3r::deflate_zlib(b));
    return w.b;
}

void put_long(ByteWriter& w, s64 v) { w.u32v(u32(u64(v))), w.u32v(u32(u64(v) >> 32)); }
s64 get_long(ByteReader& r) {
    const u64 low = r.u32v();
    return s64(low | u64(r.u32v()) << 32);
}

constexpr char kMagic[] = "GT4RSHWN";
constexpr u32 kVersion = 1;

} // namespace

Bytes ShownRace::pack(const std::vector<ShownStep>& steps) { return pack_steps(steps); }

size_t ShownRace::bytes() const {
    size_t n = 0;
    for (const Bytes& c : chunks) n += c.size();
    return n;
}

std::vector<ShownStep> ShownRace::chunk(size_t i) const {
    if (i >= chunks.size()) throw FormatError("online replay: no such chunk");
    const size_t want = std::min<size_t>(kChunkSteps, steps - i * kChunkSteps);
    const Bytes& packed = chunks[i];
    if (packed.size() < 10) throw FormatError("online replay: a chunk ends early");
    const u32 size = rd32(packed, 0);
    // (a car's column takes at most a byte and five a step)
    if (size > 2 + size_t(cars) * kColumns * (1 + 5 * want)) throw FormatError("online replay: a chunk of a bad size");
    const Bytes b = gt3r::inflate_zlib(ByteSpan(packed).subspan(4), size);
    ByteReader r{b};
    if (r.u8v() != want || r.u8v() != cars) throw FormatError("online replay: a chunk of another race");
    std::vector<ShownStep> out(want);
    for (ShownStep& s : out) s.cars.resize(cars), s.extra.resize(cars);
    std::vector<Row> rows(want);
    std::vector<s32> column(want);
    for (size_t c = 0; c < cars; ++c) {
        for (size_t k = 0; k < kColumns; ++k) {
            get_column(r, column);
            for (size_t s = 0; s < want; ++s) rows[s][k] = column[s];
        }
        for (size_t s = 0; s < want; ++s) read_row(rows[s], out[s].cars[c], out[s].extra[c]);
    }
    return out;
}

void ShownRace::keep_steps(u32 n) {
    if (n == 0 || n >= steps) return;
    const size_t whole_chunks = (n + kChunkSteps - 1) / kChunkSteps;
    if (whole_chunks >= chunks.size()) return;
    chunks.resize(whole_chunks), steps = u32(whole_chunks) * kChunkSteps;
    std::erase_if(events, [this](const ShownEvent& e) { return e.step >= steps; });
}

Bytes ShownRace::encode() const {
    ByteWriter w;
    for (const char* c = kMagic; *c; ++c) w.u8v(u8(*c));
    w.u32v(kVersion), w.u32v(cars), w.u32v(steps), w.u32v(kChunkSteps), w.u8v(cut_short);
    w.u32v(u32(racers.size()));
    for (const ShownRacer& r : racers) {
        w.str(r.player), w.str(r.car), w.str(r.stand_in);
        w.u8v(r.place), w.u8v(r.finished), w.u8v(r.retired), w.s32v(r.laps_behind);
        put_long(w, r.total_ms), put_long(w, r.best_ms);
    }
    w.u32v(u32(events.size()));
    for (const ShownEvent& e : events) {
        w.u8v(u8(e.kind)), w.u32v(e.step), w.u8v(e.car);
        put_long(w, e.units), put_long(w, e.best_ms);
    }
    w.u32v(u32(chunks.size()));
    for (const Bytes& c : chunks) w.u32v(u32(c.size()));
    for (const Bytes& c : chunks) w.bytes(c);
    return std::move(w.b);
}

ShownRace ShownRace::decode(ByteSpan b) {
    if (b.size() < 8 || std::memcmp(b.data(), kMagic, 8) != 0) throw FormatError("online replay: not one");
    ByteReader r{b, 8};
    if (r.u32v() != kVersion) throw FormatError("online replay: made by a newer version");
    ShownRace s;
    s.cars = r.u32v(), s.steps = r.u32v();
    if (s.cars == 0 || s.cars > kMaxCars || s.steps == 0 || s.steps > kMaxSteps || r.u32v() != kChunkSteps) throw FormatError("online replay: bad sizes");
    s.cut_short = r.u8v() != 0;
    if (r.u32v() != s.cars) throw FormatError("online replay: its drivers are not its cars'");
    for (u32 i = 0; i < s.cars; ++i) {
        ShownRacer d;
        d.player = r.str(256), d.car = r.str(256), d.stand_in = r.str(256);
        d.place = r.u8v(), d.finished = r.u8v() != 0, d.retired = r.u8v() != 0, d.laps_behind = r.s32v();
        d.total_ms = get_long(r), d.best_ms = get_long(r);
        s.racers.push_back(std::move(d));
    }
    const u32 events = r.u32v();
    if (events > 4096) throw FormatError("online replay: too many events");
    for (u32 i = 0; i < events; ++i) {
        ShownEvent e;
        const u8 kind = r.u8v();
        e.kind = ShownEvent::Kind(kind), e.step = r.u32v(), e.car = r.u8v();
        e.units = get_long(r), e.best_ms = get_long(r);
        if (kind < 1 || kind > 3 || e.car >= s.cars || e.step >= s.steps) throw FormatError("online replay: a bad event");
        s.events.push_back(e);
    }
    std::stable_sort(s.events.begin(), s.events.end(), [](const ShownEvent& x, const ShownEvent& y) { return x.step < y.step; });
    const u32 chunks = r.u32v();
    if (chunks != (s.steps + kChunkSteps - 1) / kChunkSteps) throw FormatError("online replay: chunks missing");
    std::vector<u32> sizes;
    for (u32 i = 0; i < chunks; ++i) sizes.push_back(r.u32v());
    for (u32 n : sizes) {
        const ByteSpan c = r.bytes(n);
        s.chunks.emplace_back(c.begin(), c.end());
    }
    return s;
}

ShownRaceRecorder::ShownRaceRecorder(size_t cars, Limits limits) : cars_(cars), limits_(limits) {
    if (cars == 0 || cars > ShownRace::kMaxCars) {
        stopped_ = true;
        return;
    }
    try {
        // (The buffers a race that keeps up goes round in, made now: more only while the packing falls behind.)
        auto buffer = [cars] {
            auto b = std::make_unique<std::vector<ShownStep>>(ShownRace::kChunkSteps);
            for (ShownStep& s : *b) s.cars.resize(cars), s.extra.resize(cars);
            return b;
        };
        filling_ = buffer();
        for (int i = 0; i < 2; ++i) spare_.push_back(buffer());
        full_.reserve(limits_.waiting_chunks + 2), spare_.reserve(limits_.waiting_chunks + 4);
        worker_ = std::thread([this] { work(); });
    } catch (const std::exception& e) {
        LOG_WARN("Replay: this race is not recorded: %s", e.what());
        stopped_ = true;
    }
}

ShownRaceRecorder::~ShownRaceRecorder() {
    {
        std::lock_guard lock(mutex_);
        closing_ = true;
        full_.clear();
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void ShownRaceRecorder::push(std::span<const CarState> cars, std::span<const ShownExtra> extra) noexcept {
    if (stopped_) return;
    if (cars.size() != cars_ || steps_ >= ShownRace::kMaxSteps) {
        stopped_ = true;
        return;
    }
    ShownStep& s = (*filling_)[filled_];
    std::copy(cars.begin(), cars.end(), s.cars.begin());
    for (size_t i = 0; i < cars_; ++i) s.extra[i] = i < extra.size() ? extra[i] : ShownExtra{};
    ++steps_;
    if (++filled_ == ShownRace::kChunkSteps) hand_over();
}

void ShownRaceRecorder::event(ShownEvent e) noexcept {
    if (stopped_ || events_.size() >= 4096) return;
    e.step = steps_;
    try {
        events_.push_back(e);
    } catch (...) {
        stopped_ = true;
    }
}

// The chunk filled, to the thread that packs it; a spare one to fill next.
void ShownRaceRecorder::hand_over() noexcept {
    try {
        std::unique_ptr<std::vector<ShownStep>> next;
        {
            std::lock_guard lock(mutex_); // (the thread holds it only to take or give a pointer)
            if (failed_ || full_.size() >= limits_.waiting_chunks || packed_bytes_ > limits_.packed_bytes) stopped_ = true;
            full_.push_back({std::move(filling_), filled_});
            if (!spare_.empty()) next = std::move(spare_.back()), spare_.pop_back();
        }
        wake_.notify_one();
        filled_ = 0;
        if (!stopped_ && !next) {
            next = std::make_unique<std::vector<ShownStep>>(ShownRace::kChunkSteps);
            for (ShownStep& s : *next) s.cars.resize(cars_), s.extra.resize(cars_);
        }
        filling_ = std::move(next);
        if (stopped_) LOG_WARN("Replay: the race's recording stopped at step %u (its limits)", steps_);
    } catch (...) {
        stopped_ = true, filled_ = 0;
    }
}

void ShownRaceRecorder::work() noexcept {
    for (;;) {
        Full f;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return closing_ || !full_.empty(); });
            if (full_.empty()) return;
            f = std::move(full_.front());
            full_.erase(full_.begin());
            if (failed_) continue;
        }
        try {
            Bytes b = pack_steps(std::span<const ShownStep>(*f.steps).first(f.used));
            std::lock_guard lock(mutex_);
            packed_bytes_ += b.size();
            packed_.push_back(std::move(b));
            if (spare_.size() < 3) spare_.push_back(std::move(f.steps));
        } catch (...) {
            std::lock_guard lock(mutex_);
            failed_ = true;
        }
    }
}

std::shared_ptr<ShownRace> ShownRaceRecorder::finish() noexcept {
    try {
        const bool cut = stopped_;
        if (filled_ > 0 && filling_) hand_over();
        stopped_ = true;
        {
            std::lock_guard lock(mutex_);
            closing_ = true;
        }
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
        if (packed_.empty()) return nullptr;
        auto r = std::make_shared<ShownRace>();
        r->cars = u32(cars_), r->racers.resize(cars_), r->chunks = std::move(packed_);
        packed_.clear();
        r->steps = std::min<u32>(steps_, u32(r->chunks.size()) * ShownRace::kChunkSteps);
        r->cut_short = cut || failed_ || r->steps < steps_;
        r->events = std::move(events_);
        std::erase_if(r->events, [&](const ShownEvent& e) { return e.step >= r->steps; });
        return r;
    } catch (const std::exception& e) {
        LOG_WARN("Replay: this race's recording is lost: %s", e.what());
        return nullptr;
    }
}

} // namespace gt4r::race
