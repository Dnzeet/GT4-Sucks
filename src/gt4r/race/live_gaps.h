#pragma once

// Ours: how far each car is behind the race's leader, in time, at any moment (the GT7 style race display's leaderboard; the
// program's own gaps are only taken at the lap line and the split points). The leader leaves the time at every 20 m of the race;
// a car's gap is the time since the leader was where the car is now. Only for showing: nothing of the race reads it.

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

#include "gt4r/base/types.h"

namespace gt4r::race {

class LiveGaps {
public:
    // The race's clock (ms) and every car's distance from the start line (m, laps included). A clock that went back: another run.
    // A car further ahead than any could have driven since is left out: off the road its place along the lap may be another
    // part's for a moment.
    void update(s64 now, std::span<const double> cars) {
        if (cars.empty()) return;
        if (now < now_ || times_.empty()) return begin(now, *std::max_element(cars.begin(), cars.end()));
        const double most = at_ + kSlack + kFastest * double(now - now_) / 1000;
        double leader = -1e30, front = -1e30;
        for (const double c : cars) {
            front = std::max(front, c);
            if (c <= most) leader = std::max(leader, c);
        }
        if (leader >= at_ || front <= most) lost_ = now;
        else if (now - lost_ > 5000) return begin(now, front); // (it stays there: the leader's place after all)
        for (double mark = next(); mark <= leader; mark = next())
            times_.push_back(leader > at_ ? now_ + s64(std::llround(double(now - now_) * std::clamp((mark - at_) / (leader - at_), 0.0, 1.0))) : now);
        now_ = now, at_ = std::max(at_, leader);
    }
    // The gap of a car at `along` (ms; -1: not known: behind where the leader was first seen, or left out above).
    s64 gap(double along) const {
        if (times_.empty() || along < double(first_) * kSpan) return -1;
        if (along >= at_) return along > at_ + kSlack ? -1 : 0;
        const double k = along / kSpan - double(first_);
        const size_t i = std::min(size_t(k), times_.size() - 1);
        const double from = double(times_[i]), m0 = (double(first_) + double(i)) * kSpan;
        // (past the last mark: towards where the leader is now)
        const bool last = i + 1 >= times_.size();
        const double to = last ? double(now_) : double(times_[i + 1]), m1 = last ? at_ : m0 + kSpan;
        const double t = m1 > m0 ? from + (to - from) * std::clamp((along - m0) / (m1 - m0), 0.0, 1.0) : from;
        return std::max<s64>(0, now_ - s64(std::llround(t)));
    }

private:
    static constexpr double kSpan = 20, kSlack = 50, kFastest = 200; // (m, m, m/s)
    void begin(s64 now, double leader) {
        first_ = s64(std::floor(leader / kSpan)), now_ = lost_ = now, at_ = leader;
        times_.assign(1, now);
    }
    double next() const { return (double(first_) + double(times_.size())) * kSpan; }
    std::vector<s64> times_; // when the leader passed each mark from first_ on
    s64 first_ = 0, now_ = 0, lost_ = 0;
    double at_ = 0;
};

} // namespace gt4r::race
