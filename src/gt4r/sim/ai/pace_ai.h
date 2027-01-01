#pragma once

// The smarter drivers (ours, not the game's; docs/specs/smart_drivers.md): the driving of VeganPizza40's Pace AI from Gran
// Turismo 3 Race Edition (src/sim/exact/pace_ai.{h,cpp}, MIT), ported to Gran Turismo 4's cars, tires and roads.
//
// The driver follows a racing line of its own (the least curving line the road and its walls leave room for) at speeds planned
// for the whole lap from what the car can do: its grip, its braking, and what it learned in practice laps before the race
// (pace_practice.h). It steers by asking the front tires for a share of their grip, by their own curve. In traffic it moves off its
// line to pass, keeps a car's width beside others and gives way to a car that laps it.
//
// The game's own driver (drivers.h) still runs underneath, for the start's hold, the rolling start, the pits, the recovery
// after a spin and the race's end: this one takes over only while the car races.
//
// Nothing here knows of a session: the caller gives what the driver sees and takes what it asks for. All of it is the
// console's arithmetic (ee::F): the same bits on every machine, so a replay runs the same everywhere.
//
// Frame: the simulation's (x, y across the ground, left positive offsets; course x = x, course z = -y).

#include "base/ee_float.h"
#include "gt4r/base/types.h"

#include <array>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace gt4r::sim::ai {

using gt3r::s8;

// The racing line, a point every two metres.
struct PacePoint {
    using F = gt3r::ee::F;
    F x, y;
    F tx, ty;         // unit tangent
    F len;            // to the next point (m)
    F kappa;          // curvature (1/m, left positive), smoothed
    F room_l, room_r; // how far left / right of it the car's center may go beside another car (m)
};

struct PacePath {
    std::vector<PacePoint> p;
    gt3r::ee::F lap; // the lap (m, course distance)
    bool ok() const { return p.size() > 16; }
    size_t wrap(s64 i) const {
        const s64 n = s64(p.size());
        return size_t(((i % n) + n) % n);
    }
};

// The road as the line's search asks for it.
struct PaceRoad {
    using F = gt3r::ee::F;
    struct Ground {
        F height;
        bool road = false; // the car may use it (tarmac or a kerb, not the pit lane)
        bool kerb = false;
    };
    struct Wall {
        F ax, ay, bx, by, h; // (h: the height of its middle)
    };
    // The ground under (x, y), looked for downwards from 2.5 m above height h; false where there is none.
    std::function<bool(F x, F y, F h, Ground& out)> ground;
    unsigned threads = 1; // to ask it on (its answers the same at once from several)
    std::vector<Wall> walls;
};

// The racing line from the course's main driving line (xs, ys: a closed line, a point about every metre; h0 the road's height
// at the first). `clear`: the car's center's least distance to a wall, `edge`: to the road's edge; `passes` of the
// search. Empty where the line is too short.
PacePath pace_path(std::vector<gt3r::ee::F> xs, std::vector<gt3r::ee::F> ys, gt3r::ee::F h0, gt3r::ee::F lap, const PaceRoad& road,
                   gt3r::ee::F clear = gt3r::ee::F(2.3f), gt3r::ee::F edge = gt3r::ee::F(1.1f), int passes = 6);

// What a car can do: cornering lat (1 + lat_k v^2), braking brake (m/s^2) on the same terms.
struct PaceModel {
    gt3r::ee::F lat, lat_k, brake;
};

// A car's plan for the lap.
struct PaceProfile {
    using F = gt3r::ee::F;
    PaceModel m;
    std::vector<F> scale; // per point: its cornering speed over the model's, as learned
    std::vector<F> v;     // per point: the speed planned (m/s)
    F brake_scale = F(1.0f);
    std::vector<F> aim;   // per point: the offset steered for (m, left positive; empty: none), off a kerb or an edge that cost the car
    bool wide_exit = false; // onto a long straight 10 % over the plan, running wide flat out (kept where practice found it quicker)
};
// The plan's speeds: each point's cornering speed, then the braking back from every point within the grip its cornering leaves.
void pace_speeds(const PacePath& path, PaceProfile& prof, gt3r::ee::F top);

// The race's plans, shared by a field and its copies.
struct PaceShared {
    PacePath path;
    std::vector<std::shared_ptr<const PaceProfile>> cars; // by car (null: the game's driver drives it)
    int level = 3; // 0 easy .. 3 professional
};
constexpr int kPaceLevels = 4;
// A level's share of the limit practice found (easy 82 %, normal 88.2, hard 93, professional 100), in thousandths.
int pace_level_share(int level);
const char* pace_level_name(int level);

// A car's state, kept by the field and copied with it.
struct PaceCar {
    using F = gt3r::ee::F;
    s32 idx = -1;      // the nearest point of the line
    F turned;          // the angle of the car's nose to the path there, as it last drove
    F share_i;         // the turning rate's error's integral (a share of the front's grip)
    F lat_err;         // the offset from the line (m, left positive)
    F e_i;             // its integral
    bool driving = false;
    F off, off_goal;   // the offset it drives and the one it goes to
    F off_v;
    F stuck, fr;       // held up behind a slower car: for how long now, and lately (s)
    s32 pass_car = -1; // the car it is passing and the side (1 left, -1 right)
    s8 pass_side = 0;
    F pass_best, pass_t;
    s32 near = -1;     // any car's nearest point as the others last found it
    bool give = false; // letting a car by
    s32 lapper = -1;   // the car a lap or more ahead close behind it, and for how long
    F lapper_t;
    s8 rejoin = 0;     // out of the pits: the side of the road kept, until point rejoin_end
    bool left_pits = false;
    s32 rejoin_end = -1;
    u8 launch = 2;     // 2 before it first drives, 1 while it keeps the lane of its grid place, 0 after
    s32 launch_end = -1;
    F lane, lane_at, launch_t;
    u16 lap = 0;       // laps past the line's first point
    u8 slip = 0;       // a mistake made here: 1 braking early, 2 running wide
    // Practice: what each point saw this lap (bit 0 over the limit, bit 1 driven), the most grip used there, and a kerb's blow
    // (1 left, -1 right) or a side's wheels off the road (2, -2).
    std::vector<u8> seen;
    std::vector<F> used;
    std::vector<s8> hit;
    std::vector<F> most; // the highest speed scale left to try there
    F last_v;
};

// Any car of the race as the drivers see it.
struct PaceOther {
    gt3r::ee::F x, y, vx, vy, speed, course; // course: its distance along the course (m)
    s32 lap = 0;
    bool out = false; // finished, or not in the race
};

// The car driven.
struct PaceSelf {
    using F = gt3r::ee::F;
    size_t car = 0;
    F hx, hy;               // where it points (unit)
    F yaw_rate, dt;
    F steer_dir;            // the steered wheels' mean direction of travel against the body (rad)
    F peak_front, peak_rear;// the slip angles their tires grip most at
    F slip_front, slip_rear;// and the mean ones they have
    F used_front, used_rear;// the share of their sideways grip those give
    std::array<F, 11> slip_at{}; // the slip angle the front tires give 0, 10 .. 100 % of it at
    F wear = F(1.0f);       // the grip the tires' wear leaves
    bool first_gear = false;
    bool wall = false;      // it touches a wall
    bool kerb_l = false, kerb_r = false, off_l = false, off_r = false; // wheels of a side on a kerb, off the road
};

struct PaceOut {
    gt3r::ee::F steer; // the steered wheels' angle wanted (rad, left positive)
    gt3r::ee::F throttle, brake;
};

// A step of the driver: false when it leaves the car to the game's driver (far off its line).
bool pace_drive(const PaceSelf& c, PaceCar& st, const PaceShared& sh, std::span<const PaceOther> cars, std::span<PaceCar> all, PaceOut& out);
// The car is in the game's driver's hands this step (`from_pits`: leaving the pits).
void pace_leave(PaceCar& st, bool from_pits);

// Practice, after a lap: a point's speed up where the car had grip to spare, down before where it went over its limit.
// Returns the points that went over.
int pace_learn(const PacePath& path, PaceProfile& prof, PaceCar& st, gt3r::ee::F top);
// Its part for the steering: the aim moved off the kerbs and edges the lap hit.
void pace_keep_off(const PacePath& path, PaceProfile& prof, PaceCar& st);

} // namespace gt4r::sim::ai
