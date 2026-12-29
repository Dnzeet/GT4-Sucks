#include "gt4r/audio/mod_car_sound.h"

#include "gt4r/audio/car_sound.h"
#include "gt4r/formats/db/mod_cars.h"

#include "audio/music_file.h"
#include "base/file.h"
#include "base/log.h"
#include "formats/ps_adpcm.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <vector>

namespace gt4r::audio {

namespace {

constexpr u32 kToneRate = 44100; // a tone's samples at its center key
constexpr size_t kFrame = gt3r::PsAdpcmDecoder::kFrameSamples;

u8 loop_flags(size_t f, size_t n) { return f == n - 1 ? 0x03 : f == 1 ? 0x04 : 0; } // (frame 0: the lead-in)
u8 once_flags(size_t f, size_t n) { return f == n - 1 ? 0x01 : 0; }

} // namespace

ModCarSoundFiles mod_car_sound_files(const db::ModCarDef& d, int muffler) {
    ModCarSoundFiles f;
    f.engine = d.file_path(d.sounds.engine);
    f.exhaust = d.file_path(d.sounds.exhaust);
    if (muffler >= 1 && muffler <= 3)
        if (const std::string& by = d.sounds.exhaust_by[size_t(muffler - 1)]; !by.empty()) f.exhaust = d.file_path(by);
    f.turbo = d.file_path(d.sounds.turbo);
    f.blow_off = d.file_path(d.sounds.blow_off);
    f.gear_whine = d.file_path(d.sounds.gear_whine);
    for (size_t i = 0; i < 2; ++i) f.backfire[i] = d.file_path(d.sounds.backfire[i].empty() ? d.sounds.backfire[1 - i] : d.sounds.backfire[i]);
    return f;
}

std::shared_ptr<const sound::InstBank> effect_from_recording(std::shared_ptr<const Bytes> file, const std::string& name, bool loop) {
    const gt3r::MusicFileType type = gt3r::music_file_type(name);
    if (type == gt3r::MusicFileType::None) throw FormatError("not a .wav, .flac, .ogg or .mp3 file");
    if (!file || file->size() > kMaxModSoundBytes) throw FormatError("larger than " + std::to_string(kMaxModSoundBytes >> 20) + " MB");
    const std::unique_ptr<gt3r::MusicStream> s = gt3r::open_music_memory(file, type, false);
    if (!s || !s->channels() || s->channels() > 8 || s->sample_rate() < 4000 || s->sample_rate() > 192000) throw FormatError("not a sound this game reads");
    // One channel of it.
    const size_t channels = s->channels(), most = size_t(s->sample_rate()) * kMaxEffectSeconds;
    std::vector<float> in;
    std::vector<s16> block(4096 * channels);
    while (const size_t n = s->read(block.data(), 4096)) {
        if (in.size() + n > most) throw FormatError("longer than " + std::to_string(kMaxEffectSeconds) + " seconds");
        for (size_t i = 0; i < n; ++i) {
            float v = 0;
            for (size_t c = 0; c < channels; ++c) v += float(block[i * channels + c]);
            in.push_back(v / float(channels));
        }
    }
    if (in.size() < 2 * kFrame) throw FormatError("too short");
    // At the tones' rate; a loop as whole frames, its end running on into its start.
    size_t count = std::max<size_t>(size_t(std::llround(double(in.size()) * kToneRate / s->sample_rate())), 2 * kFrame);
    if (loop) count = (count + kFrame / 2) / kFrame * kFrame;
    const double step = double(in.size()) / double(count);
    const size_t lead = loop ? kFrame : 0; // (the loop's last samples first: the decoder comes to its start as it does each time round)
    std::vector<s16> pcm(lead + count);
    const auto at = [&](size_t i) { return i < in.size() ? in[i] : loop ? in[i - in.size()] : 0.0f; };
    for (size_t i = 0; i < count; ++i) {
        const double x = double(i) * step, next = x + step;
        float v = 0;
        if (step <= 1.0) { // between two samples
            const size_t k = size_t(x);
            const float f = float(x - double(k));
            v = at(k) * (1 - f) + at(k + 1) * f;
        } else { // the mean of those it covers (a rate over the tones')
            double sum = 0;
            for (size_t k = size_t(x); double(k) < next; ++k) sum += double(at(k)) * (std::min(next, double(k + 1)) - std::max(x, double(k)));
            v = float(sum / step);
        }
        pcm[lead + i] = s16(std::clamp(std::lround(v), -32768L, 32767L));
    }
    std::copy(pcm.end() - std::ptrdiff_t(lead), pcm.end(), pcm.begin());

    auto bank = std::make_shared<sound::InstBank>();
    bank->adpcm = std::make_shared<const Bytes>(gt3r::ps_adpcm_encode(pcm.data(), pcm.size(), loop ? loop_flags : once_flags));
    for (size_t i = 0; i < bank->velocity_map.size(); ++i) bank->velocity_map[i] = u8(i);
    sound::Tone t; // (as the race's effects of the disc are: gt4race.ins, gt4race2.ins)
    t.key_hi = 0x7F, t.center = 60, t.address = 0;
    t.adsr1 = 0x80FF, t.adsr2 = 0x5FCB;
    t.volume = loop ? 100 : 127;
    t.flags = sound::Tone::kReverb;
    sound::Program p;
    p.volume = 127, p.key_top = 0x7F;
    p.tones.push_back(t);
    bank->programs.emplace_back(std::move(p));
    return bank;
}

std::shared_ptr<const sound::InstBank> effect_from_file(const std::string& path, bool loop) {
    if (path.empty()) return nullptr;
    // A field of one car reads its files once: kept while a car holds them.
    static std::mutex mutex;
    static std::map<std::string, std::weak_ptr<const sound::InstBank>> held;
    const std::string key = (loop ? "loop:" : "once:") + path + ":" + std::to_string(gt3r::host_file_mtime(path).value_or(0));
    std::lock_guard lock(mutex);
    if (const auto it = held.find(key); it != held.end())
        if (auto bank = it->second.lock()) return bank;
    std::erase_if(held, [](const auto& e) { return e.second.expired(); });
    try {
        std::optional<Bytes> data = gt3r::read_host_file(path);
        if (!data) throw FormatError("cannot read it");
        auto bank = effect_from_recording(std::make_shared<const Bytes>(std::move(*data)), path, loop);
        held[key] = bank;
        return bank;
    } catch (const std::exception& e) {
        LOG_WARN("Mod car sound %s: %s; the usual sound is played", path.c_str(), e.what());
        return nullptr;
    }
}

void check_mod_car_sound(const Bytes& file, const std::string& name, bool bank) {
    if (!bank) return void(effect_from_recording(std::make_shared<const Bytes>(file), name, false));
    if (file.size() > kMaxModSoundBytes) throw FormatError("larger than " + std::to_string(kMaxModSoundBytes >> 20) + " MB");
    parse_engine_bank(file);
}

} // namespace gt4r::audio
