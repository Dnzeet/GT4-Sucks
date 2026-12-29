#include "gt4r/race/exhaust_smoke.h"

#include "base/log.h"
#include "formats/gs_memory.h"
#include "formats/tex1.h"
#include "formats/texture_pack.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gt4r::race {

namespace scene = gt3r::scene;
using RVec = render::Vec3;

namespace {
constexpr float kOver = 0.85f; // a puff's middle over the road, in its sizes (the picture is clear at its rim)
}

float smoke_at_rpm(const std::vector<std::pair<float, float>>& points, float rpm) {
    if (points.empty()) return 1;
    if (rpm <= points.front().first) return points.front().second;
    for (size_t i = 1; i < points.size(); ++i) {
        const auto& [r0, s0] = points[i - 1];
        const auto& [r1, s1] = points[i];
        if (rpm < r1) return s0 + (s1 - s0) * (rpm - r0) / (r1 - r0);
    }
    return points.back().second;
}

float ExhaustSmokeLoad::step(const db::ModCarDef::ExhaustSmokeSpec& spec, float throttle, float rpm, float max_rpm, float seconds) {
    throttle = std::clamp(throttle, 0.0f, 1.0f);
    const float revs = std::clamp(rpm / std::max(max_rpm, 1.0f), 0.0f, 1.0f);
    followed_ += (throttle - followed_) * std::min(1.0f, seconds / 0.6f);
    if (!spec.rpm.empty()) return (spec.idle + (1 - spec.idle) * throttle) * smoke_at_rpm(spec.rpm, rpm);
    const float ahead = std::max(0.0f, throttle - followed_);
    const float work = std::min(1.0f, throttle * (0.85f - 0.4f * revs) + 0.7f * ahead);
    return spec.idle + (1 - spec.idle) * work;
}

bool ExhaustSmoke::load(render::GpuContext& ctx, ByteSpan env0, ByteSpan picture) {
    gpu_.reset();
    clear();
    if (picture.empty() || !gt3r::Tex1::is_tex1(picture)) return false;
    if (env0.size() >= 0x4DC) {
        float rgb[3];
        std::memcpy(rgb, env0.data() + 0x4D0, sizeof rgb); // (the tarmac's smoke)
        daylight_ = std::clamp(std::max({rgb[0], rgb[1], rgb[2]}), 0.15f, 1.0f);
    }
    scene::Model m;
    m.name = "exhaust_smoke";
    try {
        gt3r::Tex1 t = gt3r::Tex1::parse(picture);
        gt3r::GsMemory gs;
        t.upload(picture, gs);
        gt3r::Tex1::Image img = t.decode(gs, 0);
        gt3r::texture_pack::replace_decoded(picture, 0, img);
        scene::Texture st;
        st.name = "smoke";
        st.width = img.width, st.height = img.height, st.rgba = std::move(img.rgba);
        st.clamp_u = st.clamp_v = true;
        m.textures.push_back(std::move(st));
    } catch (const std::exception& e) {
        LOG_WARN("Exhaust smoke: %s", e.what());
        return false;
    }
    scene::Mesh mesh;
    mesh.name = "puffs";
    mesh.vertices.resize(kPuffs * 4);
    for (size_t i = 0; i < mesh.vertices.size(); ++i) mesh.vertices[i].pos[0] = (i & 1) ? 5000.0f : -5000.0f, mesh.vertices[i].normal[1] = 1;
    for (u32 q = 0; q < kPuffs; ++q) {
        const u32 b = q * 4;
        mesh.indices.insert(mesh.indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    scene::Primitive p;
    p.index_count = u32(mesh.indices.size());
    p.texture = 0;
    p.flags = scene::kAlphaBlend | scene::kUnlit | scene::kNoDepthWrite | scene::kDoubleSided;
    mesh.primitives.push_back(p);
    m.meshes.push_back(std::move(mesh));
    m.compute_bounds();
    verts_ = m.meshes[0].vertices;
    gpu_ = std::make_unique<render::GpuModel>(ctx, m);
    return true;
}

void ExhaustSmoke::clear() {
    for (Puff& p : state_.puffs) p.live = false;
    state_.loads.clear();
}

void ExhaustSmoke::emit(size_t car, const db::ModCarDef::ExhaustSmokeSpec& spec, const std::vector<ExhaustEnd>& ends, const render::Mat4& body,
                        const RVec& velocity, float throttle, float rpm, float max_rpm, float light, float seconds, float floor) {
    if (ends.empty()) return;
    if (state_.loads.size() <= car) state_.loads.resize(car + 1);
    const float thick = state_.loads[car].step(spec, throttle, rpm, max_rpm, seconds) * spec.amount;
    if (thick < 0.01f) return;
    // More puffs the farther the car moves in the step, so the trail has no gaps; fewer an end for a car of many ends.
    const float share = std::min(1.0f, 2.0f / float(ends.size()));
    const float wanted = std::min(4.0f, (35.0f + 1.4f * render::length(velocity)) * seconds) * share;
    const float shade = daylight_ * (0.45f + 0.55f * std::clamp(light, 0.0f, 1.0f));
    const RVec origin = body.transform_point({0, 0, 0});
    for (const ExhaustEnd& end : ends) {
        const RVec mouth = body.transform_point(end.pos), out = body.transform_point(end.dir) - origin;
        const int count = int(wanted) + (random() < wanted - std::floor(wanted) ? 1 : 0);
        for (int i = 0; i < count; ++i) {
            Puff& p = state_.puffs[state_.next]; // (the oldest one's place)
            state_.next = (state_.next + 1) % state_.puffs.size();
            p = {};
            p.live = true, p.right = random() < 0.42f;
            p.picture = std::min(3, int(random() * 4));
            p.life = (0.9f + 0.9f * random()) * (0.6f + 0.4f * std::min(1.0f, thick));
            p.size = (0.07f + 0.05f * random()) * spec.size;
            p.grow = (0.9f + 0.6f * random()) * spec.size * (0.6f + 0.4f * std::min(2.0f, thick));
            p.alpha = std::min(0.9f, 0.55f * thick);
            p.rot = random() * 6.2831853f;
            const float tone = shade * (0.85f + 0.3f * random());
            for (int c = 0; c < 3; ++c) p.rgb[c] = std::clamp(spec.color[size_t(c)] * tone, 0.0f, 1.0f);
            const float back = (float(i) + random()) / float(count) * seconds;
            p.pos = mouth - velocity * back;
            const RVec stir{random() - 0.42f, random() - 0.42f, random() - 0.42f};
            p.floor = floor, p.pos.y = std::max(p.pos.y, floor + kOver * p.size);
            p.velocity = velocity * 0.45f + out * (2.0f + 2.5f * std::clamp(throttle, 0.0f, 1.0f)) + stir * 0.9f;
        }
    }
}

void ExhaustSmoke::update(float seconds) {
    const float keep = std::exp(-seconds / 0.22f); // (the air stops a puff)
    for (Puff& p : state_.puffs) {
        if (!p.live) continue;
        p.age += seconds;
        if (p.age >= p.life) {
            p.live = false;
            continue;
        }
        p.pos = p.pos + p.velocity * seconds;
        p.velocity = p.velocity * keep;
        p.velocity.y += 0.55f * (1 - keep); // (towards a slow rise)
        p.size += p.grow * (1 - 0.6f * p.age / p.life) * seconds;
        p.pos.y = std::max(p.pos.y, p.floor + kOver * p.size);
        p.rot += (p.right ? 1.0f : -1.0f) * 0.8f * seconds;
    }
}

size_t ExhaustSmoke::live() const {
    return size_t(std::count_if(state_.puffs.begin(), state_.puffs.end(), [](const Puff& p) { return p.live; }));
}

float ExhaustSmoke::farthest(const RVec& eye) const {
    float far = 0;
    for (const Puff& p : state_.puffs)
        if (p.live) far = std::max(far, render::length(p.pos - eye) + 2.0f * p.size);
    return far;
}

void ExhaustSmoke::add_items(std::vector<render::DrawItem>& items, const RVec& eye, const RVec& right, const RVec& up, const gt3r::race::SmokeView& view) {
    if (!gpu_) return;
    std::vector<std::pair<float, u32>> order;
    for (u32 i = 0; i < state_.puffs.size(); ++i) {
        const Puff& p = state_.puffs[i];
        if (p.live && gt3r::race::TyreSmoke::visible(view, render::dot(p.pos - eye, view.forward), p.size)) order.push_back({render::length(p.pos - eye), i});
    }
    if (order.empty()) return;
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::fill(verts_.begin(), verts_.end(), scene::Vertex{});
    const auto byte = [](float v) { return u32(std::clamp(v, 0.0f, 1.0f) * 255); };
    for (size_t q = 0; q < order.size(); ++q) {
        const Puff& p = state_.puffs[order[q].second];
        const float left = 1 - p.age / p.life;
        const float a = p.alpha * std::min(1.0f, 0.35f + p.age / 0.08f) * left * std::sqrt(left) *
                        gt3r::race::TyreSmoke::fog_share(view, render::dot(p.pos - eye, view.forward));
        const u32 color = byte(p.rgb[0]) | byte(p.rgb[1]) << 8 | byte(p.rgb[2]) << 16 | byte(a) << 24;
        const float cs = std::cos(p.rot), sn = std::sin(p.rot);
        const RVec ax = (right * cs + up * sn) * p.size, ay = (up * cs - right * sn) * p.size;
        const float u0 = 0.0039f + 0.25f * float(p.picture), u1 = 0.2461f + 0.25f * float(p.picture);
        static constexpr float cx[4] = {-1, 1, 1, -1}, cy[4] = {-1, -1, 1, 1};
        for (size_t c = 0; c < 4; ++c) {
            scene::Vertex& v = verts_[q * 4 + c];
            const RVec at = p.pos + ax * cx[c] + ay * cy[c];
            v.pos[0] = at.x, v.pos[1] = at.y, v.pos[2] = at.z;
            v.normal[1] = 1;
            v.uv[0] = cx[c] < 0 ? u0 : u1, v.uv[1] = cy[c] < 0 ? 0.9922f : 0.0078f;
            v.color = color;
        }
    }
    gpu_->update_vertices(verts_);
    render::DrawItem it{gpu_.get(), {}, 0};
    it.helper = true; // (never culled: the positions change every frame)
    it.late = true;   // with the tires' smoke
    items.push_back(it);
}

} // namespace gt4r::race
