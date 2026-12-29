#pragma once
// An online race as this machine showed it (docs/formats/race_flow.md "Saved replays", "An online race's"): every car's state at
// every step, kept while the race runs. The other players' cars are posed from what their owners send, by when it arrived, so
// running the race again from inputs cannot make them again: the replay shows these states instead.
//
// The states are kept in chunks of kChunkSteps steps, each deflated and read on its own (a seek reads one). In a chunk every
// field of every car is a column of whole numbers (ShownRace: the places' and angles' steps in shown_race.cpp), written as
// differences; the course distance is kept bit for bit, so the race's laps, places and times are counted again exactly.

#include "gt4r/base/types.h"
#include "gt4r/race/simulation.h"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace gt4r::race {

// What the replay needs of a car's step beside its state.
struct ShownExtra {
    u8 pit = 0;     // its pit stop's stage
    u8 alpha = 255; // how solid it is drawn (a ghost's: half)
};

struct ShownStep {
    std::vector<CarState> cars;
    std::vector<ShownExtra> extra;
};

// Something that came from outside the states, at the step it was taken in.
struct ShownEvent {
    enum class Kind : u8 {
        Finish = 1, // the car's finish as its owner timed it: `units` of the race clock, `best_ms` its best lap (-1 none)
        Left = 2,   // the car is out of the race: it left, or its connection was lost
        Lost = 3,   // our own connection was lost
    };
    Kind kind = Kind::Finish;
    u32 step = 0;
    u8 car = 0;
    s64 units = 0, best_ms = -1;
};

// Who drove a car of the race (by the race's entries: 0 ours).
struct ShownRacer {
    std::string player;   // the player's name
    std::string car;      // the car's name as this machine wrote it
    std::string stand_in; // a mod car's donor: the disc car shown where the mod is not installed
    // The results page's row as this player last saw it: its place (1 first), and whether the car left the race.
    u8 place = 0;
    bool finished = false, retired = false;
    int laps_behind = 0;
    s64 total_ms = -1, best_ms = -1;
};

struct ShownRace {
    static constexpr u32 kChunkSteps = 60;
    static constexpr u32 kMaxCars = 32;
    static constexpr u32 kMaxSteps = 60u * 60 * 60 * 24;

    u32 cars = 0, steps = 0;
    bool cut_short = false; // the recording stopped before the race did (its limits)
    std::vector<ShownRacer> racers;
    std::vector<ShownEvent> events; // by step
    std::vector<Bytes> chunks;      // each kChunkSteps steps, the last what is left

    bool empty() const { return steps == 0; }
    size_t bytes() const;
    // A chunk's steps. Throws FormatError.
    std::vector<ShownStep> chunk(size_t i) const;
    // The steps after `n` dropped (whole chunks; the events past the end go too).
    void keep_steps(u32 n);

    Bytes encode() const;
    // Throws FormatError.
    static ShownRace decode(ByteSpan b);

    static Bytes pack(const std::vector<ShownStep>& steps);
};

// Records a race as it is shown. `push` only copies the states; a thread of its own packs them. It never waits for that thread
// and never throws: where it cannot keep up, or the race outgrows its limits, the recording stops there (cut_short).
class ShownRaceRecorder {
public:
    struct Limits {
        size_t waiting_chunks = 16;                // chunks filled and not packed yet (16 s of a race)
        size_t packed_bytes = size_t(96) << 20;    // all packed chunks
    };
    explicit ShownRaceRecorder(size_t cars) : ShownRaceRecorder(cars, Limits{}) {}
    ShownRaceRecorder(size_t cars, Limits limits);
    ~ShownRaceRecorder();
    ShownRaceRecorder(const ShownRaceRecorder&) = delete;
    ShownRaceRecorder& operator=(const ShownRaceRecorder&) = delete;

    void push(std::span<const CarState> cars, std::span<const ShownExtra> extra) noexcept;
    // At the step being shown (the next one pushed is step steps()).
    void event(ShownEvent e) noexcept;
    u32 steps() const { return steps_; }
    bool stopped() const { return stopped_; }
    // The race recorded so far, once everything pushed is packed. The recording ends. Nothing: it kept no step.
    std::shared_ptr<ShownRace> finish() noexcept;

private:
    void hand_over() noexcept;
    void work() noexcept;

    size_t cars_;
    Limits limits_;
    u32 steps_ = 0;
    bool stopped_ = false;
    std::vector<ShownEvent> events_;
    std::unique_ptr<std::vector<ShownStep>> filling_; // its steps all allocated; `filled_` of them used
    size_t filled_ = 0;

    std::mutex mutex_;
    std::condition_variable wake_;
    struct Full {
        std::unique_ptr<std::vector<ShownStep>> steps;
        size_t used = 0;
    };
    std::vector<Full> full_;                                       // to pack, in order
    std::vector<std::unique_ptr<std::vector<ShownStep>>> spare_;   // packed: to fill again
    std::vector<Bytes> packed_;
    size_t packed_bytes_ = 0;
    bool closing_ = false, failed_ = false;
    std::thread worker_;
};

} // namespace gt4r::race
