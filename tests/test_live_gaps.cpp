#include "gt4r/race/live_gaps.h"
#include "test_framework.h"

#include <cstdlib>
#include <vector>

using gt4r::race::LiveGaps;
#define CHECK_EQ(a, b) CHECK((a) == (b))

static void see(LiveGaps& g, gt4r::s64 now, const std::vector<double>& cars) { g.update(now, cars); }

// A leader at 50 m/s from 30 m, seen 60 times a second: a car's gap is the time since the leader was at its place.
TEST(live_gaps_follow_the_leader) {
    LiveGaps g;
    CHECK_EQ(g.gap(0), -1); // (nothing seen yet)
    for (int i = 0; i <= 600; ++i) see(g, i * 1000 / 60, {30 + 50.0 * i / 60});
    // (now 10 s, the leader at 530 m)
    CHECK_EQ(g.gap(530), 0);
    CHECK(std::abs(g.gap(480) - 1000) <= 20);
    CHECK(std::abs(g.gap(525) - 100) <= 20);
    CHECK(std::abs(g.gap(130) - 8000) <= 20);
    CHECK_EQ(g.gap(-10), -1); // (behind where the leader was first seen: not known)
    // Another run: the clock back at 0, nothing of the last one left.
    see(g, 0, {30});
    CHECK_EQ(g.gap(30), 0);
    CHECK_EQ(g.gap(-10), -1);
}

// Another car takes the lead, and the leader standing still or going back leaves the gaps whole.
TEST(live_gaps_leader_stops) {
    LiveGaps g;
    see(g, 0, {0});
    see(g, 1000, {100});
    see(g, 3000, {100});
    CHECK_EQ(g.gap(100), 0);
    CHECK_EQ(g.gap(50), 2500);
    see(g, 4000, {90});
    CHECK_EQ(g.gap(50), 3500);
    see(g, 5000, {200});
    CHECK(g.gap(100) >= 1000);
}

// A car off the road placed most of a lap ahead for a moment: left out, the others' gaps as before.
TEST(live_gaps_leave_out_a_leap) {
    LiveGaps g;
    for (int i = 0; i <= 300; ++i) see(g, i * 1000 / 60, {50.0 * i / 60, i == 120 ? 1900.0 : 50.0 * i / 60 - 50});
    CHECK(std::abs(g.gap(200) - 1000) <= 20);
    CHECK_EQ(g.gap(1900), -1);
}
