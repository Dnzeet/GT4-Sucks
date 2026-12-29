// The mods' courses (db::SpecDb::mod_courses) on the disc's own course pages. Each script project that shows courses keeps its
// own copy of the module CourseData: an entry per course under its label (length, height, has_reverse, can_splitbattle,
// can_arcade) and, for Arcade, the lists of its four pages (real, city, road, dirt). Gran Turismo mode's course halls list
// [label, its reverse course's label or nil] in EventData, and CourseEvents says what each course offers there.
//
// A mod course joins the end of its page and hall, by its `category`, else its base course's, else dirt for a dirt or snow
// course and the original courses' ("road") for any other. A mod course r_<label> beside a mod course <label> is its reverse:
// the pages then ask for the direction, as for the disc's.
//
// CourseData's all_crslist is left as it is: the game's completion and its record pages count its courses.

#include "gt4r/menu/course_art.h"
#include "gt4r/menu/game_internal.h"
#include "gt4r/menu/runtime_internal.h"

#include <algorithm>

namespace gt4r::menu {

using script::Kind;
using script::Module;
using script::Value;

namespace {

using ModCourse = db::SpecDb::ModCourse;

struct Page {
    const char *category, *arcade, *hall; // `category` of a mod course; CourseData's list; EventData's
};
constexpr Page kPages[] = {
    {"circuit", "real_crslist", "RealCircuitList"},
    {"city", "city_crslist", "CityCourseList"},
    {"road", "road_crslist", "RoadTrackList"},
    {"dirt", "dirt_crslist", "DirtAndSnowList"},
};

std::vector<Value>* list_of(const std::shared_ptr<Module>& m, const char* name) {
    const std::shared_ptr<script::Variable> v = m ? m->find(name) : nullptr;
    return v ? v->value.items() : nullptr;
}

std::string code_of(script::Vm& vm, const Value& entry) {
    const std::vector<Value>* pair = entry.items();
    const Value code = pair ? (pair->empty() ? Value{} : pair->front()) : vm.attribute(entry, "code");
    return code.kind == Kind::String ? code.as_string() : std::string();
}

bool lists(script::Vm& vm, const std::vector<Value>* items, const std::string& label) {
    return items && std::any_of(items->begin(), items->end(), [&](const Value& v) { return code_of(vm, v) == label; });
}

const Page& page_of(script::Vm& vm, const ModCourse& c, const std::shared_ptr<Module>& courses, const std::shared_ptr<Module>& events) {
    for (const Page& p : kPages)
        if (c.category == p.category) return p;
    const std::string base = c.base.rfind("r_", 0) == 0 ? c.base.substr(2) : c.base;
    if (!base.empty())
        for (const Page& p : kPages)
            if (lists(vm, list_of(courses, p.arcade), base) || lists(vm, list_of(events, p.hall), base)) return p;
    return c.surface >= 2 ? kPages[3] : kPages[2];
}

// An entry of CourseData, with the attributes of the script's own class. The road's length is read when a page first shows it:
// it takes the course's file, which a recipe has to be built for.
Value course_entry(GameNatives& n, const ModCourse& c, const std::string& key, bool has_reverse) {
    auto o = std::make_shared<Object>("ArcadeCourse");
    Runtime* rt = &n.rt;
    o->set("code", Value::string(key));
    o->property("length", [rt, label = c.label] { return Value::number(course_road(*rt, label).length); });
    if (c.height > 0) o->set("height", Value::number(c.height));
    else o->property("height", [rt, label = c.label] { return Value::number(course_road(*rt, label).height); });
    o->set("has_reverse", Value::integer(has_reverse));
    o->set("can_splitbattle", Value::integer(c.cars >= 2));
    o->set("can_arcade", Value::integer(c.cars >= 2)); // (Arcade's single race needs an opponent)
    return object_value(o);
}

// At most `n` bytes of a name, no letter cut in two, no space at the end.
std::string cut_name(const std::string& s, size_t n) {
    while (n > 0 && n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    std::string out = s.substr(0, n);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Spec II's Valencia (kLeftOutCourse): its scripts know the course and Arcade lists it with the circuits, but Gran Turismo
// mode's hall and its offers have it commented out. Where a list lacks it, it joins the end of the circuits, before the mods'.
// Its offers are those of the authors' own line, which are Suzuka West's: practice, event synthesizer, photo drive.
void add_left_out_courses(GameNatives& n) {
    const std::string label = kLeftOutCourse;
    script::Vm& vm = n.rt.vm();
    for (const char* project : {"ArcadeProject", "GTmodeProject"}) {
        const std::string name = project;
        const std::shared_ptr<Module> courses = vm.lookup(name + "::CourseData").as<Module>();
        const std::shared_ptr<script::Variable> entry = courses ? courses->find(label) : nullptr;
        if (!entry || !n.rt.reader()("crs/" + label)) continue; // (another disc's scripts, or no such course on it)
        if (std::vector<Value>* arcade = list_of(courses, "real_crslist"); arcade && !lists(vm, arcade, label)) arcade->push_back(entry->value);
        const std::shared_ptr<Module> events = vm.lookup(name + "::EventData").as<Module>();
        std::vector<Value>*hall = list_of(events, "RealCircuitList"), *offers = list_of(events, "CourseEvents");
        if (!hall || !offers) continue;
        if (!lists(vm, offers, label)) {
            const auto model = std::find_if(offers->begin(), offers->end(), [&](const Value& v) { return code_of(vm, v) == "suzuka_west"; });
            if (model == offers->end()) continue;
            std::vector<Value> offer = *model->items();
            offer[0] = Value::string(label);
            offers->push_back(Value::array(std::move(offer)));
        }
        if (!lists(vm, hall, label)) hall->push_back(Value::array({Value::string(label), Value{}}));
    }
}

} // namespace

void add_mod_courses_to_lists(GameNatives& n, const std::shared_ptr<Module>&) {
    Database& d = n.db();
    if (!d.db || d.db->prologue()) return;
    script::Vm& vm = n.rt.vm();
    add_left_out_courses(n);
    for (const char* project : {"ArcadeProject", "GTmodeProject", "FreeRunProject"}) {
        const std::string name = project;
        const std::shared_ptr<Module> courses = vm.lookup(name + "::CourseData").as<Module>();
        if (!courses) continue;
        const std::shared_ptr<Module> events = vm.lookup(name + "::EventData").as<Module>();
        std::vector<Value>* offers = list_of(events, "CourseEvents");
        for (const ModCourse& c : d.db->mod_courses()) {
            if (!c.loaded()) continue;
            const bool reverse = c.label.rfind("r_", 0) == 0;
            if (reverse && d.db->mod_course(c.label.substr(2))) continue; // (listed with its forward course)
            const bool has_reverse = !reverse && d.db->mod_course("r_" + c.label);
            // (The scripts look a label "r_..." up without its r_.)
            const std::string key = reverse ? c.label.substr(2) : c.label;
            if (!courses->find(key)) courses->define(key, course_entry(n, c, key, has_reverse));
            const Page& page = page_of(vm, c, courses, events);
            if (std::vector<Value>* arcade = list_of(courses, page.arcade); arcade && !lists(vm, arcade, c.label))
                arcade->push_back(course_entry(n, c, c.label, has_reverse));
            std::vector<Value>* hall = list_of(events, page.hall);
            if (!hall || !offers) continue;
            if (!lists(vm, hall, c.label))
                hall->push_back(Value::array({Value::string(c.label), has_reverse ? Value::string("r_" + c.label) : Value{}}));
            // What a hall's course offers (free run, race event, practice, photo drive) is the same for every course of the halls.
            for (const std::string& label : {c.label, has_reverse ? "r_" + c.label : std::string()}) {
                if (label.empty() || lists(vm, offers, label)) continue;
                const auto model = std::find_if(offers->begin(), offers->end(), [&](const Value& v) { return code_of(vm, v) == "tsukuba"; });
                if (model == offers->end()) break;
                std::vector<Value> offer = *model->items();
                offer[0] = Value::string(label);
                offers->push_back(Value::array(std::move(offer)));
            }
        }
    }
}

void add_mod_course_texts(Runtime& rt, const ModCourse& c, const std::string& name) {
    for (const char* page : {"CourseName", "CourseNameTitle", "CourseNameCaption"}) rt.add_text(page, c.label, name);
    // Under the thumbnails of Arcade's course strip, a card 80 wide.
    constexpr size_t kShort = 16;
    rt.add_text("CourseNameShort", c.label, !c.short_name.empty() ? c.short_name : name.size() > kShort ? cut_name(name, kShort - 2) + "..." : name);
    // Gran Turismo mode's course page asks for its text as one key (translate(ROOT, "CRSINFO|<label>")).
    rt.add_text({}, "CRSINFO|" + c.label, c.description);
}

} // namespace gt4r::menu
