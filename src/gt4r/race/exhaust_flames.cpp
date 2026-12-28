#include "gt4r/race/exhaust_flames.h"

#include "gt4r/formats/model/mdls.h"
#include "gt4r/race/puff_flame.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace gt4r::race {

namespace {

using render::Mat4;
using RVec = render::Vec3;

constexpr u32 kSeed = 0x54321098; // the object's seed at its start (0x3D6C18)
constexpr int kFrames = 6;        // the shapes a model switches between by the callback's id 0

float f32_at(ByteSpan d, size_t o) {
    float v;
    std::memcpy(&v, d.data() + o, 4);
    return v;
}

Mat4 columns(const RVec& x, const RVec& y, const RVec& z, const RVec& at) {
    Mat4 m;
    m.m = {x.x, x.y, x.z, 0, y.x, y.y, y.z, 0, z.x, z.y, z.z, 0, at.x, at.y, at.z, 1};
    return m;
}

// The end's heading about y: its axes with +z along the direction across the ground (+x when it points
// straight up or down).
void heading(const RVec& d, RVec& x, RVec& z) {
    const float h = std::sqrt(d.x * d.x + d.z * d.z);
    if (h > 1e-6f) x = {d.z / h, 0, -d.x / h}, z = {d.x / h, 0, d.z / h};
    else x = {1, 0, 0}, z = {0, 0, 1};
}

float smooth01(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// A model of textured squares, added to what is behind without depth writes. Each square: four corners (position, uv).
gt3r::scene::Model puff_model(const std::vector<u8>& rgba, const std::vector<std::array<float, 20>>& squares, u32 color) {
    gt3r::scene::Model m;
    m.name = "puff";
    gt3r::scene::Texture t;
    t.name = "puff";
    t.width = t.height = puff::kSize;
    std::vector<u32> texels(size_t(puff::kSize) * puff::kSize);
    for (size_t i = 0; i < texels.size(); ++i)
        texels[i] = u32(rgba[4 * i]) | u32(rgba[4 * i + 1]) << 8 | u32(rgba[4 * i + 2]) << 16 | u32(rgba[4 * i + 3]) << 24;
    t.rgba = std::move(texels);
    t.clamp_u = t.clamp_v = true;
    m.textures.push_back(std::move(t));
    gt3r::scene::Mesh mesh;
    for (const auto& q : squares) {
        const u32 base = u32(mesh.vertices.size());
        for (int k = 0; k < 4; ++k) {
            gt3r::scene::Vertex v;
            v.pos[0] = q[size_t(5 * k)], v.pos[1] = q[size_t(5 * k + 1)], v.pos[2] = q[size_t(5 * k + 2)];
            v.normal[1] = 1;
            v.uv[0] = q[size_t(5 * k + 3)], v.uv[1] = q[size_t(5 * k + 4)];
            v.color = color;
            mesh.vertices.push_back(v);
        }
        for (const u32 i : {0u, 1u, 2u, 0u, 2u, 3u}) mesh.indices.push_back(base + i);
    }
    gt3r::scene::Primitive p;
    p.index_count = u32(mesh.indices.size());
    p.texture = 0;
    p.flags = gt3r::scene::kUnlit | gt3r::scene::kAdditive | gt3r::scene::kNoDepthWrite | gt3r::scene::kDoubleSided;
    mesh.primitives.push_back(p);
    m.meshes.push_back(std::move(mesh));
    m.compute_bounds();
    return m;
}

} // namespace

float flame_random(u32& seed) {
    seed = seed * 17u + 17u;
    const u32 v = seed ^ std::rotl(seed, 16);
    if (v == 0) return 0.0f;
    const int h = 31 - std::countl_zero(v); // the top set bit
    // The bit just under the top one is dropped; the rest makes the fraction, kept to 23 bits.
    float frac = 0;
    if (h >= 2) {
        u32 m = v & ((1u << (h - 1)) - 1u);
        int bits = h - 1;
        if (bits > 23) m >>= (bits - 23), bits = 23;
        frac = float(m) / float(1u << bits);
    }
    return std::ldexp(1.0f + frac, h - 32);
}

void ExhaustFlames::reset() {
    flames_ = {};
    strong_ = started_ = false;
    seed_ = kSeed;
}

void ExhaustFlames::step(float strength, float seconds) {
    const bool strong = strength > 0.1f;
    bool start = strong && !strong_;
    strong_ = strong;
    if (start && strength < flame_random(seed_)) start = false;
    for (Flame& f : flames_) {
        if (f.on) {
            f.t += seconds * f.rate;
            if (f.t > 1.0f) f.t = 0, f.on = false;
        } else if (start) {
            f.on = true;
            f.rate = 1.0f / (flame_random(seed_) * 0.1f + 0.1f);
            f.t = -f.rate * (flame_random(seed_) * 0.02f + 0.01f);
            f.roll = flame_random(seed_) * 360.0f;
            f.size = flame_random(seed_) * 0.4f + 0.8f;
            f.strength = -1.0f;
            f.width = 1.0f;
            started_ = true;
        }
    }
}

bool ExhaustFlames::take_started() {
    const bool s = started_;
    started_ = false;
    return s;
}

void ExhaustFlames::trigger_flame(float rate_min, float rate_max, float size_min, float size_max, bool stagger) {
    bool any = false;
    for (Flame& f : flames_) {
        if (f.on) continue;
        f.on = true;
        f.rate = rate_min + flame_random(seed_) * (rate_max - rate_min);
        f.t = stagger ? -f.rate * (flame_random(seed_) * 0.025f) : 0.0f;
        f.roll = flame_random(seed_) * 360.0f;
        f.size = size_min + flame_random(seed_) * (size_max - size_min);
        f.strength = -1.0f;
        f.width = 1.0f;
        any = true;
    }
    if (any) started_ = true;
}

bool ExhaustFlames::trigger_pop(float strength, float twin) {
    const float s = std::clamp(strength, 0.0f, 1.0f);
    const int n = std::clamp(slots_, 1, 4);
    const auto find_empty = [&](int from) -> int {
        for (int k = 0; k < n; ++k) {
            const int idx = (from + k) % n;
            if (!flames_[size_t(idx)].on) return idx;
        }
        return -1;
    };
    const int start = std::min(n - 1, int(flame_random(seed_) * float(n)));
    const int first = find_empty(start);
    if (first < 0) return false;
    const auto light = [&](int idx, float delay) {
        Flame& f = flames_[size_t(idx)];
        f.on = true;
        f.rate = (8.5f - 4.0f * s) + flame_random(seed_) * (2.0f + 0.5f * s);
        f.t = -f.rate * delay;
        f.roll = flame_random(seed_) * 360.0f;
        f.size = (0.70f + 0.35f * s) + flame_random(seed_) * (0.20f + 0.15f * s);
        f.strength = s;
        f.width = 1.0f;
    };
    light(first, 0.0f);
    started_ = true;
    if (n > 1 && flame_random(seed_) < twin) {
        const int second = find_empty((first + 1) % n);
        if (second >= 0) light(second, flame_random(seed_) * 0.03f);
    }
    return true;
}

bool ExhaustFlames::trigger_flicker(float strength) {
    const float s = std::clamp(strength, 0.0f, 1.0f);
    const int n = std::clamp(slots_, 1, 4);
    const int start = std::min(n - 1, int(flame_random(seed_) * float(n)));
    for (int k = 0; k < n; ++k) {
        Flame& f = flames_[size_t((start + k) % n)];
        if (f.on) continue;
        f.on = true;
        f.rate = 9.0f + flame_random(seed_) * 7.0f; // 60 .. 110 ms
        f.t = 0.0f;
        f.roll = flame_random(seed_) * 360.0f;
        f.size = 0.55f + 0.25f * s + flame_random(seed_) * 0.10f;
        f.strength = 0.1f;
        f.width = 0.45f;
        return true;
    }
    return false;
}

bool ExhaustFlames::showing() const {
    for (const Flame& f : flames_)
        if (f.t > 0) return true;
    return false;
}

std::vector<ExhaustEnd> read_exhaust_ends(ByteSpan file) {
    std::vector<ExhaustEnd> out;
    if (file.size() < 0x40 || !gt3r::has_magic(file, "CAR4")) return out;
    const u32 info = rd32(file, 0x10);
    if (!info || info + 0x40 > file.size()) return out;
    // Info +0x38: count, offset from the file's start; 0x18 bytes each (position, direction), in the model's frame.
    const u32 n = rd32(file, info + 0x38), at = rd32(file, info + 0x3C);
    for (u32 i = 0; i < n && i < 16 && at + 0x18 * size_t(i) + 0x18 <= file.size(); ++i) {
        const size_t o = at + 0x18 * size_t(i);
        ExhaustEnd e;
        e.pos = {f32_at(file, o), f32_at(file, o + 4), f32_at(file, o + 8)};
        e.dir = {f32_at(file, o + 12), f32_at(file, o + 16), f32_at(file, o + 20)};
        const float len = render::length(e.dir);
        e.dir = len > 1e-6f ? e.dir * (1.0f / len) : RVec{0, 0, 1};
        out.push_back(e);
    }
    return out;
}

ExhaustFlameLook::ExhaustFlameLook(render::GpuContext& ctx, ByteSpan set, ByteSpan env0) {
    // The puff's model: 1 long (+z, away from the mouth) and 1 wide. Three squares through its axis, one across it.
    std::vector<std::array<float, 20>> side;
    for (int k = 0; k < 3; ++k) {
        const float a = float(k) * 1.04719755f, x = 0.5f * std::cos(a), y = 0.5f * std::sin(a);
        side.push_back({-x, -y, 0, 0, 0, -x, -y, 1, 1, 0, x, y, 1, 1, 1, x, y, 0, 0, 1});
    }
    const std::vector<std::array<float, 20>> across{{-0.5f, -0.5f, 0.45f, 0, 0, 0.5f, -0.5f, 0.45f, 1, 0, 0.5f, 0.5f, 0.45f, 1, 1,
                                                     -0.5f, 0.5f, 0.45f, 0, 1}};
    for (int shape = 0; shape < 2; ++shape)
        for (int k = 0; k < puff::kFrames; ++k) {
            const int seed = 11 + 29 * shape;
            gt3r::scene::Model m = puff_model(puff::picture(k, seed, false), side, 0xB0FFFFFFu);
            const gt3r::scene::Model end = puff_model(puff::picture(k, seed, true), across, 0xC0FFFFFFu);
            m.textures.push_back(end.textures[0]);
            gt3r::scene::Mesh disc = end.meshes[0];
            disc.primitives[0].texture = 1;
            m.meshes.push_back(std::move(disc));
            m.compute_bounds();
            puff_[shape].push_back(std::make_unique<render::GpuModel>(ctx, m));
        }
    const std::vector<std::array<float, 20>> floor{{-0.5f, 0.01f, -0.5f, 0, 0, 0.5f, 0.01f, -0.5f, 1, 0, 0.5f, 0.01f, 0.5f, 1, 1,
                                                    -0.5f, 0.01f, 0.5f, 0, 1}};
    puff_light_ = std::make_unique<render::GpuModel>(ctx, puff_model(puff::picture(1, 11, true), floor, 0x50FFFFFFu));
    // The course's flame color and sizes (Env0 +0x17B4: RGBA, then the flame's size and the glow's); all six 1 when
    // the color is all 0 (0x397C38).
    float rgba[4] = {1, 1, 1, 1};
    if (env0.size() >= 0x17CC) {
        float v[6];
        std::memcpy(v, env0.data() + 0x17B4, sizeof v);
        if (v[0] != 0 || v[1] != 0 || v[2] != 0 || v[3] != 0) {
            for (int k = 0; k < 4; ++k) rgba[k] = v[k];
            size_[0] = v[4], size_[1] = v[5];
        }
    }
    const size_t set_at = set.size() >= 4 && gt3r::has_magic(set, "MDLS") ? 0 : [&] {
        const std::vector<size_t> sets = mdls::find_model_sets(set);
        if (sets.empty()) throw FormatError("after_fire: no model set");
        return sets[0];
    }();
    const ByteSpan mdl = set.subspan(set_at);
    gt3r::gtm1::SharedBuilds shared; // (pictures the frames have in common)
    for (int k = 0; k < kFrames; ++k)
        for (int w = 0; w <= kWeights; ++w) {
            mdls::Scene scene;
            scene.resolve_callbacks = true;
            scene.callback_values[0] = k;
            scene.morph_weight = float(w) / kWeights;
            mdls::Converted converted(mdl, scene, &shared);
            for (int model = 0; model < 2; ++model) {
                gt3r::gtm1::Options o;
                o.node = model;
                gt3r::scene::Model m = converted.build(o, "after_fire");
                // Both programs blend with ALPHA 0x48 (Cs x As + Cd: added to what is behind, without depth writes), which
                // the shared converter keeps as a plain blend outside a prize scene; under the course's color.
                for (gt3r::scene::Mesh& mesh : m.meshes) {
                    for (gt3r::scene::Primitive& p : mesh.primitives)
                        if (p.flags & gt3r::scene::kAlphaBlend) p.flags = (p.flags & ~u32(gt3r::scene::kAlphaBlend)) | gt3r::scene::kAdditive | gt3r::scene::kNoDepthWrite;
                    for (gt3r::scene::Vertex& vx : mesh.vertices) {
                        u32 c = 0;
                        for (int ch = 0; ch < 4; ++ch) {
                            const float x = float((vx.color >> (8 * ch)) & 0xFF) * rgba[ch];
                            c |= u32(std::clamp(int(std::lround(x)), 0, 255)) << (8 * ch);
                        }
                        vx.color = c;
                    }
                }
                frames_[size_t(model)].push_back(m.meshes.empty() ? nullptr : std::make_unique<render::GpuModel>(ctx, m));
            }
        }
}

ExhaustFlameLook::~ExhaustFlameLook() = default;

BackfireMode ExhaustFlameLook::parse_backfire_mode(std::string_view value) {
    if (value == "enhanced") return BackfireMode::Enhanced;
    if (value == "dramatic") return BackfireMode::Dramatic;
    if (value == "realistic") return BackfireMode::Realistic;
    return BackfireMode::Original;
}

ExhaustFlameLook::BackfireScale ExhaustFlameLook::parse_backfire(std::string_view value) {
    switch (parse_backfire_mode(value)) {
    case BackfireMode::Enhanced: return {1.2f, 1.65f, 1.5f};
    case BackfireMode::Dramatic: return {1.45f, 2.35f, 2.1f};
    case BackfireMode::Realistic: return {1.1f, 1.3f, 1.2f, true};
    case BackfireMode::Original: return {};
    }
    return {};
}

const render::GpuModel* ExhaustFlameLook::frame(int model, float t) const {
    // The callback's answer, int(6 t), picks the frame (past the sixth: none); the rest of 6 t is the blend.
    const float x = t * kFrames;
    const int k = int(x);
    if (k < 0 || k >= kFrames) return nullptr;
    const int w = int(std::lround(std::clamp(x - float(k), 0.0f, 1.0f) * kWeights));
    const auto& list = frames_[size_t(model)];
    const size_t i = size_t(k * (kWeights + 1) + w);
    return i < list.size() ? list[i].get() : nullptr;
}

void ExhaustFlameLook::add_flame_items(std::vector<render::DrawItem>& items, const Mat4& body, const std::vector<ExhaustEnd>& ends,
                                       const ExhaustFlames& flames, BackfireScale scale, float speed) const {
    for (size_t i = 0; i < ends.size(); ++i) {
        const ExhaustFlames::Flame& f = flames.flames()[i & 3];
        if (!(f.t > 0)) continue;
        const render::GpuModel* g = frame(0, f.t);
        if (!g) continue;
        // Turned about y to the end's heading and about x to its slope: the model's +z along the direction.
        RVec x, z;
        heading(ends[i].dir, x, z);
        z = ends[i].dir;
        const RVec y = render::cross(z, x);
        const float s = size_[0] * f.size;
        const float stretch = f.strength >= 0.0f ? 0.75f + 0.5f * f.strength : 1.0f;
        if (scale.puff) {
            // A short ragged ball at the mouth, in metres; its size follows the pop's strength.
            const float power = f.strength >= 0.0f ? std::clamp(f.strength, 0.0f, 1.0f) : 0.5f;
            const float size = s * (0.5f + 0.5f * std::min(f.width, 1.0f));
            const float length = size * (0.24f + 0.34f * power), width = size * (0.22f + 0.28f * power);
            const float v = std::clamp(std::fabs(speed) / 60.0f, 0.0f, 1.0f);
            const float drift = smooth01(0.40f, 1.0f, f.t) * (0.05f + 0.15f * v); // left behind the mouth
            const int shape = int(std::fabs(f.roll)) & 1;
            const auto add = [&](int k, float back, float w, float l, float alpha) {
                if (alpha <= 0.01f) return;
                const Mat4 place = body * columns(x, y, z, {ends[i].pos.x + z.x * back, ends[i].pos.y + z.y * back,
                                                           ends[i].pos.z + z.z * back});
                render::DrawItem it{puff_[shape][size_t(k)].get(),
                                    place * render::rotate_z(f.roll * (3.14159265f / 180)) * render::scale({w, w, l}), 0};
                it.alpha = std::min(alpha, 1.0f);
                items.push_back(it);
            };
            const int k = std::clamp(int(f.t * puff::kFrames), 0, puff::kFrames - 1);
            add(k, drift, width, length, 1.0f - 0.4f * smooth01(0.60f, 1.0f, f.t));
            // The small flame that stays in the mouth after a hard pop.
            if (power > 0.4f && f.t > 0.45f) add(0, 0.0f, width, length, 1.0f - smooth01(0.70f, 1.0f, f.t));
            continue;
        }
        const Mat4 m = body * columns(x, y, z, ends[i].pos) * render::rotate_z(f.roll * (3.14159265f / 180)) *
                       render::scale({s * scale.width * f.width, s * scale.width * f.width, s * scale.length * stretch});
        items.push_back({g, m, 0});
    }
}

void ExhaustFlameLook::add_glow_items(std::vector<render::DrawItem>& items, const Mat4& ground, const std::vector<ExhaustEnd>& ends,
                                      const ExhaustFlames& flames, BackfireScale scale) const {
    for (size_t i = 0; i < ends.size(); ++i) {
        const ExhaustFlames::Flame& f = flames.flames()[i & 3];
        if (!(f.t > 0)) continue;
        const render::GpuModel* g = frame(1, f.t);
        if (!g) continue;
        // On the road under the end, turned about y to its heading only.
        RVec x, z;
        heading(ends[i].dir, x, z);
        const float s = size_[1] * f.size * scale.glow;
        const Mat4 m = ground * columns(x, {0, 1, 0}, z, {ends[i].pos.x, 0, ends[i].pos.z}) * render::scale({s, s, s});
        if (scale.puff) { // a small blue light on the road instead of the game's orange one
            const float d = 0.6f + 0.6f * std::clamp(f.strength, 0.0f, 1.0f);
            render::DrawItem it{puff_light_.get(),
                                ground * columns(x, {0, 1, 0}, z, {ends[i].pos.x, 0, ends[i].pos.z}) * render::scale({d, 1.0f, d}), 0};
            it.alpha = 1.0f - smooth01(0.30f, 1.0f, f.t);
            items.push_back(it);
            continue;
        }
        items.push_back({g, m, 0});
    }
}

} // namespace gt4r::race
