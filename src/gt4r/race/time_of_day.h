#pragma once

// Time of day (ours, not GT4's): a day course drawn at another hour, fixed or moving with the race's clock. The game bakes
// each course's light into its file, so nothing is relit: the picture is graded. The scenery and the sky are multiplied by
// colors that follow the hour, the cars' light by their brightness, the sun fades out below the horizon, and the cars' lamps
// come on after sunset. The courses the game made for the evening or the night keep their own look.
//
// The clock, its colors and the named times are VeganPizza40's, from GT3 Race Edition (https://github.com/VeganPizza40/GT3-Race-Edition,
// src/race/time_of_day.*; MIT License, Copyright (c) 2026 Matthew Pulsipher and the GT3 Revisited contributors).

#include "base/bytes.h"

#include <array>
#include <string>

namespace gt4r::race {

struct TodLook {
    std::array<float, 3> scenery{1, 1, 1}; // the course's scenery, billboards and pylons
    std::array<float, 3> sky{1, 1, 1};     // sky domes and the backdrop
    std::array<float, 3> car{1, 1, 1};     // the cars' light (colour)
    float sun = 1;                         // the sun disc and glare
    float lamps = 0;                       // the cars' lamp glows, 0..1
    float car_brightness() const;          // the luminance of `car`
};

class TimeOfDay {
public:
    // The named start times the menu offers, `index` 0 = the course's own (off).
    static constexpr int kTimes = 9;
    static const char* time_name(int index);   // "Track", "Dawn", ...
    static const char* time_key(int index);    // "track", "dawn", ... (config.ini)
    static float time_hour(int index);         // the hour of a named time (-1: the course's own)
    static int time_index(const std::string& key); // 0 when unknown
    // Time speeds: race seconds to clock seconds (0 = the clock stands still).
    static constexpr int kSpeeds = 7;
    static int speed_value(int index); // 0, 10, 30, 60, 120, 240, 480
    static int speed_index(int value); // nearest
    static std::string speed_name(int index);

    // start_hour < 0: off, unless speed > 0 (then the clock starts at midday).
    void configure(float start_hour, float speed);
    // Turned off for a course with its own time of day (night or dusk).
    void disable() { active_ = false; }
    bool active() const { return active_; }
    bool moving() const { return active_ && speed_ > 0; }
    float start_hour() const { return start_; }
    float speed() const { return speed_; }
    // The hour (0..24) after `race_seconds` of the race clock.
    float hour(double race_seconds) const;
    TodLook look(double race_seconds) const { return at(hour(race_seconds)); }
    // The look at an hour of the day.
    static TodLook at(float hour);
    // The hour from which the cars' lamps are on (TodLook::lamps past the half).
    static bool lamps_on(const TodLook& l) { return l.lamps > 0.5f; }
    // Whether a course (its label and file) can take another time of day: not one with lamps of its own or made for the
    // evening or the night (Env0 +0x10). The game marks La Sarthe for lit cars, but lights it by day.
    static bool course_can(const std::string& course, gt3r::ByteSpan course_file);

    // How a race keeps its time in its options (app/race_world.h WorldSetup::options), and so in its replays.
    static constexpr const char* kHourOption = "gt4r_day_hour";   // the hour it starts at (none: the course's own)
    static constexpr const char* kSpeedOption = "gt4r_day_speed"; // the clock's speed
    // A named time and a time speed (time_name's and speed_name's indices) into those options; nothing for the course's own.
    template <class Options> static void put(Options& options, int time, int speed) {
        if (time == 0 && speed == 0) return;
        options[kHourOption] = time_hour(time);
        options[kSpeedOption] = float(speed_value(speed));
    }

private:
    bool active_ = false;
    float start_ = 12, speed_ = 0;
};

} // namespace gt4r::race
