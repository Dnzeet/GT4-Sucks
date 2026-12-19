#include "gt4r/settings/mod_car_adjust.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace gt4r::settings {

namespace {

constexpr std::string_view kPrefix = "mod_car.";
constexpr const char* kLampPrefix[3] = {"head", "tail", "brake"};

std::string section_name(std::string_view label) {
    return std::string(kPrefix) + gt3r::to_lower(gt3r::trim(label));
}

bool near_zero(float v) { return std::fabs(v) < 1e-4f; }

bool parse_bool(const std::optional<std::string>& s, bool fallback) {
    if (!s) return fallback;
    const std::string t = gt3r::to_lower(gt3r::trim(*s));
    if (t == "1" || t == "true" || t == "on" || t == "yes") return true;
    if (t == "0" || t == "false" || t == "off" || t == "no") return false;
    return fallback;
}

float parse_float(const std::optional<std::string>& s, float fallback) {
    if (!s) return fallback;
    const std::string t(gt3r::trim(*s));
    if (t.empty()) return fallback;
    char* end = nullptr;
    const float v = std::strtof(t.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v)) return fallback;
    return v;
}

int parse_int(const std::optional<std::string>& s, int fallback) {
    if (!s) return fallback;
    const std::string t(gt3r::trim(*s));
    if (t.empty()) return fallback;
    char* end = nullptr;
    const long v = std::strtol(t.c_str(), &end, 10);
    if (!end || *end != '\0') return fallback;
    return int(v);
}

std::array<float, 3> parse_vec3(const std::optional<std::string>& s, std::array<float, 3> fallback) {
    if (!s) return fallback;
    std::string normalized(*s);
    for (char& ch : normalized)
        if (ch == ',') ch = ' ';
    float x = 0, y = 0, z = 0;
    if (std::sscanf(normalized.c_str(), " %f %f %f", &x, &y, &z) == 3 &&
        std::isfinite(x) && std::isfinite(y) && std::isfinite(z))
        return {x, y, z};
    return fallback;
}

std::string fmt_float(float v) {
    if (near_zero(v)) v = 0.0f;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", double(v));
    return buf;
}

std::string fmt_vec3(const std::array<float, 3>& v) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.3f %.3f %.3f",
                  double(near_zero(v[0]) ? 0.0f : v[0]),
                  double(near_zero(v[1]) ? 0.0f : v[1]),
                  double(near_zero(v[2]) ? 0.0f : v[2]));
    return buf;
}

std::array<float, 3> normalize_dir(std::array<float, 3> d) {
    const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!std::isfinite(len) || len < 1e-4f) return {0.0f, 0.0f, 1.0f};
    return {d[0] / len, d[1] / len, d[2] / len};
}

} // namespace

bool LampGroupAdjust::is_default() const {
    return near_zero(spread_x_mm) && near_zero(offset_y_mm) && near_zero(offset_z_mm) &&
           std::fabs(scale - 1.0f) < 1e-3f;
}

bool ModCarAdjust::any_body() const {
    return !near_zero(body_lower_mm) || !near_zero(body_offset_x_mm) || !near_zero(body_offset_z_mm);
}

bool ModCarAdjust::any_lamps() const {
    if (!lamps_override) return false;
    for (const LampGroupAdjust& g : lamps)
        if (!g.is_default()) return true;
    return false;
}

bool ModCarAdjust::any() const {
    return any_body() || exhaust_override || any_lamps();
}

std::string ModCarAdjust::key() const {
    if (!any()) return {};
    std::string out = "adj:";
    if (any_body()) {
        char b[64];
        std::snprintf(b, sizeof b, "b(%.2f,%.2f,%.2f)", double(body_lower_mm), double(body_offset_x_mm), double(body_offset_z_mm));
        out += b;
    }
    if (exhaust_override) {
        out += "e(";
        for (const ExhaustTipAdjust& t : effective_exhausts(*this)) {
            char b[96];
            std::snprintf(b, sizeof b, "%.3f,%.3f,%.3f/%.2f,%.2f,%.2f;",
                          double(t.pos[0]), double(t.pos[1]), double(t.pos[2]),
                          double(t.dir[0]), double(t.dir[1]), double(t.dir[2]));
            out += b;
        }
        out += ")";
    }
    if (any_lamps()) {
        out += "l(";
        for (int i = 0; i < 3; ++i) {
            char b[64];
            std::snprintf(b, sizeof b, "%d:%.1f,%.1f,%.1f,%.2f;", i,
                          double(lamps[size_t(i)].spread_x_mm), double(lamps[size_t(i)].offset_y_mm),
                          double(lamps[size_t(i)].offset_z_mm), double(lamps[size_t(i)].scale));
            out += b;
        }
        out += ")";
    }
    return out;
}

ModCarAdjust load_mod_car_adjust(const gt3r::IniDocument& cfg, std::string_view label) {
    ModCarAdjust out;
    const std::string sec = section_name(label);
    if (!cfg.find(sec)) return out;

    out.body_lower_mm = std::clamp(parse_float(cfg.get(sec, "body_lower_mm"), 0.0f), -500.0f, 500.0f);
    out.body_offset_x_mm = std::clamp(parse_float(cfg.get(sec, "body_offset_x_mm"), 0.0f), -500.0f, 500.0f);
    out.body_offset_z_mm = std::clamp(parse_float(cfg.get(sec, "body_offset_z_mm"), 0.0f), -1000.0f, 1000.0f);

    out.exhaust_override = parse_bool(cfg.get(sec, "exhaust_override"), false);
    out.exhaust_tips = std::clamp(parse_int(cfg.get(sec, "exhaust_tips"), 2), 1, 4);
    out.exhaust_mirror = parse_bool(cfg.get(sec, "exhaust_mirror"), true);
    for (int i = 0; i < 4; ++i) {
        const std::string pkey = "exhaust_" + std::to_string(i + 1) + "_pos";
        const std::string dkey = "exhaust_" + std::to_string(i + 1) + "_dir";
        out.exhausts[size_t(i)].pos = parse_vec3(cfg.get(sec, pkey), out.exhausts[size_t(i)].pos);
        out.exhausts[size_t(i)].dir = normalize_dir(parse_vec3(cfg.get(sec, dkey), out.exhausts[size_t(i)].dir));
    }

    out.lamps_override = parse_bool(cfg.get(sec, "lamps_override"), false);
    for (size_t i = 0; i < 3; ++i) {
        const std::string p = kLampPrefix[i];
        out.lamps[i].spread_x_mm = std::clamp(parse_float(cfg.get(sec, "lamp_" + p + "_spread_x_mm"), 0.0f), -500.0f, 500.0f);
        out.lamps[i].offset_y_mm = std::clamp(parse_float(cfg.get(sec, "lamp_" + p + "_y_mm"), 0.0f), -500.0f, 500.0f);
        out.lamps[i].offset_z_mm = std::clamp(parse_float(cfg.get(sec, "lamp_" + p + "_z_mm"), 0.0f), -1000.0f, 1000.0f);
        out.lamps[i].scale = std::clamp(parse_float(cfg.get(sec, "lamp_" + p + "_scale"), 1.0f), 0.1f, 4.0f);
    }
    return out;
}

void clear_mod_car_adjust(gt3r::IniDocument& cfg, std::string_view label) {
    const std::string sec = section_name(label);
    std::erase_if(cfg.sections(), [&](const gt3r::IniDocument::Section& s) {
        return gt3r::to_lower(s.name) == sec;
    });
}

void save_mod_car_adjust(gt3r::IniDocument& cfg, std::string_view label, const ModCarAdjust& adj) {
    clear_mod_car_adjust(cfg, label);
    if (!adj.any()) return;

    const std::string sec = section_name(label);
    if (adj.any_body()) {
        if (!near_zero(adj.body_lower_mm)) cfg.set(sec, "body_lower_mm", fmt_float(adj.body_lower_mm));
        if (!near_zero(adj.body_offset_x_mm)) cfg.set(sec, "body_offset_x_mm", fmt_float(adj.body_offset_x_mm));
        if (!near_zero(adj.body_offset_z_mm)) cfg.set(sec, "body_offset_z_mm", fmt_float(adj.body_offset_z_mm));
    }
    if (adj.exhaust_override) {
        cfg.set(sec, "exhaust_override", "1");
        cfg.set(sec, "exhaust_tips", std::to_string(std::clamp(adj.exhaust_tips, 1, 4)));
        cfg.set(sec, "exhaust_mirror", adj.exhaust_mirror ? "1" : "0");
        for (int i = 0; i < 4; ++i) {
            cfg.set(sec, "exhaust_" + std::to_string(i + 1) + "_pos", fmt_vec3(adj.exhausts[size_t(i)].pos));
            cfg.set(sec, "exhaust_" + std::to_string(i + 1) + "_dir", fmt_vec3(adj.exhausts[size_t(i)].dir));
        }
    }
    if (adj.lamps_override) {
        cfg.set(sec, "lamps_override", "1");
        for (size_t i = 0; i < 3; ++i) {
            if (adj.lamps[i].is_default()) continue;
            const std::string p = kLampPrefix[i];
            if (!near_zero(adj.lamps[i].spread_x_mm)) cfg.set(sec, "lamp_" + p + "_spread_x_mm", fmt_float(adj.lamps[i].spread_x_mm));
            if (!near_zero(adj.lamps[i].offset_y_mm)) cfg.set(sec, "lamp_" + p + "_y_mm", fmt_float(adj.lamps[i].offset_y_mm));
            if (!near_zero(adj.lamps[i].offset_z_mm)) cfg.set(sec, "lamp_" + p + "_z_mm", fmt_float(adj.lamps[i].offset_z_mm));
            if (std::fabs(adj.lamps[i].scale - 1.0f) >= 1e-3f) cfg.set(sec, "lamp_" + p + "_scale", fmt_float(adj.lamps[i].scale));
        }
    }
}

std::vector<std::string> list_adjusted_mod_cars(const gt3r::IniDocument& cfg) {
    std::vector<std::string> out;
    for (const auto& s : cfg.sections()) {
        const std::string lower = gt3r::to_lower(s.name);
        if (lower.rfind(kPrefix, 0) == 0 && lower.size() > kPrefix.size())
            out.push_back(lower.substr(kPrefix.size()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<ExhaustTipAdjust> effective_exhausts(const ModCarAdjust& adj) {
    const int n = std::clamp(adj.exhaust_tips, 1, 4);
    std::vector<ExhaustTipAdjust> out;
    out.reserve(size_t(n));
    for (int i = 0; i < n; ++i) {
        ExhaustTipAdjust tip = adj.exhausts[size_t(i)];
        if (adj.exhaust_mirror && ((i == 1 && n >= 2) || (i == 3 && n == 4))) {
            const ExhaustTipAdjust& src = adj.exhausts[size_t(i - 1)];
            tip.pos = {-src.pos[0], src.pos[1], src.pos[2]};
            tip.dir = {-src.dir[0], src.dir[1], src.dir[2]};
        }
        tip.dir = normalize_dir(tip.dir);
        out.push_back(tip);
    }
    return out;
}

} // namespace gt4r::settings
