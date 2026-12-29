#include "gt4r/formats/db/mod_car_parts.h"

#include <algorithm>
#include <cstring>

namespace gt4r::db {

namespace {

// The tune shops' items of GT3 Revisited's files and this game's own. A type's categories count from 1 in the tune shop's
// order, the tires' from 0: Comfort N1 .. N3, Sports S1 .. S3, Racing R1 .. R5, dirt, snow.
constexpr PartItem kItems[] = {
    {"bkt_racing", 1, 1, true}, {"bbl_on", 2, 1, true}, {"sus_sports", 3, 1, true}, {"sus_semi_racing", 3, 2, true}, {"sus_racing", 3, 3, true},
    {"sms_on", 4, 1, true}, {"tcs_on", 5, 1, true}, {"wtr_1", 8, 1, true}, {"wtr_2", 8, 2, true}, {"wtr_3", 8, 3, true}, {"tms_close", 11, 1, true},
    {"tms_super_close", 11, 2, true}, {"tms_variable", 11, 3, true}, {"nat_1", 13, 1, true}, {"nat_2", 13, 2, true}, {"nat_3", 13, 3, true},
    {"tbk_1", 14, 1, true}, {"tbk_2", 14, 2, true}, {"tbk_3", 14, 3, true}, {"tbk_4", 14, 4, true}, {"ptp_on", 15, 1, true}, {"egb_on", 16, 1, true},
    {"dsp_on", 17, 1, true}, {"cpu_on", 18, 1, true}, {"icl_sports", 19, 1, true}, {"icl_racing_big", 19, 2, true}, {"muf_sports", 20, 1, true},
    {"muf_semi_racing", 20, 2, true}, {"muf_racing", 20, 3, true}, {"clt_high", 21, 1, true}, {"clt_twin", 21, 2, true}, {"clt_triple", 21, 3, true},
    {"fly_light", 22, 1, true}, {"fly_cr_mo", 22, 2, true}, {"fly_light_cr_mo", 22, 3, true}, {"prp_on", 23, 1, true}, {"lsd_1", 24, 1, true},
    {"lsd_15", 24, 2, true}, {"lsd_2", 24, 3, true}, {"lsd_variable", 24, 4, true},
    // Tires: GT3 Revisited's names, then this game's grades.
    {"tir_sports", 25, 4, true}, {"tir_super_hard", 25, 6, true}, {"tir_hard", 25, 7, true}, {"tir_medium_hard", 25, 7, true}, {"tir_medium", 25, 8, true},
    {"tir_medium_soft", 25, 8, true}, {"tir_soft", 25, 9, true}, {"tir_super_soft", 25, 10, true}, {"tir_dirt", 25, 11, true}, {"tir_n1", 25, 0, true},
    {"tir_n2", 25, 1, true}, {"tir_n3", 25, 2, true}, {"tir_s1", 25, 3, true}, {"tir_s2", 25, 4, true}, {"tir_s3", 25, 5, true}, {"tir_r1", 25, 6, true},
    {"tir_r2", 25, 7, true}, {"tir_r3", 25, 8, true}, {"tir_r4", 25, 9, true}, {"tir_r5", 25, 10, true}, {"tir_snow", 25, 12, true},
    // The car files' alone: the parts only this game or Spec II has.
    {"sus_original", 3, 4, false}, {"vcd_on", 10, 1, false}, {"tbk_5", 14, 5, false}, {"lsd_ayc", 24, 5, false}, {"nos_on", 27, 1, false},
    {"spc_on", 28, 1, false}, {"rig_on", kStiffnessPart, 1, false},
};

std::string_view prefix_of(std::string_view item) { return item.substr(0, item.find('_')); }

} // namespace

std::span<const PartItem> part_items() { return kItems; }

const PartItem* part_item(std::string_view item) {
    for (const PartItem& k : kItems)
        if (item == k.item) return &k;
    return nullptr;
}

std::string part_item_name(int type, int category) {
    const std::string tires = type == 26 ? " (rear)" : "";
    if (type == 26) type = 25;
    const PartItem* best = nullptr;
    for (const PartItem& k : kItems) {
        if (k.type != type) continue;
        if (k.category == category) best = &k; // (the last: the tires' own grades come after GT3 Revisited's names)
        else if (category == 0 && !best && type != 25) return std::string(prefix_of(k.item)) + "_stock";
    }
    return best ? best->item + tires : std::to_string(type) + ":" + std::to_string(category);
}

std::optional<PartPick> parse_part_pick(std::string_view item) {
    if (const PartItem* k = part_item(item)) return PartPick{k->type, k->category, std::string(item)};
    const size_t at = item.find('_');
    if (at == std::string_view::npos) return std::nullopt;
    const std::string_view what = item.substr(at + 1);
    if (what != "*" && what != "stock") return std::nullopt;
    for (const PartItem& k : kItems)
        if (prefix_of(k.item) == item.substr(0, at)) return PartPick{k.type, what == "*" ? PartPick::kAny : PartPick::kStandard, std::string(item)};
    return std::nullopt;
}

std::vector<PartPick> parse_part_picks(std::string_view item) {
    if (const std::optional<PartPick> p = parse_part_pick(item)) return {*p};
    std::vector<PartPick> out;
    if (item.empty() || item.back() != '*' || item.find('_') == std::string_view::npos) return out;
    const std::string_view start = item.substr(0, item.size() - 1);
    for (const PartItem& k : kItems) {
        const std::string_view name = k.item;
        if (name.size() <= start.size() || name.substr(0, start.size()) != start) continue;
        const std::string_view rest = name.substr(start.size());
        if (std::all_of(rest.begin(), rest.end(), [](char c) { return c >= '0' && c <= '9'; })) out.push_back({k.type, k.category, std::string(name)});
    }
    return out;
}

bool ModCarParts::sells(int type, int category) const {
    auto in = [&](const std::vector<PartPick>& list) { return std::any_of(list.begin(), list.end(), [&](const PartPick& p) { return p.names(type, category); }); };
    return (!shop_given || shop_all || in(shop)) && !in(not_sold);
}

std::optional<std::pair<size_t, int>> part_price_at(int type) {
    switch (type) {
    case 1: case 2: case 4: case 5: case 21: case 22: case 23: case 24: return std::pair<size_t, int>{0x00, 2};
    case 3: case 10: return std::pair<size_t, int>{0x0C, 2};
    case 8: case 27: return std::pair<size_t, int>{0x02, 2};
    case 11: return std::pair<size_t, int>{0x20, 2};
    case 13: case 14: return std::pair<size_t, int>{0x00, 4};
    case 15: case 16: case 17: case 18: case 19: case 20: case 28: return std::pair<size_t, int>{0x04, 2};
    case 25: return std::pair<size_t, int>{0x38, 2}; // (a pair's: the front's)
    default: return std::nullopt;
    }
}

std::vector<FitEntry> read_fits(ByteSpan f) {
    std::vector<FitEntry> out;
    if (f.size() < 8) return out;
    u64 n = 0;
    std::memcpy(&n, f.data(), 8);
    for (u64 i = 0; i < n && 8 + (i + 1) * 16 <= f.size(); ++i) {
        FitEntry e;
        std::memcpy(&e.code, f.data() + 8 + i * 16, 8);
        std::memcpy(e.rest, f.data() + 16 + i * 16, 8);
        out.push_back(e);
    }
    return out;
}

Bytes write_fits(const std::vector<FitEntry>& fits) {
    Bytes f(8 + 16 * fits.size(), 0);
    const u64 n = fits.size();
    std::memcpy(f.data(), &n, 8);
    for (size_t i = 0; i < fits.size(); ++i) std::memcpy(f.data() + 8 + 16 * i, &fits[i].code, 8), std::memcpy(f.data() + 16 + 16 * i, fits[i].rest, 8);
    return f;
}

void borrow_fits(const ModCarParts& parts, const std::vector<FitEntry>& theirs, std::vector<FitEntry>& fits, std::vector<std::string>& warnings) {
    auto has = [&](int type, int category) {
        return std::any_of(fits.begin(), fits.end(), [&](const FitEntry& e) { return e.type() == type && e.category() == category; });
    };
    bool tires = false;
    for (const std::vector<PartPick>* list : {&parts.stock, &parts.shop})
        for (const PartPick& p : *list) {
            if (p.category == PartPick::kStandard) continue;
            for (const FitEntry& e : theirs) {
                if (!p.names(e.type(), e.category()) || (e.category() == 0 && p.type != 25) || has(e.type(), e.category())) continue;
                if (p.type == 25) tires = true; // (a tire row has its car's own size)
                else fits.push_back(e);
            }
        }
    if (tires) warnings.push_back("[parts] donor: tires are not taken from another car");
    std::stable_sort(fits.begin(), fits.end(), [](const FitEntry& a, const FitEntry& b) { return a.type() < b.type(); });
}

ModCarExtraParts fit_parts(const ModCarParts& parts, std::vector<FitEntry>& fits, const std::vector<Bytes*>& sets, std::vector<std::string>& warnings,
                           std::vector<PartPick>* changed) {
    ModCarExtraParts extra;
    if (sets.empty() || std::any_of(sets.begin(), sets.end(), [](const Bytes* b) { return b->size() < 26 * 8; })) return extra;
    constexpr u64 kNone = ModCarExtraParts::kNone;
    auto find = [&](int type, int category) -> u64 {
        for (const FitEntry& e : fits)
            if (e.type() == type && e.category() == category) return e.code;
        return kNone;
    };
    auto stock = [&](int type) -> u64 {
        if (type == 27) return extra.nos;
        if (type == 28) return extra.supercharger;
        if (type < 1 || type > 26) return kNone;
        const u32 row = rd32(*sets[0], 8 * size_t(type - 1));
        return row == 0xFFFFFFFFu ? kNone : u64(type) << 32 | row;
    };
    auto set_stock = [&](int type, u64 code) {
        if (type == 27) extra.nos = code;
        else if (type == 28) extra.supercharger = code;
        else
            for (Bytes* b : sets) { // (none: all ones, row and table)
                const u32 v[2] = {u32(code), u32(code >> 32)};
                for (size_t i = 0; i < 8; ++i) (*b)[8 * size_t(type - 1) + i] = u8(v[i / 4] >> (8 * (i % 4)));
            }
    };

    // ---- what it comes with
    const std::string lacks = parts.donor.empty() ? " (donor in [parts]: a disc car that has it)" : "";
    std::vector<PartPick> named; // a kind of part once
    for (const PartPick& p : parts.stock) {
        if (const auto it = std::find_if(named.begin(), named.end(), [&](const PartPick& n) { return n.type == p.type; }); it != named.end()) {
            if (it->category != p.category) warnings.push_back("[parts] stock: " + p.item + " and " + it->item + " are one kind of part; the first is fitted");
            continue;
        }
        named.push_back(p);
        const bool standard = p.category == PartPick::kStandard, air = (p.type == 13 || p.type == 14 || p.type == 28) && !standard;
        if (p.type == kStiffnessPart) {
            extra.stiffness = p.category == 1;
            continue;
        }
        // The standard part: its row, or none where a car can do without (the removable kinds, the work done on an engine or a
        // body, a turbo).
        const int t = p.type, last = t == 25 ? 26 : t, category = standard ? 0 : p.category;
        const bool may_lack = standard && (t == 8 || (t >= 13 && t <= 20) || t == 22 || t == 23 || t == 27 || t == 28);
        if (!may_lack && (find(t, category) == kNone || find(last, category) == kNone)) {
            warnings.push_back("[parts] stock: the donor has no " + p.item + (t == 25 ? "" : lacks));
            continue;
        }
        // A tuned engine, a turbo kit and a supercharger: all the file names (the engine takes each one's factors), none of the
        // donor's others. The shop's page fits one at a time.
        if (air)
            for (int other : {13, 14, 28})
                if (std::none_of(parts.stock.begin(), parts.stock.end(), [&](const PartPick& n) { return n.type == other; })) set_stock(other, find(other, 0));
        if (changed && stock(t) != find(t, category)) changed->push_back(p);
        for (int k = t; k <= last; ++k) set_stock(k, find(k, category));
    }

    // ---- what the tune shop sells
    if (parts.shop_given)
        for (const PartPick& p : parts.shop)
            if (p.type != kStiffnessPart && std::none_of(fits.begin(), fits.end(), [&](const FitEntry& e) { return p.names(e.type(), e.category()); }))
                warnings.push_back("[parts] shop: the donor has no " + p.item + (p.type == 25 ? "" : lacks));
    extra.stiffness_sold = parts.sells(kStiffnessPart, 1);
    int lightened = 0;
    for (const FitEntry& e : fits)
        if (e.type() == 8 && e.code == stock(8)) lightened = e.category();
    std::vector<FitEntry> kept;
    for (FitEntry e : fits) {
        const int t = e.type(), c = e.category();
        const bool tire = t == 25 || t == 26;
        const bool own = e.code == stock(t) || (c == 0 && !tire); // (the standard parts: fitted again for nothing)
        if (t == 8 && c < lightened) continue;                    // (a stage before the one it comes with)
        if (!own && !parts.sells(t, c)) {
            if (!tire || c < 11) continue;
            e.rest[1] = FitEntry::kNotSold; // (a dirt or snow course's: a race there fits them)
        }
        kept.push_back(e);
    }
    fits = std::move(kept);
    return extra;
}

} // namespace gt4r::db
