#include "gt4r/app/rspec_face.h"

#include "gt4r/app/car_picker.h"
#include "gt4r/app/game_area.h"
#include "gt4r/app/sixtieths.h"
#include "gt4r/audio/app_sound.h"
#include "gt4r/menu/game_settings.h"
#include "gt4r/menu/rspec_page.h"
#include "gt4r/save/host_files.h"

#include "base/log.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace gt4r {

using menu::LobbyRow;
using menu::LobbyRows;
using menu::LobbyView;
using Pointer = gt3r::PointerInput::Action;
namespace rspec = menu::rspec;

namespace {

const Disc* failed_disc = nullptr; // the disc whose pages could not be shown (until another is opened)
bool pages_on = false;             // as ready() last found
bool blank_frame = false; // a page was asked for before there was one
std::weak_ptr<RspecFace> the_face;

// The menus' keys (send_menu_keys), but Square a key of its own (a row's other action) and Circle Cancel, as on the app's pages.
void send_keys(menu::Runtime& rt, const MenuInput& m) {
    static const std::pair<PadButton, menu::Key> keys[] = {
        {PadButton::Cross, menu::Key::Accept}, {PadButton::Triangle, menu::Key::Cancel}, {PadButton::Circle, menu::Key::Cancel},
        {PadButton::Start, menu::Key::Start},  {PadButton::Select, menu::Key::Select},   {PadButton::Square, menu::Key::Square},
        {PadButton::L1, menu::Key::L1},        {PadButton::R1, menu::Key::R1},           {PadButton::L2, menu::Key::L2},
        {PadButton::R2, menu::Key::R2},
    };
    send_menu_directions(rt, m, true);
    for (const auto& [button, key] : keys)
        if (m.pressed(button)) rt.key(key);
}

constexpr float kPage = float(Ui::kHeight) / 480.0f; // the app's units a page unit

} // namespace

std::string plain_prompts(std::string text) {
    std::erase_if(text, [](char c) { return c == '{' || c == '}'; });
    return text;
}

// ---- the runtime ----

bool RspecFace::wanted(App& app) {
    const char* e = std::getenv("GT4R_RSPEC_PAGES");
    return !(e && *e == '0') && app.disc() && app.disc()->info().specii && app.vfs() && failed_disc != app.disc();
}

std::shared_ptr<RspecFace> RspecFace::running() { return the_face.lock(); }

std::shared_ptr<RspecFace> RspecFace::open(App& app, const LobbyView& view) {
    if (std::shared_ptr<RspecFace> face = the_face.lock(); face && face->disc_ == app.disc() && face->error_.empty()) return face;
    auto face = std::make_shared<RspecFace>(app, view);
    the_face = face;
    return face;
}

RspecFace::RspecFace(App& app, const LobbyView& view) : disc_(app.disc()) {
    const u64 start = SDL_GetTicks();
    try {
        page_.on_act = [this](const std::string& list, int index, const std::string& verb, int arg) { acts_.push_back({list, index, verb, arg}); };
        page_.show(view);
        // (the disc's files as the app has them now: the mods may change under it. menus_config names no data folder: nothing of the
        // player's is written, their options only read)
        menus_ = std::make_unique<menu::Runtime>(rspec::reader([&app](const std::string& path) { return app.vfs() ? app.vfs()->read(path) : std::nullopt; }),
                                                 menus_config(app, "option"));
        menus_->tap_accepts = true; // (one click opens, as on the app's pages)
        // Only the effects: the menus under this page keep their music.
        menus_->on_sound = [&app](const menu::SoundCall& call) {
            if (call.object != "sound" || call.method != "play" || call.args.empty()) return;
            if (audio::AppSound* sound = app.sound()) sound->menu().play(call.args[0].to_string());
        };
        painter_ = make_menu_painter(app); // (it measures the texts: before the project)
        painter_->course_map = [this](const menu::LiveWidget& face, const SDL_FRect& at, float, float) { picture(face, at); };
        menus_->boot();
        if (const std::optional<std::string> t = host::read_text(app.save_dir() + "gt4r-options.txt")) menus_->game().options_from_text(*t);
        page_.install(*menus_);
        menus_->beside = game_area::menu_side();
        menus_->start_project(rspec::kProject);
        steps(app, 2, false);
    } catch (const std::exception& e) {
        error_ = e.what();
    }
    updated_ = SDL_GetTicks();
    check(app);
    if (error_.empty()) LOG_INFO("R-Spec Menu: the game's pages (%d ms)", int(updated_ - start));
}

void RspecFace::steps(App& app, int count, bool keys) {
    const menu::Runtime::Pad pad = menu_runtime_pad(keys ? app.menu_pad() : gt3r::PadState{});
    for (; count > 0 && !menus_->finished(); --count) menus_->set_pad(pad), menus_->update();
}

void RspecFace::update(App& app, double dt, LobbyView view, bool keys) {
    if (!error_.empty()) return;
    try {
        // (something else was on the screen meanwhile, a race or the game's menus: this page at once, not after the one left here)
        const bool back = SDL_GetTicks() - updated_ > 400;
        updated_ = SDL_GetTicks();
        view.number["cut"] = back;
        page_.show(std::move(view));
        if (back) steps(app, 4, false);
        else if (keys) {
            send_keys(*menus_, app.menu());
            if (!own_pointer(app)) painter_->pointer(app, *menus_);
        }
        time_ += dt;
        steps(app, take_sixtieths(time_), keys);
    } catch (const std::exception& e) {
        error_ = e.what();
    }
    check(app);
}

bool RspecFace::own_pointer(App& app) {
    bool ours = false;
    const auto slide = [this](const Track& t, float x) { acts_.push_back({"rows", t.row, "slide", int(std::clamp((x - t.r.x) / t.r.w, 0.0f, 1.0f) * 1000.0f + 0.5f)}); };
    for (const Pointer& a : app.pointer()) {
        const bool drag = a.kind == Pointer::Kind::Drag || a.kind == Pointer::Kind::DragEnd;
        if (!drag && a.kind != Pointer::Kind::Click) continue;
        if (drag) {
            if (dragging_ < 0)
                for (const Track& t : tracks_)
                    if (gt3r::UiRect{t.r.x - 8, t.r.y, t.r.w + 16, t.r.h}.contains(a.sx, a.sy)) dragging_ = t.row;
            if (dragging_ < 0) continue;
            for (const Track& t : tracks_)
                if (t.row == dragging_) slide(t, a.x);
            ours = true;
            if (a.kind == Pointer::Kind::DragEnd) dragging_ = -1;
            continue;
        }
        for (const Track& t : tracks_)
            if (gt3r::UiRect{t.r.x - 8, t.r.y, t.r.w + 16, t.r.h}.contains(a.x, a.y)) acts_.push_back({"rows", t.row, "at", 0}), slide(t, a.x), ours = true;
        for (const Track& t : hints_)
            if (t.r.contains(a.x, a.y)) acts_.push_back({"hints", t.row, "press", 0}), ours = true;
    }
    return ours;
}

// The places of the page the app draws in or asks about: a slider's bar, a button's sign.
void RspecFace::picture(const menu::LiveWidget& face, const SDL_FRect& at) {
    const gt3r::UiRect r{at.x, at.y, at.w, at.h};
    if (face.name == "track") {
        tracks_.push_back({r, int(face.data.number("row_index"))});
    } else if (face.name.rfind("hint", 0) == 0 && ui_) {
        const int i = std::atoi(face.name.c_str() + 4);
        hints_.push_back({r, i});
        const auto it = page_.view().text.find("sign" + std::to_string(i));
        if (it != page_.view().text.end()) ui_->text(r.x, r.y + (r.h - 8) / 2, it->second, Color{20, 20, 22});
    } else if (face.name == "swatch" && ui_) {
        const int i = int(face.data.number("row_index"));
        const auto it = page_.view().lists.find("rows");
        if (it == page_.view().lists.end() || i < 0 || i >= int(it->second->size())) return;
        const int c = (*it->second)[size_t(i)].color;
        ui_->fill(r.x, r.y, r.w, r.h, Color{40, 40, 44});
        ui_->fill(r.x + 1, r.y + 1, r.w - 2, r.h - 2, Color{u8(c), u8(c >> 8), u8(c >> 16)});
    } else if (face.name == "car" && app_) {
        const auto it = page_.view().text.find("car");
        if (it == page_.view().text.end() || it->second.empty()) return;
        const float h = std::min(r.h, r.w * 0.6f);
        (void)icon_.draw_scaled(*app_, it->second, r.x + r.w - h * 5.0f / 3.0f, r.y, h);
    } else if (paint_ && *paint_ && ui_ && app_) {
        (*paint_)(*app_, *ui_, face.name, r);
    }
}

void RspecFace::render(App& app, Ui& ui) {
    ui.fill(0, 0, ui.width(), Ui::kHeight, {0, 0, 0});
    if (!menus_ || !painter_) return;
    if (menu::Project* project = menus_->project(); project && !project->has_own_image(rspec::kExitPicture) && menus_->current_page())
        if (const gt3r::Tex1::Image* sign = project->image(menus_->current_page()->name, rspec::kSignPicture)) project->add_image(rspec::kExitPicture, rspec::exit_picture(*sign));
    tracks_.clear(), hints_.clear(), ui_ = &ui, app_ = &app;
    painter_->draw(*menus_, (ui.width() - 640 * kPage) / 2, kPage);
    ui_ = nullptr;
    if (const float cover = menus_->fade_cover(); cover > 0) ui.fill(0, 0, ui.width(), float(Ui::kHeight), Color{0, 0, 0, u8(std::clamp(cover, 0.0f, 1.0f) * 255.0f)});
}

// Whether the pages' script says it cannot go on, or stopped at an error.
void RspecFace::check(App& app) {
    if (error_.empty()) error_ = page_.failure();
    if (menus_)
        for (const std::string& line : menus_->log())
            if (error_.empty() && (line.find("script error") != std::string::npos || line.find("stopped:") != std::string::npos)) error_ = line;
    if (error_.empty()) return;
    LOG_WARN("R-Spec Menu: the game's pages cannot be shown (%s): the app's own are", error_.c_str());
    failed_disc = app.disc();
    pages_on = false;
}

// ---- a screen's page ----

bool NativePage::on() { return pages_on; }
bool NativePage::take_blank() { return std::exchange(blank_frame, false); }
bool NativePage::ready(App& app) { return pages_on = RspecFace::wanted(app); }

std::vector<RspecFace::Act> NativePage::update(App& app, double dt, LobbyView view, bool keys) {
    // (a message lies over the line of help: for a while only)
    if (std::string& m = view.text["message"]; m != message_) message_ = m, message_at_ = SDL_GetTicks();
    else if (!m.empty() && SDL_GetTicks() - message_at_ > (view.number["message_bad"] ? 9000u : 5000u)) m.clear();
    if (!face_ || face_ != RspecFace::running() || !face_->error().empty()) face_ = RspecFace::open(app, view);
    face_->update(app, dt, std::move(view), keys);
    return face_->take_acts();
}

void NativePage::render(App& app, Ui& ui) {
    // (a screen just opened, before its first update: the page that is there)
    const std::shared_ptr<RspecFace> face = face_ ? face_ : RspecFace::running();
    if (face) face->render(app, ui, paint_);
    else ui.fill(0, 0, ui.width(), Ui::kHeight, {0, 0, 0}), blank_frame = true;
}

namespace {

// A row as the page has it.
LobbyRow native_row(const PageRow& r) {
    LobbyRow o;
    using Kind = PageRow::Kind;
    o.label = r.label, o.value = r.value, o.detail = r.tag, o.enabled = r.enabled, o.warn = r.bad;
    o.state = r.kind == Kind::Action ? rspec::kAction : r.kind == Kind::Choice ? rspec::kChoice : r.kind == Kind::Slider ? rspec::kSlider : r.kind == Kind::Heading ? rspec::kHeading : rspec::kInfo;
    o.arrows = bool(r.change), o.opens = bool(r.press), o.mark = bool(r.other);
    o.part = int(std::clamp(r.fraction, 0.0f, 1.0f) * 1000.0f + 0.5f);
    if (r.color >= 0) o.color = r.color, o.extra = "swatch";
    if (r.change) o.choices = r.options, o.choice = r.options.empty() ? -1 : int(r.option);
    // The line of help: what is said of it, or all of a text its row may have cut.
    if (!r.help.empty()) o.note = r.help;
    else if (r.kind == Kind::Info) o.note = r.value.empty() ? r.label : r.label.empty() ? r.value : r.label + ": " + r.value;
    else if (r.kind != Kind::Heading && r.value.size() > 34) o.note = r.value;
    // (a prompt in a text is the app's font's: a word here)
    for (std::string* t : {&o.label, &o.value, &o.detail, &o.note}) *t = plain_prompts(std::move(*t));
    for (std::string& t : o.choices) t = plain_prompts(std::move(t));
    return o;
}

} // namespace

NativePage::Did NativePage::update(App& app, double dt, const Look& look, PageRows& page, bool keys) {
    Did did;
    std::vector<PageRow>& rows = page.rows;
    const int count = int(rows.size());
    const auto heading = [&](int i) { return rows[size_t(i)].kind == PageRow::Kind::Heading; };

    // The row with the cursor: on another page the first that takes something, else any that is no heading.
    const std::string key = look.place + "\n" + std::to_string(look.tab);
    const bool another = key != key_;
    if (another) key_ = key, ++page_, left_.clear();
    int& at = page.selected;
    at = std::clamp(at, count ? 0 : -1, count - 1);
    if (at >= 0 && (heading(at) || (another && !rows[size_t(at)].selectable()))) {
        const auto find = [&](auto&& good) {
            for (int i = at; i < count; ++i)
                if (good(i)) return i;
            for (int i = at - 1; i >= 0; --i)
                if (good(i)) return i;
            return -1;
        };
        int to = another ? find([&](int i) { return rows[size_t(i)].selectable(); }) : -1;
        if (to < 0) to = find([&](int i) { return !heading(i); });
        at = to;
    }
    if (another || at != focus_) focus_ = at, ++moved_;

    LobbyView v;
    v.text["page"] = "rows", v.text["place"] = look.place;
    v.text["title"] = look.title, v.text["side"] = look.side, v.text["window"] = look.window, v.text["empty"] = look.empty, v.text["back"] = look.back;
    v.text["message"] = look.message, v.number["message_bad"] = look.bad;
    v.text["typing"] = look.typing, v.text["typed"] = look.typed;
    v.text["work"] = look.work, v.text["work_title"] = look.work_title, v.text["work_hint"] = look.work_hint, v.number["work_part"] = int(std::clamp(look.work_part, 0.0f, 1.0f) * 1000.0f);
    v.number["page_serial"] = page_, v.number["focus_serial"] = moved_, v.number["focus"] = at, v.number["tab"] = look.tab;
    paint_ = look.paint;
    v.text["car"] = look.car, v.number["graph"] = look.graph, v.number["aside"] = !look.aside.shown ? 0 : look.aside.over ? 2 : 1;
    if (look.aside.shown) {
        v.text["aside_name"] = look.aside.name;
        for (size_t i = 0; i < 4; ++i) v.text["aside_line" + std::to_string(i)] = i < look.aside.lines.size() ? look.aside.lines[i] : std::string();
        v.number["bars"] = std::any_of(look.aside.bars.begin(), look.aside.bars.end(), [](float b) { return b >= 0; });
        for (size_t i = 0; i < 4; ++i) v.number["bar" + std::to_string(i)] = int(std::clamp(look.aside.bars[i], 0.0f, 1.0f) * 100.0f + 0.5f);
    }
    LobbyRows tabs, list, hints;
    for (const std::string& name : look.tabs) tabs.emplace_back().label = name;
    list.reserve(rows.size());
    for (const PageRow& r : rows) list.push_back(native_row(r));
    if (at >= 0 && list[size_t(at)].note.empty()) list[size_t(at)].note = plain_prompts(look.help);

    // What the buttons do.
    std::vector<std::string> verbs;
    const auto hint = [&](const std::string& sign, const std::string& what, const char* verb) {
        if (hints.size() >= size_t(rspec::kHints)) return;
        v.text["sign" + std::to_string(hints.size())] = sign;
        LobbyRow& h = hints.emplace_back();
        h.label = what, h.state = int(Ui::text_width(sign) / kPage + 0.5f);
        verbs.push_back(verb);
    };
    if (at >= 0 && rows[size_t(at)].enabled) {
        const PageRow& r = rows[size_t(at)];
        if (r.press && !r.press_hint.empty()) hint("{Cross}", r.press_hint, "press");
        else if (r.change && r.options.size() > 1) hint("{Cross}", "list", "press");
        if (r.change && !app.touch_ui()) hint("{Left/Right}", r.slide ? "adjust" : "change", "");
        if (r.other && !r.other_hint.empty()) hint("{Square}", r.other_hint, "other");
    }
    for (const auto& [sign, what] : look.hints) hint(sign, what, sign.rfind("{Select", 0) == 0 ? "select" : sign == "{Start}" ? "start" : "");
    if (look.tabs.size() > 1 && !app.touch_ui()) hint("{L1} {R1}", "page", "");
    v.list("tabs", std::move(tabs)), v.list("rows", std::move(list)), v.list("hints", std::move(hints));

    for (RspecFace::Act& a : update(app, dt, std::move(v), keys)) {
        // The cursor at once; anything else one a frame, for it may change the rows.
        if (a.list == "rows" && (a.verb == "focus" || a.verb == "at")) {
            if (a.index < 0 || a.index >= count) continue;
            at = a.index;
            if (a.verb == "focus") focus_ = a.index;
        } else {
            if (a.list == "hints") {
                if (a.index < 0 || a.index >= int(verbs.size()) || verbs[size_t(a.index)].empty()) continue;
                a = {"rows", at, verbs[size_t(a.index)], 0};
            }
            if (a.verb == "slide" && !left_.empty() && left_.back().verb == "slide" && left_.back().index == a.index) left_.back() = std::move(a);
            else left_.push_back(std::move(a));
        }
    }
    if (left_.empty()) return did;
    const RspecFace::Act a = std::move(left_.front());
    left_.pop_front();
    if (a.verb == "back") did.back = true;
    else if (a.list == "tabs") did.tab = a.index;
    else if (a.verb == "select") did.select = true;
    else if (a.verb == "start") did.start = true;
    else if (a.list == "rows" && a.index >= 0 && a.index < count && rows[size_t(a.index)].enabled) {
        const PageRow r = rows[size_t(a.index)]; // (a copy: what it does may build the rows anew)
        did.changed = true;
        if (a.verb == "press" && r.press) r.press();
        else if (a.verb == "press" && r.change && !r.slide) r.change(1);
        else if (a.verb == "step" && r.change) r.change(a.arg);
        else if (a.verb == "choose" && r.choose) r.choose(size_t(std::max(a.arg, 0)));
        else if (a.verb == "slide" && r.slide) r.slide(float(a.arg) / 1000.0f);
        else if (a.verb == "other" && r.other) r.other();
        else did.changed = false;
    }
    return did;
}

} // namespace gt4r
