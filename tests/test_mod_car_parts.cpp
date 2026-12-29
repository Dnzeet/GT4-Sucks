// A mod car's [parts] and [sounds] sections (formats/db/mod_car_parts.*, audio/mod_car_sound.*) without a disc: what the file
// says, what is wrong in it, and the parts and recordings made of it.

#include "test_framework.h"

#include "gt4r/audio/car_sound.h"
#include "gt4r/audio/mod_car_sound.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/sim/car_spec.h"

#include "formats/ps_adpcm.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace gt4r;

namespace {

const std::string kBase = "[car]\nlabel = ok\nname = x\ndonor = y\n";

struct Read {
    db::ModCarDef def;
    std::vector<std::string> warnings;
    bool warned(const std::string& what) const {
        return std::any_of(warnings.begin(), warnings.end(), [&](const std::string& w) { return w.find(what) != std::string::npos; });
    }
};
Read read(const std::string& text) {
    Read r;
    std::string error;
    const auto d = db::parse_mod_car(kBase + text, &error, &r.warnings);
    CHECK(d);
    if (d) r.def = *d;
    return r;
}

db::FitEntry fit(int type, int category) {
    db::FitEntry e;
    e.code = u64(type) << 32 | u32(type * 100 + category), e.rest[0] = u8(category);
    return e;
}
// A road car's: the standard parts it needs, some of the shop's, the tires.
std::vector<db::FitEntry> road_car() {
    std::vector<db::FitEntry> f;
    for (int c : {0, 1}) f.push_back(fit(1, c));
    for (int c : {0, 1, 2, 3}) f.push_back(fit(3, c));
    for (int c : {1, 2, 3}) f.push_back(fit(8, c));
    for (int c : {0, 1, 2, 3}) f.push_back(fit(11, c));
    for (int c : {1, 2}) f.push_back(fit(13, c));
    for (int c : {1, 2}) f.push_back(fit(14, c));
    for (int c : {1, 2, 3}) f.push_back(fit(20, c));
    for (int t : {25, 26})
        for (int c = 0; c <= 12; ++c) f.push_back(fit(t, c));
    f.push_back(fit(27, 1));
    return f;
}
Bytes road_set() {
    Bytes b(26 * 8, 0xFF);
    for (int t : {1, 3, 11, 25, 26}) {
        const u64 code = t >= 25 ? fit(t, 1).code : fit(t, 0).code;
        const u32 v[2] = {u32(code), u32(t)};
        std::memcpy(b.data() + 8 * size_t(t - 1), v, 8);
    }
    return b;
}
u64 stock(const Bytes& b, int type) {
    u32 v[2];
    std::memcpy(v, b.data() + 8 * size_t(type - 1), 8);
    return v[0] == 0xFFFFFFFFu ? 0 : u64(v[1]) << 32 | v[0];
}
struct Built {
    std::vector<db::FitEntry> fits = road_car();
    Bytes set = road_set();
    db::ModCarExtraParts extra;
    std::vector<std::string> warnings;
    std::vector<db::PartPick> changed;
    explicit Built(const std::string& text, const std::vector<db::FitEntry>& theirs = {}) {
        const db::ModCarParts p = read(text).def.parts;
        db::borrow_fits(p, theirs, fits, warnings);
        extra = db::fit_parts(p, fits, {&set}, warnings, &changed);
    }
    const db::FitEntry* has(int type, int category) const {
        for (const db::FitEntry& e : fits)
            if (e.type() == type && e.category() == category) return &e;
        return nullptr;
    }
    int count(int type) const { return int(std::count_if(fits.begin(), fits.end(), [&](const db::FitEntry& e) { return e.type() == type; })); }
};

// A mono 16-bit WAV of a sine.
Bytes sine_wav(int rate, int frames, double hz) {
    Bytes b;
    auto put = [&](u32 v, int n) { for (int i = 0; i < n; ++i) b.push_back(u8(v >> (8 * i))); };
    auto tag = [&](const char* t) { b.insert(b.end(), t, t + 4); };
    tag("RIFF"), put(u32(36 + 2 * frames), 4), tag("WAVE"), tag("fmt "), put(16, 4), put(1, 2), put(1, 2);
    put(u32(rate), 4), put(u32(rate * 2), 4), put(2, 2), put(16, 2), tag("data"), put(u32(2 * frames), 4);
    for (int i = 0; i < frames; ++i) put(u32(s16(12000 * std::sin(2 * 3.14159265358979 * hz * i / rate))), 2);
    return b;
}

} // namespace

TEST(mod_car_parts_file) {
    // Without the section: the donor's parts, everything sold.
    CHECK(!read("").def.parts.given && !read("").def.sounds.any());
    CHECK(read("").def.parts.sells(20, 3) && read("").def.parts.sells(31, 1));

    const Read r = read("[parts]\nstock = muf_racing, tir_s2, sus_stock\nshop = tbk_*, NOS_on\nnot_sold = tbk_4\ndonor = supra\n"
                        "[parts.prices]\ntbk_2 = 12500   ; credits\ntbk_3 = 250000\n");
    const db::ModCarParts& p = r.def.parts;
    CHECK(r.warnings.empty());
    CHECK(p.given && p.stock.size() == 3 && p.stock[0].type == 20 && p.stock[0].category == 3 && p.stock[2].category == db::PartPick::kStandard);
    CHECK(p.sells(14, 1) && !p.sells(14, 4) && p.sells(27, 1) && !p.sells(20, 1) && !p.sells(31, 1));
    CHECK(p.donor == "supra" && p.prices.size() == 2 && p.prices[1].second == 250000);
    CHECK(!read("[parts]\nshop = none\n").def.parts.sells(1, 1));
    CHECK(read("[parts]\nshop = all, tbk_5\nnot_sold = nos_on\n").def.parts.sells(1, 1));

    // The numbered parts of one name.
    const Read s = read("[parts]\nshop = tir_s*, tir_r*\nnot_sold = tir_r5\n");
    CHECK(s.warnings.empty() && s.def.parts.shop.size() == 8 && s.def.parts.sells(25, 3) && s.def.parts.sells(25, 6) && !s.def.parts.sells(25, 10));
    CHECK(!s.def.parts.sells(25, 0) && !s.def.parts.sells(25, 11) && !s.def.parts.sells(25, 12));
    CHECK(read("[parts]\nshop = tir_z*, muf_*\n").warned("tir_z*"));
    CHECK(read("[parts]\nstock = tir_s*\n").warned("no single part"));

    // What is wrong is told and passed over.
    CHECK(read("[parts]\nstock = muf_loud, muf_sports\n").warned("muf_loud"));
    CHECK(read("[parts]\nstock = muf_loud, muf_sports\n").def.parts.stock.size() == 1);
    const Read bad = read("[parts]\nshop = turbo, wings\n");
    CHECK(bad.warned("names no part") && !bad.def.parts.shop_given && bad.def.parts.sells(1, 1));
    CHECK(read("[parts]\nstock = tbk_*\n").warned("no single part"));
    CHECK(read("[parts]\nshop = bkt_racing, muf_stock\n").warned("only stock"));
    CHECK(read("[parts]\ncolour = red\n").warned("unknown key"));
    CHECK(read("[parts.prices]\nmuf_racing = 70000\n").def.parts.prices[0].second == 65535);
    CHECK(read("[parts.prices]\nmuf_racing = 70000\n").warned("0 to 65535"));
    CHECK(read("[parts.prices]\nrig_on = 5\nmuf_stock = 5\nmuf_racing = cheap\n").def.parts.prices.empty());
}

TEST(mod_car_parts_fitted) {
    { // nothing named: nothing changed
        const Built b("[parts]\n");
        CHECK(b.warnings.empty() && b.fits.size() == road_car().size() && b.set == road_set() && b.extra.plain());
    }
    { // what it comes with
        const Built b("[parts]\nstock = muf_racing, tbk_2, tir_s2, nos_on, rig_on, wtr_2\n");
        CHECK(b.warnings.empty());
        CHECK(stock(b.set, 20) == fit(20, 3).code && stock(b.set, 14) == fit(14, 2).code && stock(b.set, 8) == fit(8, 2).code);
        CHECK(stock(b.set, 25) == fit(25, 4).code && stock(b.set, 26) == fit(26, 4).code);
        CHECK(stock(b.set, 1) == fit(1, 0).code && stock(b.set, 13) == 0);
        CHECK(b.extra.nos == fit(27, 1).code && b.extra.stiffness);
        CHECK(!b.has(8, 1) && b.has(8, 2) && b.has(8, 3)); // (the stage before is done)
        CHECK(b.changed.size() == 5);                      // (the stiffness work is no part)
    }
    { // what the shop sells: the standard parts stay, the surfaces' tires are left to the races
        const Built b("[parts]\nstock = sus_racing\nshop = muf_*, tir_n2\n");
        CHECK(b.warnings.empty());
        CHECK(b.count(20) == 3 && b.count(14) == 0 && b.count(1) == 1 && b.has(1, 0));
        CHECK(b.has(3, 0) && b.has(3, 3) && !b.has(3, 1));
        CHECK(b.has(25, 1) && !b.has(25, 0) && b.has(25, 1)->rest[1] == 0);
        CHECK(b.has(25, 11) && b.has(25, 11)->rest[1] == db::FitEntry::kNotSold && b.has(26, 12)->rest[1] == db::FitEntry::kNotSold);
        CHECK(!b.extra.stiffness_sold);
        CHECK(std::is_sorted(b.fits.begin(), b.fits.end(), [](const db::FitEntry& x, const db::FitEntry& y) { return x.type() < y.type(); }));
        const std::vector<db::FitEntry> again = db::read_fits(db::write_fits(b.fits));
        CHECK(again.size() == b.fits.size() && again.back().code == b.fits.back().code);
    }
    CHECK(Built("[parts]\nshop = none\n").count(20) == 0);
    CHECK(Built("[parts]\nnot_sold = muf_racing\n").count(20) == 2);
    { // parts of another car
        const std::vector<db::FitEntry> theirs = {fit(14, 1), fit(14, 5), fit(25, 9), fit(28, 1)};
        const Built b("[parts]\nstock = tbk_5\nshop = all, spc_on\ndonor = z\n", theirs);
        CHECK(b.warnings.empty() && stock(b.set, 14) == fit(14, 5).code && b.has(28, 1) && b.count(14) == 3);
        CHECK(!Built("[parts]\nstock = tbk_5\n").warnings.empty());
    }
    { // what does not go together, and what the car has not
        const Built b("[parts]\nstock = muf_racing, muf_sports, brk_x, lsd_stock\nshop = tbk_5\n");
        CHECK(stock(b.set, 20) == fit(20, 3).code);
        CHECK(b.warnings.size() == 3);
    }
    { // a tuned engine, a turbo and a supercharger: together when all are named, else the one named alone
        const std::vector<db::FitEntry> theirs = {fit(28, 1)};
        const Built all("[parts]\nstock = spc_on, nat_1, tbk_2\ndonor = z\n", theirs);
        CHECK(all.warnings.empty() && stock(all.set, 13) == fit(13, 1).code && stock(all.set, 14) == fit(14, 2).code && all.extra.supercharger == fit(28, 1).code);
        const Built one("[parts]\nstock = nat_1\n");
        CHECK(one.warnings.empty() && stock(one.set, 13) == fit(13, 1).code && stock(one.set, 14) == 0 && one.extra.supercharger == db::ModCarExtraParts::kNone);
    }
    for (const db::PartItem& k : db::part_items()) {
        const auto p = db::parse_part_pick(db::part_item_name(k.type, k.category));
        CHECK(p && p->type == k.type && p->category == k.category);
    }
}

TEST(mod_car_sounds_file) {
    const Read r = read("[sounds]\nengine = sounds/engine.engn\nexhaust = sounds/a.engn\nexhaust_3 = sounds/b.engn\nturbo = sounds/t.wav\n"
                        "blow_off = sounds/b.wav\ngear_whine = sounds/t.wav\nhorn = x.wav\n[sound]\nwhine_order = 3\n");
    CHECK(r.warnings.size() == 1 && r.warned("horn"));
    CHECK(r.def.sounds.any() && r.def.sounds.files().size() == 5); // (a file named twice counts once)
    db::ModCarDef d = r.def;
    d.file = "/mods/pack/cars/ok.ini";
    CHECK(audio::mod_car_sound_files(d, 0).exhaust == "/mods/pack/sounds/a.engn");
    CHECK(audio::mod_car_sound_files(d, 2).exhaust == "/mods/pack/sounds/a.engn");
    CHECK(audio::mod_car_sound_files(d, 3).exhaust == "/mods/pack/sounds/b.engn");
    CHECK(audio::mod_car_sound_files(d, 3).turbo == "/mods/pack/sounds/t.wav");
    // The exhaust's pops: one of two by chance, one alone for both.
    CHECK(audio::mod_car_sound_files(d, 0).backfire[0].empty());
    d.sounds.backfire = read("[sounds]\nbackfire = sounds/p.wav\n").def.sounds.backfire;
    CHECK(audio::mod_car_sound_files(d, 0).backfire[0] == "/mods/pack/sounds/p.wav" && audio::mod_car_sound_files(d, 0).backfire[1] == "/mods/pack/sounds/p.wav");
    d.sounds.backfire = read("[sounds]\nbackfire = sounds/p.wav\nbackfire_2 = sounds/q.wav\n").def.sounds.backfire;
    CHECK(audio::mod_car_sound_files(d, 0).backfire[1] == "/mods/pack/sounds/q.wav");
    d.sounds.turbo = "../../other.wav"; // (nothing outside the mod)
    CHECK(audio::mod_car_sound_files(d, 0).turbo.empty());
}

TEST(mod_car_recording) {
    const auto file = std::make_shared<const Bytes>(sine_wav(22050, 11000, 440));
    for (const bool loop : {false, true}) {
        const auto bank = audio::effect_from_recording(file, "turbo.WAV", loop);
        CHECK(bank && bank->program(0) && bank->program(0)->tones.size() == 1);
        if (!bank) continue;
        const Bytes& a = *bank->adpcm;
        const size_t frames = a.size() / 16;
        CHECK(std::abs(int(frames * 28) - 22000) <= 56); // (at 44.1 kHz)
        CHECK(a[16 * (frames - 1) + 1] == (loop ? 0x03 : 0x01) && a[17] == (loop ? 0x04 : 0x00));
        // It sounds: 440 Hz has some 440 rising zero crossings a second.
        gt3r::PsAdpcmDecoder dec;
        std::vector<s16> pcm(frames * 28);
        for (size_t f = 0; f < frames; ++f) dec.decode_frame(a.data() + 16 * f, pcm.data() + 28 * f);
        int rises = 0;
        for (size_t i = 1; i < pcm.size(); ++i) rises += pcm[i - 1] < 0 && pcm[i] >= 0;
        CHECK(std::abs(rises - 220) <= 3);
        CHECK(*std::max_element(pcm.begin(), pcm.end()) > 11000);
    }
    auto refused = [](const Bytes& b, const std::string& name) {
        try {
            audio::effect_from_recording(std::make_shared<const Bytes>(b), name, false);
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    CHECK(refused(*file, "turbo.txt"));
    CHECK(refused(Bytes{'R', 'I', 'F', 'F', 1, 2, 3}, "t.wav"));
    CHECK(refused(sine_wav(8000, 20, 440), "t.wav"));
    CHECK(refused(sine_wav(4000, 4000 * 21, 100), "t.wav"));
    CHECK(audio::effect_from_file("/nowhere/at/all.wav", true) == nullptr);
    bool bad_bank = false;
    try {
        audio::check_mod_car_sound(*file, "engine.engn", true);
    } catch (const std::exception&) {
        bad_bank = true;
    }
    CHECK(bad_bank);
}

// A supercharger's 225% start with a turbo's and an NA tune's: at most the byte's 255, never wrapped to a small one.
TEST(power_parts_start_factor_does_not_wrap) {
    CHECK(sim::scaled_start(100, 225) == 225 && sim::scaled_start(100, 86) == 86);
    CHECK(sim::scaled_start(sim::scaled_start(100, 156), 225) == 255 && sim::scaled_start(255, 104) == 255);
}
