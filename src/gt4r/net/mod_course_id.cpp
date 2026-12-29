#include "gt4r/net/mod_course_id.h"

#include "gt4r/formats/db/specdb.h"

#include "base/log.h"
#include "base/sha256.h"
#include "net/protocol.h"

#include <cmath>

namespace gt4r::net {

std::string mod_course_digest(db::SpecDb& db, const std::function<std::optional<Bytes>(const std::string& path)>& read, const std::string& label) {
    const db::SpecDb::ModCourse* c = db.mod_course(label);
    if (!c) return {};
    try {
        const std::optional<Bytes> course = read("crs/" + label);
        if (!course || course->empty()) return {};
        const Bytes drivers = read("crs/" + label + ".ad").value_or(Bytes{}); // (a course without one reads as an empty one)
        const db::Table* rows = db.table("COURSE");
        const ByteSpan row = rows ? rows->row(c->id) : ByteSpan{};
        gt3r::net::Writer head; // (each part's size before it: no two courses give the same bytes)
        head.str("gt4r course 1");
        head.u32_(u32(course->size())), head.u32_(u32(drivers.size())), head.u32_(u32(row.size()));
        head.u32_(u32(std::lround(c->weather.rain * 1000))), head.u8_(c->weather.lightning ? 1 : 0), head.u32_(u32(std::lround(c->weather.darkness * 1000)));
        gt3r::Sha256 h;
        h.update(head.data), h.update(*course), h.update(drivers), h.update(row);
        static const char hex[] = "0123456789abcdef";
        std::string out;
        for (const u8 b : h.finish()) out += hex[b >> 4], out += hex[b & 15];
        return out;
    } catch (const std::exception& e) {
        LOG_WARN("Online: mod course %s: %s", label.c_str(), e.what());
        return {};
    }
}

} // namespace gt4r::net
