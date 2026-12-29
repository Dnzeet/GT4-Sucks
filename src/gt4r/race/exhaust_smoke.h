#pragma once

// Ours: smoke from a mod car's exhaust ends ([exhaust_smoke] in its car file; docs/MODDING.md "Exhaust smoke"). A picture only:
// nothing of the simulation reads it. Its puffs are its own pool, beside the tires' (the shared engine's TyreSmoke), drawn with
// the course's smoke picture and always blended normally, so dark smoke is dark on every course.

#include "gt4r/base/types.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/race/exhaust_flames.h"
#include "race/tyre_smoke.h"
#include "render/gpu_model.h"
#include "render/view3d.h"

#include <memory>
#include <vector>

namespace gt4r::race {

// The share of the smoke at these revs by the car file's `rpm` points: straight lines between them, the first's below it and
// the last's above.
float smoke_at_rpm(const std::vector<std::pair<float, float>>& points, float rpm);

// How much a car's engine smokes, 0 .. 1: most with the throttle just opened and at low revs under load, little at idle. With
// `rpm` points in its car file, by them and the throttle alone.
class ExhaustSmokeLoad {
public:
    // One step: the throttle 0 .. 1, the revs and the most the engine turns.
    float step(const db::ModCarDef::ExhaustSmokeSpec& spec, float throttle, float rpm, float max_rpm, float seconds);

private:
    float followed_ = 0; // the throttle, followed slowly: what a sudden press is ahead of
};

class ExhaustSmoke {
public:
    static constexpr size_t kPuffs = 1536;
    struct Puff {
        bool live = false, right = false;
        int picture = 0; // of the smoke picture's four
        float age = 0, life = 1, size = 0, grow = 0, alpha = 0, rot = 0;
        float rgb[3] = {0, 0, 0};
        float floor = -1e9f; // the road under it
        render::Vec3 pos, velocity;
    };
    struct State {
        std::vector<Puff> puffs;
        std::vector<ExhaustSmokeLoad> loads;
        size_t next = 0;
        u32 seed = 0;
    };

    // `env0`: the course's environment block, `picture`: its smoke picture (Tex1). False when the course has none.
    bool load(render::GpuContext& ctx, ByteSpan env0, ByteSpan picture);
    bool loaded() const { return gpu_ != nullptr; }
    void clear();

    // One step of a car: `ends` in the model's frame, `body` that frame in the world, `light` the sun's share on the road there,
    // `floor` the road's height (the puffs roll over it: one that sank into it would end in a straight line).
    void emit(size_t car, const db::ModCarDef::ExhaustSmokeSpec& spec, const std::vector<ExhaustEnd>& ends, const render::Mat4& body,
              const render::Vec3& velocity, float throttle, float rpm, float max_rpm, float light, float seconds, float floor = -1e9f);
    void update(float seconds);
    void add_items(std::vector<render::DrawItem>& items, const render::Vec3& eye, const render::Vec3& right, const render::Vec3& up,
                   const gt3r::race::SmokeView& view);

    size_t live() const;
    float farthest(const render::Vec3& eye) const; // TyreSmoke::farthest
    const std::vector<Puff>& puffs() const { return state_.puffs; }
    const State& state() const { return state_; }
    void set_state(const State& s) { state_ = s; }

private:
    float random() { return flame_random(state_.seed); }
    State state_{std::vector<Puff>(kPuffs), {}, 0, 0x54321098};
    float daylight_ = 1; // the course's own smoke's brightness: dark at night
    std::vector<gt3r::scene::Vertex> verts_;
    std::unique_ptr<render::GpuModel> gpu_;
};

} // namespace gt4r::race
