#pragma once

// The tune shop's parts by the names a mod's files give them ("muf_racing", "tbk_2", "tir_s2"): a mod car's [parts] section
// (docs/MODDING.md "The parts a car comes with and can buy") and the events' tunes name them alike.
//
// A part's code is its type (its table: car_parts.h PartTable) << 32 | its row, and its category is its place among the parts
// of its type in the tune shop's order (0 the standard part, or none). The parts that fit a car are its CARS/<code> file:
// u64 count, then {u64 code, u8 category, 7 bytes, all 0 on the discs} each, sorted by type.

#include "gt4r/base/types.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gt4r::db {

constexpr int kStiffnessPart = 31; // the body's stiffness work: no row, a flag of the car (sim::Equipment::GripAdd)

struct PartItem {
    const char* item;
    int type, category;
    bool tunes; // an event's tune can name it
};
std::span<const PartItem> part_items();
const PartItem* part_item(std::string_view item);
// The name of a part ("muf_racing"; the tires' this game's grades, "tir_s2"; "muf_stock" for a standard part without one).
std::string part_item_name(int type, int category);

// The parts an entry of a [parts] list stands for.
struct PartPick {
    static constexpr int kAny = -1, kStandard = -2;
    int type = 0;                 // 25: the front and the rear tires (26)
    int category = 0;             // kAny: every part of the type ("muf_*"); kStandard: the standard part, or none ("muf_stock")
    std::string item;             // as written
    bool names(int t, int c) const { return (t == 26 ? 25 : t) == type && (category == kAny || category == c); }
};
std::optional<PartPick> parse_part_pick(std::string_view item);
// The same for a list: also the numbered parts of one name ("tir_s*": tir_s1, tir_s2 and tir_s3, not tir_snow). Empty: no such part.
std::vector<PartPick> parse_part_picks(std::string_view item);

// A mod car file's [parts] section; without one (`given` false) the car has its donor's parts.
struct ModCarParts {
    bool given = false;
    std::vector<PartPick> stock;    // the parts it comes with, a type each; the others stay the donor's
    bool shop_given = false;        // `shop` names what the tune shop sells ...
    bool shop_all = false;          // ... and what fits the donor too ("all")
    std::vector<PartPick> shop, not_sold;
    std::string donor;              // a disc car whose parts are taken where the car's donor has none
    std::vector<std::pair<PartPick, u32>> prices;
    bool sells(int type, int category) const;
};

// Where a part's row keeps its price: the offset and its bytes (2 or 4); none for a type without one of its own.
std::optional<std::pair<size_t, int>> part_price_at(int type);

// An entry of a CARS file.
struct FitEntry {
    u64 code = 0;
    u8 rest[8] = {}; // 0 the category; 1 ours: kNotSold
    static constexpr u8 kNotSold = 1; // the races fit it (a course's dirt or snow tires), the tune shop does not sell it
    int type() const { return int(code >> 32); }
    int category() const { return rest[0]; }
};
std::vector<FitEntry> read_fits(ByteSpan car_file);
Bytes write_fits(const std::vector<FitEntry>& fits);

// What a car comes with that its parts as sold (DEFAULT_PARTS: the types 1 .. 26) have no place for.
struct ModCarExtraParts {
    static constexpr u64 kNone = ~u64(0);
    u64 nos = kNone, supercharger = kNone; // the parts' codes
    bool stiffness = false;                // the stiffness work done
    bool stiffness_sold = true;            // the tune shop does it
    bool plain() const { return nos == kNone && supercharger == kNone && !stiffness && stiffness_sold; }
};

// The parts `parts` names that `fits` lacks, taken from another car's (`theirs`); then `fits` in the order of its types, which
// its readers count on. What is wrong goes to `warnings`.
void borrow_fits(const ModCarParts& parts, const std::vector<FitEntry>& theirs, std::vector<FitEntry>& fits, std::vector<std::string>& warnings);
// `parts` put on a car: its parts as sold (`sets`: DEFAULT_PARTS rows, {row, table} of the types 1 .. 26, the first the car's
// own), the parts that fit it, and what is returned. `changed`: the entries of `stock` that took another part's place.
ModCarExtraParts fit_parts(const ModCarParts& parts, std::vector<FitEntry>& fits, const std::vector<Bytes*>& sets, std::vector<std::string>& warnings,
                           std::vector<PartPick>* changed = nullptr);

} // namespace gt4r::db
