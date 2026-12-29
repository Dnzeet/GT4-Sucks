// Mod courses beyond the Quick race: on the disc's course pages (menu::add_mod_courses_to_lists), with their own pictures or
// made ones (menu/course_art.h), and in an online lobby, whose players must all have the same one (net/mod_course_id.h).

#include "test_framework.h"

#include "menu_run_flow.h"
#include "net_ports.h"

#include "gt4r/formats/course/course_recipe.h"
#include "gt4r/formats/db/specdb.h"
#include "gt4r/menu/course_art.h"
#include "gt4r/menu/save_editor.h"
#include "gt4r/net/lobby.h"
#include "gt4r/net/mod_course_id.h"
#include "gt4r/net/mod_course_package.h"

#include "base/file.h"
#include "base/sha256.h"
#include "formats/png_writer.h"
#include "vfs/vfs.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <thread>

using namespace gt4r;
using gt3r::net::Session;

namespace {

namespace fs = std::filesystem;

void write(const fs::path& p, ByteSpan data) {
    fs::create_directories(p.parent_path());
    CHECK(gt3r::write_host_file(p.generic_string(), data));
}
void write(const fs::path& p, std::string_view text) { write(p, ByteSpan(reinterpret_cast<const u8*>(text.data()), text.size())); }

gt3r::Tex1::Image plain(u32 w, u32 h, u32 color) {
    gt3r::Tex1::Image out;
    out.width = w, out.height = h, out.rgba.assign(size_t(w) * h, color);
    return out;
}

u32 autumn_size(Disc& d) { return u32(d.volume().read(*d.volume().find("crs/autumn")).size()); }

struct CourseMachine {
    Session session;
    net::Lobby lobby{session};
    std::map<std::string, net::Lobby::CourseId> courses; // the mod courses here
    CourseMachine() {
        session.set_disc({"gt4", "another game"});
        lobby.identify_course = [this](const std::string& label, bool) {
            const auto it = courses.find(label);
            return it == courses.end() ? net::Lobby::CourseId{} : it->second;
        };
    }
};

} // namespace

TEST(mod_course_records) {
    net::Member m;
    m.course = "own_ring", m.course_digest = std::string(62, 'a') + "09", m.course_name = "Own ring", m.course_size = 40u << 20, m.course_package = std::string(64, 'b'), m.lobby_name = "A lobby";
    const std::optional<net::Member> host = net::decode_member(net::encode_member(m, true)), guest = net::decode_member(net::encode_member(m, false));
    CHECK(host && host->course_digest == m.course_digest && host->course_name == "Own ring" && host->course_size == 40u << 20 && host->course_package == m.course_package && host->lobby_name == "A lobby");
    CHECK(guest && guest->course_digest == m.course_digest && guest->course_name.empty()); // (the name is the host's to give)
    m.course_digest = "not a digest";
    const std::optional<net::Member> bad = net::decode_member(net::encode_member(m, true));
    CHECK(bad && bad->course_digest.empty() && bad->lobby_name == "A lobby");
}

// The host's mod course: a guest without it, with another make of it, then with the same one.
TEST(mod_course_lobby_needs_the_same_course) {
    Session::set_advertise_lan(false);
    CourseMachine a, b;
    std::string error;
    CHECK(test::on_free_port([&](u16 port) { return a.session.host(port, "One", "", 0, &error); }));
    a.lobby.begin("One");
    CHECK(b.session.join("127.0.0.1:" + std::to_string(a.session.port()), "Two", "", 0, &error));
    b.lobby.begin("Two");
    const auto pump = [&](const std::function<bool()>& done) {
        for (int t = 0; t < 8000; t += 2) {
            a.lobby.poll(), b.lobby.poll();
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    };
    CHECK(pump([&] { return b.lobby.active() && a.lobby.count() == 2 && b.lobby.count() == 2 && a.lobby.heard(1) && b.lobby.heard(0); }));
    a.courses["own_ring"] = {std::string(64, '1'), "Own ring"};
    a.lobby.change([](net::Member& m) { m.course = "own_ring"; });
    CHECK(pump([&] { return b.lobby.host_member().course == "own_ring"; }));
    // Both sides say who lacks it; the host itself never does.
    CHECK(a.lobby.course_problem(0).empty());
    CHECK(a.lobby.course_problem(1).find("Own ring must be installed") != std::string::npos);
    CHECK(b.lobby.course_problem(b.lobby.my_index()).find("Own ring must be installed") != std::string::npos);
    b.courses["own_ring"] = {std::string(64, '2'), "Own ring"};
    CHECK(pump([&] { return a.lobby.member(1).course_digest == std::string(64, '2'); }));
    CHECK(a.lobby.course_problem(1).find("another version of the mod course Own ring") != std::string::npos);
    b.courses["own_ring"].digest = std::string(64, '1');
    CHECK(pump([&] { return a.lobby.course_problem(1).empty(); }));
    // A race wanted on a course the record does not say yet: the record says it first, and the guest without it holds the start.
    a.courses["new_ring"] = {std::string(64, '4'), "New ring"};
    a.lobby.want_race("new_ring");
    CHECK(a.lobby.mine().course == "new_ring" && a.lobby.mine().course_digest == std::string(64, '4'));
    CHECK(!a.lobby.course_problem(1).empty()); // (at once; its reason follows with the guest's answer)
    CHECK(pump([&] { return a.lobby.course_problem(1).find("New ring must be installed") != std::string::npos; }));
    CHECK(a.session.in_lobby());
    // A course of the disc asks nothing of anyone.
    a.lobby.change([](net::Member& m) { m.course = "tsukuba"; });
    CHECK(pump([&] { return b.lobby.host_member().course == "tsukuba" && b.lobby.host_member().course_digest.empty() && a.lobby.member(1).course_digest.empty(); }));
    CHECK(a.lobby.course_problem(1).empty() && b.lobby.course_problem(b.lobby.my_index()).empty());
}

// A course under 32 MB goes from the host to the guest that lacks it; a larger one is named with its size and never sent.
TEST(mod_course_sent_in_the_lobby) {
    Session::set_advertise_lan(false);
    CourseMachine a, b;
    std::string error;
    CHECK(test::on_free_port([&](u16 port) { return a.session.host(port, "One", "", 0, &error); }));
    a.lobby.begin("One");
    CHECK(b.session.join("127.0.0.1:" + std::to_string(a.session.port()), "Two", "", 0, &error));
    b.lobby.begin("Two");
    const auto pump = [&](const std::function<bool()>& done) {
        for (int t = 0; t < 8000; t += 2) {
            a.lobby.poll(), b.lobby.poll();
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    };
    Bytes data(50000);
    for (size_t i = 0; i < data.size(); ++i) data[i] = u8(i * 31 >> 3);
    int came = 0;
    b.lobby.wants_course = [&](const std::string& label) { return !b.courses.count(label); };
    b.lobby.on_course = [&](const std::string& hash, Bytes blob, const net::Member& host, const std::string& from) -> std::string {
        CHECK(blob == data && hash == gt3r::sha256_hex(data) && host.course == "own_ring" && from == "One");
        ++came;
        b.courses["own_ring"] = {host.course_digest, host.course_name};
        return {};
    };
    CHECK(pump([&] { return a.lobby.heard(1) && b.lobby.heard(0); }));
    a.courses["big_ring"] = {std::string(64, '3'), "Big ring", 45u << 20, "", nullptr};
    a.lobby.change([](net::Member& m) { m.course = "big_ring"; });
    CHECK(pump([&] { return b.lobby.host_member().course == "big_ring"; }));
    CHECK(a.lobby.course_problem(1).find("Big ring (45 MB) must be downloaded beforehand") != std::string::npos);
    CHECK(b.lobby.course_problem(b.lobby.my_index()) == a.lobby.course_problem(1) && came == 0);
    a.courses["own_ring"] = {std::string(64, '1'), "Own ring", 100000, gt3r::sha256_hex(data), std::make_shared<const Bytes>(data)};
    a.lobby.change([](net::Member& m) { m.course = "own_ring"; });
    CHECK(pump([&] { return came == 1 && a.lobby.member(1).course_digest == std::string(64, '1'); }));
    CHECK(a.lobby.course_problem(1).empty() && b.lobby.course_problem(b.lobby.my_index()).empty());
}

TEST(mod_course_package_format) {
    net::CoursePackage p{"own_ring", {{"courses/own_ring.ini", Bytes{'[', ']'}}, {"files/crs/own_ring", Bytes(3000, 7)}}};
    const Bytes blob = net::serialize_course_package(p);
    const std::optional<net::CoursePackage> q = net::parse_course_package(blob);
    CHECK(q && q->label == p.label && q->files == p.files && blob.size() < 1000);
    for (size_t n = 0; n < blob.size(); ++n) CHECK(!net::parse_course_package(ByteSpan(blob.data(), n)));
    for (const char* path : {"../out", "/out", "files/crs/own_ring", "a/b/c/d", ".hidden"}) { // (the third: twice)
        net::CoursePackage bad = p;
        bad.files.emplace_back(path, Bytes{1});
        CHECK(!net::parse_course_package(net::serialize_course_package(bad)));
    }
    net::CoursePackage large = p;
    large.files[1].second.resize(net::kMaxCourseFiles);
    CHECK(!net::parse_course_package(net::serialize_course_package(large)));
}

TEST(course_picture_without_its_black_frame) {
    gt3r::Tex1::Image framed = plain(100, 80, 0xFF000000u);
    for (u32 y = 10; y < 50; ++y)
        for (u32 x = 5; x < 90; ++x) framed.rgba[y * 100 + x] = 0xFF406080u + x;
    const gt3r::Tex1::Image out = menu::without_black_edges(framed);
    CHECK(out.width == 85 && out.height == 40 && out.rgba.size() == 85 * 40 && out.rgba[0] == 0xFF406080u + 5);
    const gt3r::Tex1::Image bright = plain(20, 10, 0xFFFFFFFFu), dark = plain(20, 10, 0xFF000000u);
    CHECK(menu::without_black_edges(bright).width == 20 && menu::without_black_edges(dark).height == 10);
}

TEST(mod_course_picture_paths) {
    const auto logo = menu::course_picture_path("image/piece/crs_logo/own_ring.png");
    CHECK(logo && logo->kind == menu::CoursePicture::Logo && logo->label == "own_ring");
    CHECK(!menu::course_picture_path("image/piece/car_logo/own_ring.png"));
    const gt3r::Tex1::Image wide = plain(1000, 500, 0xFF102030u);
    const gt3r::Tex1::Image middle = menu::picture_middle(wide, 580, 180), small = menu::picture_within(wide, 170, 60);
    CHECK(middle.width > 0 && middle.height > 0 && std::abs(double(middle.width) / middle.height - 580.0 / 180) < 0.05);
    CHECK(small.width <= 170 && small.height <= 60 && small.rgba.size() == size_t(small.width) * small.height && small.rgba[0] == 0xFF102030u);
}

TEST(disc_mod_course_places) {
    bool any = false;
    for (const auto& d : test::discs()) {
        const gt3r::Volume::Entry* autumn = d->volume().find("crs/autumn");
        if (d->info().game != Game::GT4 || !autumn) continue;
        any = true;
        const fs::path mods = fs::temp_directory_path() / "gt4r_test_mod_course_places", mod = mods / "own";
        fs::remove_all(mods);
        write(mod / "mod.ini", "[mod]\nname = Own\n");
        write(mod / "courses/own_ring.ini", "[course]\nname = Own ring\ncategory = circuit\ndescription = A ring of ours.\n[pictures]\nphoto = pictures/ring.png\nlogo = ../ring.png\n");
        write(mod / "courses/r_own_ring.ini", "[course]\nname = Own ring, the other way\n");
        write(mod / "courses/autumn_too.ini", "[course]\nname = Autumn too\nbase = autumn\n");
        for (const char* file : {"files/crs/own_ring", "files/crs/r_own_ring"}) write(mod / file, d->volume().read(*autumn));
        const gt3r::Tex1::Image red = plain(640, 448, 0xFF0000FFu);
        write(mod / "pictures/ring.png", gt3r::encode_png(red.width, red.height, red.rgba));
        gt3r::Vfs vfs(&d->volume());
        vfs.set_course_recipes(course::mod_course_recipes(&d->volume()));
        vfs.scan_mods(mods.generic_string(), nullptr);
        const auto read = [&vfs](const std::string& path) { return vfs.read(path); };

        // Arcade's pages and Gran Turismo mode's halls.
        const auto listed = [](script::Vm& vm, const std::string& list, const std::string& label) {
            const script::Value v = vm.lookup(list);
            const std::vector<script::Value>* items = v.items();
            int n = 0;
            if (items)
                for (const script::Value& e : *items) {
                    const script::Value code = e.items() ? e.items()->front() : vm.attribute(e, "code");
                    n += code.kind == script::Kind::String && code.as_string() == label;
                }
            return n;
        };
        {
            Flow f(*d, "US", {}, true, {}, {}, read);
            f.rt->start_project("arcade");
            script::Vm& vm = f.rt->vm();
            const std::string at = "ArcadeProject::CourseData::";
            CHECK(listed(vm, at + "real_crslist", "own_ring") == 1 && listed(vm, at + "real_crslist", "r_own_ring") == 0);
            CHECK(listed(vm, at + "road_crslist", "autumn_too") + listed(vm, at + "real_crslist", "autumn_too") + listed(vm, at + "city_crslist", "autumn_too") == 1);
            CHECK(listed(vm, at + "all_crslist", "own_ring") == 0);
            CHECK(vm.attribute(vm.lookup(at + "own_ring"), "has_reverse").truthy());
            CHECK(f.clean());
        }
        {
            Flow f(*d, "US", {}, true, {}, {}, read);
            f.rt->start_project("gtmode");
            script::Vm& vm = f.rt->vm();
            const std::string at = "GTmodeProject::EventData::";
            CHECK(listed(vm, at + "RealCircuitList", "own_ring") == 1);
            CHECK(listed(vm, at + "CourseEvents", "own_ring") == 1 && listed(vm, at + "CourseEvents", "r_own_ring") == 1 && listed(vm, at + "CourseEvents", "autumn_too") == 1);
        }

        // The page the Mods page names for each: the one its hall list has it on, its base's without a category.
        {
            menu::RuntimeConfig config;
            config.list = [&vfs](const std::string& dir) { return vfs.list_dir(dir); };
            menu::SaveEditor editor(read, config);
            editor.start(menu::GameState{});
            const auto page = [&](const std::string& label) {
                for (const menu::SaveEditor::Course& c : editor.courses())
                    if (c.label == label) return c.page;
                return std::string("not listed");
            };
            CHECK(page("own_ring") == "World Circuits" && page("r_own_ring") == "World Circuits");
            CHECK(page("autumn_too") == page("autumn") && page("autumn") == "Original Circuits");
        }

        // Valencia on a Spec II disc, whose Gran Turismo mode leaves it out: once in each list, the mods' after it, not in the
        // completion's; with a logo, a photo and a map for its page. Without mods too.
        if (d->volume().find("crs/tt_valencia")) {
            Flow arcade(*d, "US", {}, true), gt(*d, "US", {}, true), modded(*d, "US", {}, true, {}, {}, read);
            arcade.rt->start_project("arcade"), gt.rt->start_project("gtmode"), modded.rt->start_project("gtmode");
            const std::string at = "GTmodeProject::EventData::";
            if (gt.rt->vm().lookup("GTmodeProject::CourseData::tt_valencia").kind != script::Kind::Nil) {
                CHECK(listed(arcade.rt->vm(), "ArcadeProject::CourseData::real_crslist", "tt_valencia") == 1);
                CHECK(listed(arcade.rt->vm(), "ArcadeProject::CourseData::all_crslist", "tt_valencia") == 0);
                for (Flow* f : {&gt, &modded}) {
                    script::Vm& vm = f->rt->vm();
                    CHECK(listed(vm, at + "RealCircuitList", "tt_valencia") == 1 && listed(vm, at + "CourseEvents", "tt_valencia") == 1);
                }
                const script::Value hall = gt.rt->vm().lookup(at + "RealCircuitList");
                CHECK(hall.items() && hall.items()->back().items()->front().as_string() == "tt_valencia");
                db::SpecDb disc_db(read, [&vfs](const std::string& dir) { return vfs.list_dir(dir); }, "american");
                menu::CourseArt pictures(disc_db, read);
                for (const menu::CoursePicture kind : {menu::CoursePicture::Logo, menu::CoursePicture::Wide, menu::CoursePicture::MapLarge})
                    CHECK(pictures.picture(kind, "tt_valencia"));
                CHECK(!pictures.picture(menu::CoursePicture::Mini, "tt_valencia") && !pictures.is_mod_course("tt_valencia"));
            }
        }

        // Pictures: the mod's own, made ones for what it lacks (a path out of the mod is left out), the forward course's.
        db::SpecDb db(read, [&vfs](const std::string& dir) { return vfs.list_dir(dir); }, "american");
        CHECK(db.mod_course("own_ring") && db.mod_course("own_ring")->logo.empty());
        menu::CourseArt art(db, read);
        for (const menu::CoursePicture kind : {menu::CoursePicture::Logo, menu::CoursePicture::Mini, menu::CoursePicture::Map, menu::CoursePicture::MapLarge,
                                               menu::CoursePicture::Card, menu::CoursePicture::Wide, menu::CoursePicture::Photo})
            for (const char* label : {"own_ring", "r_own_ring", "autumn_too"}) {
                const std::shared_ptr<const gt3r::Tex1::Image> p = art.picture(kind, label);
                CHECK(p && p->width > 0 && p->height > 0);
            }
        CHECK((art.picture(menu::CoursePicture::Photo, "own_ring")->rgba[0] & 0xFFFFFF) == 0xFF);
        CHECK((art.picture(menu::CoursePicture::Photo, "r_own_ring")->rgba[0] & 0xFFFFFF) == 0xFF);
        CHECK(!art.picture(menu::CoursePicture::Photo, "autumn"));
        CHECK(art.own_photo("own_ring") && !art.own_photo("autumn_too") && art.movie_of("autumn_too") == "autumn");

        // Its identity online: the same files the same, the pictures and the name no part of it, the drivers' line one.
        const std::string id = net::mod_course_digest(db, read, "own_ring");
        CHECK(id.size() == 64 && net::mod_course_digest(db, read, "own_ring") == id);
        CHECK(net::mod_course_digest(db, read, "autumn").empty() && net::mod_course_digest(db, read, "nowhere").empty());
        const auto other_line = [&](const std::string& path) { return path.ends_with(".ad") ? std::optional<Bytes>(Bytes{1, 2, 3}) : vfs.read(path); };
        CHECK(net::mod_course_digest(db, other_line, "own_ring") != id);

        // Its package: taken as it is, refused when a file is added or the road is damaged, and the same course once installed.
        u32 size = 0;
        std::string why;
        const std::optional<Bytes> blob = net::build_course_package(db, "own_ring", size, &why);
        CHECK(blob && size > autumn_size(*d) && blob->size() < size);
        const std::optional<net::CoursePackage> pack = blob ? net::parse_course_package(*blob, &why) : std::nullopt;
        CHECK(pack && pack->files.size() == 3); // (the INI, the course file, its photo; no drivers' file beside it)
        const fs::path clean = fs::temp_directory_path() / "gt4r_test_mod_course_sent";
        fs::remove_all(clean), fs::create_directories(clean);
        gt3r::Vfs there(&d->volume());
        there.set_course_recipes(course::mod_course_recipes(&d->volume()));
        there.scan_mods(clean.generic_string(), nullptr);
        const auto read_there = [&there](const std::string& path) { return there.read(path); };
        const auto list_there = [&there](const std::string& dir) { return there.list_dir(dir); };
        if (pack) {
            db::SpecDb before(read_there, list_there, "american");
            CHECK(net::validate_course_package(*pack, before, read_there, "own_ring", &why));
            CHECK(!net::validate_course_package(*pack, before, read_there, "other_ring"));
            net::CoursePackage more = *pack, broken = *pack;
            more.files.emplace_back("files/specdb.dbt", Bytes{1});
            CHECK(!net::validate_course_package(more, before, read_there, "own_ring"));
            for (auto& [path, data] : broken.files)
                if (path == "files/crs/own_ring") data.resize(data.size() / 3);
            CHECK(!net::validate_course_package(broken, before, read_there, "own_ring"));
            CHECK(net::install_course_package(*pack, std::string(64, 'e'), clean.generic_string(), "Own ring", "One", &why));
            there.scan_mods(clean.generic_string(), nullptr);
            db::SpecDb after(read_there, list_there, "american");
            CHECK(net::mod_course_digest(after, read_there, "own_ring") == id && after.mod_course("own_ring")->name == "Own ring");
        }
        // A recipe on a course of the disc sends its INI alone.
        const std::optional<Bytes> recipe = net::build_course_package(db, "autumn_too", size, &why);
        CHECK(recipe && recipe->size() < 1000);
        fs::remove_all(clean), fs::remove_all(mods);
    }
    if (!any) SKIP("set GT4R_DISC to a Gran Turismo 4 disc");
}
