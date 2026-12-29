// The R-Spec Menu's pages (menu/rspec_page.h, projects/rspec): the project's own layout and script run without a disc's pictures (its
// packs empty), what they show from a view and what they tell of the keys. With a disc: docs/PLAYING.md, --screen hub.

#include "test_framework.h"

#include "base/sha256.h"
#include "gt4r/menu/lobby_page.h"
#include "gt4r/menu/rspec_page.h"
#include "gt4r/menu/runtime_internal.h"
#include "gt4r/save/host_files.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace gt4r;
using menu::LobbyPage;
using menu::LobbyRow;
using menu::LobbyRows;
using menu::LobbyView;
namespace rspec = menu::rspec;

namespace {

std::string shown(const std::string& s) { return s; }
std::string shown(size_t n) { return std::to_string(n); }
#define CHECK_EQ(a, b)                                                                                    \
    do {                                                                                                  \
        const auto a_ = (a);                                                                              \
        if (!(a_ == (b))) std::printf("  line %d: \"%s\"\n", __LINE__, shown(a_).c_str());                \
        CHECK(a_ == (b));                                                                                 \
    } while (0)

std::optional<Bytes> empty_packs(const std::string& path) {
    if (path.size() < 4 || path.substr(path.size() - 4) != ".gpb") return std::nullopt;
    Bytes pack(16, 0);
    std::memcpy(pack.data(), "gpb1", 4);
    return pack;
}

LobbyRow row(int kind, std::string label, std::string value = "", std::string note = "") {
    LobbyRow r;
    r.state = kind, r.label = std::move(label), r.value = std::move(value), r.note = std::move(note);
    r.opens = kind == rspec::kAction;
    return r;
}
LobbyRow choice(std::string label, std::vector<std::string> names, int now) {
    LobbyRow r = row(rspec::kChoice, std::move(label), names.at(size_t(now)));
    r.arrows = true, r.choices = std::move(names), r.choice = now;
    return r;
}
LobbyRow slider(std::string label, int part) {
    LobbyRow r = row(rspec::kSlider, std::move(label), std::to_string(part));
    r.arrows = true, r.part = part;
    return r;
}

LobbyView tiles() {
    LobbyView v;
    v.text["page"] = "menu", v.text["place"] = "menu", v.text["title"] = "R-Spec Menu", v.text["exit_tip"] = "Quit.";
    v.number["exit"] = 1, v.number["back"] = 1, v.text["back_tip"] = "Go back.";
    v.list("tiles0", {row(1, "Play", "", "The game."), row(1, "Quick race", "", "One race.")});
    v.list("tiles1", {row(1, "Saved games", "", "Your games.")});
    v.list("tiles2", {row(1, "Settings", "", "The settings."), row(1, "Mods", "", "100% of them.")});
    return v;
}
LobbyView page(const char* place, int serial, LobbyRows rows, int focus = 0, int tab = -1) {
    LobbyView v;
    v.text["page"] = "rows", v.text["place"] = place, v.text["window"] = "A window";
    v.number["page_serial"] = serial, v.number["focus"] = focus, v.number["focus_serial"] = serial;
    if (tab >= 0) v.number["tab"] = tab, v.list("tabs", {row(0, "Display"), row(0, "Audio"), row(0, "Mods")});
    v.list("rows", std::move(rows));
    return v;
}

struct Pages {
    LobbyPage view;
    std::unique_ptr<menu::Runtime> rt;
    std::vector<std::string> acts;
    int at_row = -1;

    explicit Pages(LobbyView first, menu::FileReader files = empty_packs) {
        view.on_act = [this](const std::string& list, int index, const std::string& verb, int arg) {
            if (verb == "focus") at_row = index;
            else acts.push_back(list + "/" + std::to_string(index) + "/" + verb + "/" + std::to_string(arg));
        };
        view.show(std::move(first));
        rt = std::make_unique<menu::Runtime>(rspec::reader(std::move(files)));
        rt->boot();
        view.install(*rt);
        rt->start_project(rspec::kProject);
        run(60);
    }
    void run(int frames) {
        for (int i = 0; i < frames; ++i) rt->update();
    }
    void show(LobbyView v, int frames = 120) { view.show(std::move(v)), run(frames); }
    void key(menu::Key k, int frames = 10) { rt->key(k), run(frames); }
    menu::LiveWidget& at(std::initializer_list<const char*> path) {
        std::shared_ptr<menu::LiveWidget> w = rt->open_pages().at(0);
        for (const char* name : path)
            if (w) w = w->child(name);
        if (!w) throw std::runtime_error("no such widget");
        return *w;
    }
    std::string focus() {
        const auto w = rt->open_pages().at(0)->focus.lock();
        return w ? w->name : std::string();
    }
    std::string tip() { return at({"ToolTip", "tip"}).data.text("value"); }
    std::string last() { return acts.empty() ? std::string() : acts.back(); }
    menu::LiveWidget& rows() { return at({"Rows", "Pane", "Scroll", "List"}); }
    menu::LiveWidget& cell(int i, const char* face) {
        const auto& item = rows().list_items.at(size_t(i));
        if (!item.widget || !item.widget->child(face)) throw std::runtime_error("no such cell");
        return *item.widget->child(face);
    }
    bool clean() {
        for (const std::string& line : rt->log())
            if (line.find("script error") != std::string::npos || line.find("stopped:") != std::string::npos) {
                std::printf("  %s\n", line.c_str());
                return false;
            }
        return view.failure().empty();
    }
};

} // namespace

TEST(rspec_page_menu) {
    Pages p(tiles());
    CHECK(p.clean());
    CHECK(p.at({"Menu"}).visible() && !p.at({"Rows"}).visible());
    CHECK_EQ(p.focus(), std::string("T00"));
    CHECK_EQ(p.tip(), std::string("The game."));
    CHECK(!p.at({"Menu", "Group0", "T02"}).visible());
    p.key(menu::Key::Right);
    CHECK_EQ(p.focus(), std::string("T01"));
    p.key(menu::Key::Accept);
    CHECK_EQ(p.last(), std::string("tiles0/1/press/0"));
    p.key(menu::Key::Down), p.key(menu::Key::Down);
    CHECK_EQ(p.focus().substr(0, 2), std::string("T2"));
    // Another page and back: the focus where it was.
    const std::string was = p.focus();
    p.show(page("settings", 1, {row(1, "One")}));
    CHECK(p.at({"Rows"}).visible() && !p.at({"Menu"}).visible());
    p.show(tiles());
    CHECK_EQ(p.focus(), was);
    CHECK(p.clean());
}

// The two signs at the right: back to the game, out of it; the first alone when there is somewhere to go back to.
TEST(rspec_page_signs) {
    Pages p(tiles());
    CHECK(p.at({"Menu", "Back"}).visible() && p.at({"Menu", "Exit"}).visible());
    for (const menu::Key k : {menu::Key::Down, menu::Key::Right, menu::Key::Down}) // (the last tiles, the signs, the lower one)
        for (int i = 0; i < 4; ++i) p.key(k);
    CHECK_EQ(p.focus(), std::string("Back"));
    CHECK_EQ(p.tip(), std::string("Go back."));
    p.key(menu::Key::Accept);
    CHECK_EQ(p.last(), std::string("/0/return/0"));
    p.key(menu::Key::Up);
    CHECK_EQ(p.focus(), std::string("Exit"));
    CHECK_EQ(p.tip(), std::string("Quit."));
    p.key(menu::Key::Accept);
    CHECK_EQ(p.last(), std::string("/0/exit/0"));
    LobbyView v = tiles();
    v.number["back"] = 0;
    p.show(v);
    CHECK(!p.at({"Menu", "Back"}).visible() && p.at({"Menu", "Exit"}).visible());
    CHECK(p.clean());
}

// The red sign from a green one: its plate red, its man gone, a white cross in the middle, the rest and the alpha kept.
TEST(rspec_page_exit_picture) {
    gt3r::Tex1::Image sign;
    sign.width = 58, sign.height = 40, sign.rgba.assign(58 * 40, 0x20000000u);
    for (int y = 9; y <= 30; ++y)
        for (int x = 9; x <= 48; ++x) sign.rgba[size_t(y * 58 + x)] = x > 20 && x < 37 && y > 11 && y < 28 ? 0xffc8e6c8u : 0xff00a500u;
    const gt3r::Tex1::Image red = rspec::exit_picture(sign);
    const auto at = [&red](int x, int y) { return red.rgba[size_t(y * 58 + x)]; };
    CHECK_EQ(at(11, 20), 0xff0000a5u);
    CHECK_EQ(at(29, 20), 0xffebebebu);
    CHECK_EQ(at(29, 12), 0xff0000a5u); // (above the cross's middle: the man's place)
    CHECK_EQ(at(2, 2), 0x20000000u);
    CHECK_EQ(rspec::exit_picture({}).rgba.size(), size_t(0));
}

TEST(rspec_page_rows) {
    LobbyRows rows{row(rspec::kHeading, "Picture"), choice("VSync", {"Off", "On"}, 0), slider("Gamma", 500), row(rspec::kInfo, "Folder", "/a/b", "All of it"),
                   row(rspec::kHeading, "More"), row(rspec::kAction, "Open", "now")};
    rows[2].mark = true;
    Pages p(page("settings", 1, rows, 1));
    CHECK(p.clean());
    CHECK_EQ(p.focus(), std::string("List"));
    CHECK_EQ(p.cell(1, "value").data.text("text"), std::string("Off"));
    CHECK(p.cell(0, "title").visible() && !p.cell(0, "label").visible());
    CHECK(p.cell(2, "pinch").visible() && !p.cell(2, "button").visible());
    p.key(menu::Key::Up); // (a heading is no row to stand on)
    CHECK(p.at_row == 1);
    p.key(menu::Key::Right);
    CHECK_EQ(p.last(), std::string("rows/1/step/1"));
    // The list of its values, over its button.
    p.key(menu::Key::Accept);
    CHECK(p.at({"Drop"}).visible());
    // The pointer reaches the list of values, and what is beside it.
    bool values = false, beside = false;
    for (const menu::FocusCandidate& c : menu::focus_candidates(*p.rt->open_pages().at(0), false)) {
        values |= c.widget.get() == &p.at({"Drop", "Box", "Scroll", "List"});
        beside |= c.widget.get() == &p.at({"Drop", "Beside"});
    }
    CHECK(values && beside);
    p.key(menu::Key::Left);
    CHECK_EQ(p.last(), std::string("rows/1/step/1"));
    p.key(menu::Key::Down), p.key(menu::Key::Accept);
    CHECK_EQ(p.last(), std::string("rows/1/choose/1"));
    CHECK(!p.at({"Drop"}).visible());
    CHECK_EQ(p.focus(), std::string("List"));
    p.key(menu::Key::Accept), p.key(menu::Key::Cancel);
    CHECK(!p.at({"Drop"}).visible());
    CHECK_EQ(p.last(), std::string("rows/1/choose/1"));
    p.key(menu::Key::Down);
    p.key(menu::Key::Square);
    CHECK_EQ(p.last(), std::string("rows/2/other/0"));
    p.key(menu::Key::Down);
    CHECK_EQ(p.tip(), std::string("All of it"));
    const size_t before = p.acts.size();
    p.key(menu::Key::Accept); // information does nothing
    CHECK_EQ(p.acts.size(), before);
    p.key(menu::Key::Down);
    CHECK(p.at_row == 5);
    p.key(menu::Key::Accept);
    CHECK_EQ(p.last(), std::string("rows/5/press/0"));
    p.key(menu::Key::Cancel);
    CHECK_EQ(p.last(), std::string("/0/back/0"));
    CHECK(p.clean());
}

TEST(rspec_page_tabs_and_long_list) {
    LobbyRows many;
    for (int i = 0; i < 300; ++i) many.push_back(row(i % 50 ? rspec::kAction : rspec::kHeading, "Row " + std::to_string(i), "100%"));
    Pages p(page("settings", 1, many, 1, 0));
    CHECK(p.clean());
    CHECK(p.at({"Rows", "Tabs", "Tab2"}).visible() && !p.at({"Rows", "Tabs", "Tab3"}).visible());
    int made = 0;
    for (const auto& item : p.rows().list_items) made += item.widget != nullptr;
    CHECK(made > 5 && made < 60); // the rows in sight alone
    CHECK_EQ(p.cell(1, "info").data.text("text"), std::string("100%%"));
    p.key(menu::Key::R1);
    CHECK_EQ(p.last(), std::string("tabs/1/press/0"));
    p.show(page("settings", 2, {row(rspec::kAction, "Alone")}, 0, 1), 20); // another tab: at once
    CHECK_EQ(p.rows().list_items.size(), size_t(1));
    p.key(menu::Key::L1), p.key(menu::Key::L1);
    CHECK_EQ(p.last(), std::string("tabs/0/press/0"));
    p.key(menu::Key::Up); // onto the tabs
    CHECK_EQ(p.focus().substr(0, 3), std::string("Tab"));
    p.key(menu::Key::Right);
    CHECK_EQ(p.last(), std::string("tabs/2/press/0"));
    p.show(page("settings", 3, many, 1, 2), 20);
    CHECK_EQ(p.focus(), std::string("Tab2"));
    p.key(menu::Key::Down);
    CHECK_EQ(p.focus(), std::string("List"));
    p.key(menu::Key::R2);
    CHECK(p.at_row == 10);
    // Work and a text being typed take the keys.
    LobbyView busy = page("settings", 3, many, 1, 2);
    busy.text["work"] = "Installing", busy.number["work_part"] = 500;
    p.show(busy, 10);
    CHECK(p.at({"Work"}).visible());
    const size_t before = p.acts.size();
    p.key(menu::Key::Accept), p.key(menu::Key::R1);
    CHECK_EQ(p.acts.size(), before);
    CHECK(p.clean());
}

TEST(rspec_page_without_pictures) {
    Pages p(tiles(), [](const std::string&) { return std::optional<Bytes>(); });
    CHECK(!p.view.failure().empty());
}

// rspec.adc is rspec.ad's (tools/build-menu-projects.sh after a change).
TEST(rspec_page_script_is_compiled) {
    const std::string folder = std::string(GT4R_SOURCE_DIR) + "/src/gt4r/menu/projects/rspec/";
    const auto source = host::read_text(folder + "rspec.ad"), hash = host::read_text(folder + "rspec.sha256");
    CHECK(source && hash);
    std::string hex;
    for (u8 b : gt3r::sha256(ByteSpan(reinterpret_cast<const u8*>(source->data()), source->size()))) hex += "0123456789abcdef"[b >> 4], hex += "0123456789abcdef"[b & 15];
    CHECK(hash->substr(0, 64) == hex); // (else: tools/build-menu-projects.sh)
}

// A car's window beside the rows: their values end before it; a color, a car's icon.
TEST(rspec_page_aside) {
    LobbyView v = page("cars", 1, {row(rspec::kAction, "Alfa Romeo Giulia Sprint", "106hp"), row(rspec::kAction, "Red")});
    v.number["aside"] = 1, v.number["bars"] = 1, v.number["bar0"] = 50, v.number["bar1"] = 0;
    v.text["aside_name"] = "Giulia", v.text["aside_line3"] = "FR", v.text["car"] = "a_car";
    LobbyRows rows = *v.lists["rows"];
    rows[1].color = 0x2010F0, rows[1].extra = "swatch";
    v.list("rows", std::move(rows));
    Pages p(std::move(v));
    CHECK(p.clean());
    CHECK(p.at({"Rows", "Pane", "Aside"}).visible() && p.at({"Rows", "car"}).visible());
    CHECK_EQ(p.at({"Rows", "Pane", "Aside", "name"}).data.text("text"), std::string("Giulia"));
    CHECK_EQ(p.at({"Rows", "Pane", "Aside", "line3"}).data.text("text"), std::string("FR"));
    CHECK(p.at({"Rows", "Pane", "Aside", "part0"}).visible() && !p.at({"Rows", "Pane", "Aside", "part1"}).visible());
    CHECK(p.cell(1, "swatch").visible() && !p.cell(0, "swatch").visible());
    p.show(page("rows", 2, {row(rspec::kInfo, "Rev limit", "7000 rpm")}));
    CHECK(p.clean());
    CHECK(!p.at({"Rows", "Pane", "Aside"}).visible() && !p.at({"Rows", "car"}).visible());
}
