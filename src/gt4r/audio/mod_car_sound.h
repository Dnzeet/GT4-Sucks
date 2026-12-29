#pragma once

// A mod car's own sounds, files of its mod ([sounds] in its car file, docs/MODDING.md "A car's own sounds"): the engine's
// and the exhaust's banks ("ENGN", tools/soundpack.py), and one recording each for the turbo's whistle, the blow-off valve,
// the gears' whine and the exhaust's pops (WAV, FLAC, Ogg Vorbis, MP3), made into a bank of one program the sound driver plays as the disc's.

#include "gt4r/formats/sound/inst_bank.h"

#include <array>
#include <memory>
#include <string>

namespace gt4r::db {
struct ModCarDef;
}

namespace gt4r::audio {

// The host paths a car's sounds are read from in place of its usual ones; empty: the usual one.
struct ModCarSoundFiles {
    std::string engine, exhaust, turbo, blow_off, gear_whine;
    std::array<std::string, 2> backfire; // one of the two at each pop
};
// `muffler`: the kind fitted (CarSoundFiles::muffler: 1 sports, 2 semi-racing, 3 racing), whose exhaust the car may name.
ModCarSoundFiles mod_car_sound_files(const db::ModCarDef& def, int muffler);

// A recording's longest play, seconds, and the largest file of a mod's sound.
constexpr int kMaxEffectSeconds = 20;
constexpr size_t kMaxModSoundBytes = 8u << 20;

// A bank whose program 0 plays `file` (`name`: its extension says how it is read) at its own pitch, over and over when
// `loop`, from the recording's end to its start. Throws FormatError when it is no sound or longer than kMaxEffectSeconds.
std::shared_ptr<const sound::InstBank> effect_from_recording(std::shared_ptr<const Bytes> file, const std::string& name, bool loop);
// The same from a host file, shared by the cars that name it; null (a log line) when it cannot be read.
std::shared_ptr<const sound::InstBank> effect_from_file(const std::string& path, bool loop);

// Whether a car file's sound may be a file's bytes: an "ENGN" bank for `bank`, else a recording. Throws FormatError.
void check_mod_car_sound(const Bytes& file, const std::string& name, bool bank);

} // namespace gt4r::audio
