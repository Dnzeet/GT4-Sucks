// The lobby's part for mod courses (docs/specs/net.md "Mod courses"): the host's course told apart and packed, and a guest's copy
// of it installed as a mod of its own, mods/dl-<hash>/, once checked (net/mod_course_package.h).

#include "gt4r/app/online.h"
#include "gt4r/net/mod_course_package.h"

#include "base/log.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace gt4r {

namespace {

bool downloaded(const std::string& mod) { return mod.rfind("dl-", 0) == 0; }

} // namespace

void online_mod_courses(App& app, net::Lobby& l) {
    if (l.on_course) return; // (set once: they read the database each time, which a course installed replaces)
    App* a = &app;
    l.identify_course = [a](const std::string& label, bool to_send) { return online_course_id(*a, label, to_send); };
    // One this machine lacks, or an earlier copy of it from a lobby. The player's own other version stays: the lobby says so.
    l.wants_course = [a](const std::string& label) {
        db::SpecDb* sdb = a->db();
        if (!sdb || !a->vfs()) return false;
        if (const db::SpecDb::ModCourse* own = sdb->mod_course(label)) return downloaded(own->mod);
        return !a->vfs()->exists("crs/" + label);
    };
    l.on_course = [a](const std::string& hash, Bytes blob, const net::Member& host, const std::string& from) -> std::string {
        db::SpecDb* sdb = a->db();
        gt3r::Vfs* vfs = a->vfs();
        if (!sdb || !vfs) return "no course database";
        std::string why;
        const std::optional<net::CoursePackage> p = net::parse_course_package(blob, &why);
        if (!p || !net::validate_course_package(*p, *sdb, [vfs](const std::string& path) { return vfs->read(path); }, host.course, &why)) {
            LOG_WARN("Online: %s's course %s refused: %s", from.c_str(), host.course.c_str(), why.c_str());
            return "its files were refused: " + why;
        }
        const std::optional<std::string> dir = net::install_course_package(*p, hash, a->mods_dir(), host.course_name, from, &why);
        if (!dir) return "its files were not written: " + why;
        LOG_INFO("Online: %s's course %s installed in %s", from.c_str(), host.course.c_str(), dir->c_str());
        a->rescan_mods();
        // An earlier copy from a lobby goes off, this one on (it may have gone off for another).
        const std::string id = "dl-" + hash.substr(0, 12);
        std::vector<std::pair<std::string, bool>> change;
        for (const gt3r::ModInfo& m : a->vfs()->mods()) {
            if (m.id == id) {
                if (!m.enabled) change.emplace_back(m.id, true);
            } else if (downloaded(m.id) && m.enabled &&
                       std::any_of(m.courses.begin(), m.courses.end(), [&](const std::string& f) { return f.ends_with("/" + host.course + ".ini"); }))
                change.emplace_back(m.id, false);
        }
        for (const auto& [mod, on] : change) a->set_mod_enabled(mod, on);
        online_setup(*a); // (the builder of the database read again)
        return online_course_id(*a, host.course).digest == host.course_digest ? std::string() : "it is not the host's course on this disc";
    };
}

} // namespace gt4r
