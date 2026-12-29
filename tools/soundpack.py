#!/usr/bin/env python3
"""soundpack.py - car sounds for GT4 R-Spec (GT4 SpecII Revisited).

Needs Python 3.9+ and ffmpeg on the PATH. No other packages.

  soundpack.py info    BANK                      what is in an engine/exhaust bank
  soundpack.py unpack  BANK OUTDIR               a bank's loops as WAV files, named by their revs
  soundpack.py build   SRCDIR MODDIR --id N      SRCDIR/engine/*.wav and SRCDIR/exhaust/*.wav -> a mod's sound files
  soundpack.py bank    SRCDIR OUT.engn           one folder of loops -> one bank, for a car's own [sounds]
  soundpack.py preview BANK OUT.wav              the bank swept from idle to its top revs
  soundpack.py fsb     FILE.fsb OUTDIR           sounds out of an Xbox 360 Forza .fsb (FM2-FM4, FH1, FH2)
  soundpack.py effect  IN.ins PROGRAM NEW.wav OUT.ins   replace one shared effect (turbo, blow-off, backfire...)

A loop's file name ends in the revs it was recorded at: engine_03000.wav.
"""
import argparse, array, math, re, shutil, struct, subprocess, sys, wave
from pathlib import Path

FILTERS = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))
UNITY = 48000            # a layer's pitch 0x1000 plays its sample at 48 kHz
VARIANTS = [f"{kind}{n}" for kind in ("normal", "turbo") for n in range(4)]


def die(text):
    sys.exit("error: " + text)


# ---- WAV ----------------------------------------------------------------------------------------

def read_audio(path, rate=None):
    """Any file ffmpeg reads -> (mono samples as floats -1..1, sample rate)."""
    if not shutil.which("ffmpeg"):
        die("ffmpeg is not on the PATH")
    probe = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", "stream=sample_rate",
                            "-of", "csv=p=0", str(path)], capture_output=True, text=True)
    found = re.search(r"\d+", probe.stdout)
    if not found:
        die(f"{path}: no sound in it ({probe.stderr.strip()[:200]})")
    rate = rate or min(int(found[0]), 48000)
    run = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-ac", "1", "-ar", str(rate), "-f", "s16le", "-"],
                         capture_output=True)
    pcm = array.array("h", run.stdout[:len(run.stdout) // 2 * 2])
    if sys.byteorder == "big":
        pcm.byteswap()
    if len(pcm) < 56:
        die(f"{path}: too short, or not read ({run.stderr.decode(errors='replace').strip()[:200]})")
    return [v / 32768 for v in pcm], rate


def write_wav(path, samples, rate):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    pcm = array.array("h", (max(-32768, min(32767, round(v * 32768))) for v in samples))
    if sys.byteorder == "big":
        pcm.byteswap()
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(round(rate))
        w.writeframes(pcm.tobytes())


# ---- PS-ADPCM: 16 bytes a frame of 28 samples ----------------------------------------------------

def encode(samples, loop):
    """Samples (a whole number of 28-sample frames) -> a silent frame, then the sound."""
    pcm = [max(-32768, min(32767, round(v * 32767))) for v in samples]
    frames = len(pcm) // 28
    out = bytearray(16)
    h1 = h2 = 0
    for f in range(frames):
        want = pcm[f * 28:f * 28 + 28]
        best = None
        for number, (f0, f1) in enumerate(FILTERS):
            a, b, peak = h1, h2, 0
            for s in want:                       # the largest step this filter leaves to code
                peak = max(peak, abs(s - ((a * f0 + b * f1 + 32) >> 6)))
                a, b = s, a
            shift = 12
            while shift > 0 and (7 << 12 >> shift) < peak:
                shift -= 1
            for sh in {shift, min(12, shift + 1)}:
                a, b, error, codes, step = h1, h2, 0, [], 4096 >> sh
                for s in want:
                    guess = (a * f0 + b * f1 + 32) >> 6
                    n = max(-8, min(7, math.floor((s - guess) / step + 0.5)))
                    v = max(-32768, min(32767, n * step + guess))
                    error += (v - s) ** 2
                    codes.append(n & 15)
                    a, b = v, a
                if best is None or error < best[0]:
                    best = (error, number << 4 | sh, codes, a, b)
        _, head, codes, h1, h2 = best
        last = f == frames - 1
        flags = (3 if last else 6 if f == 0 else 2) if loop else (1 if last else 0)
        out += bytes([head, flags]) + bytes(codes[i] | codes[i + 1] << 4 for i in range(0, 28, 2))
    return bytes(out)


def decode(data, at):
    """-> (samples, index where the loop starts or None)"""
    out, h1, h2, start = [], 0, 0, 0
    while at + 16 <= len(data):
        shift, (f0, f1), flags = data[at] & 15, FILTERS[min(data[at] >> 4, 4)], data[at + 1]
        shift = 9 if shift > 12 else shift
        if flags & 4:
            start = len(out)
        for i in range(28):
            n = data[at + 2 + i // 2] >> (4 * (i & 1)) & 15
            v = ((n - 16 if n > 7 else n) << 12 >> shift) + ((h1 * f0 + h2 * f1 + 32) >> 6)
            h1, h2 = max(-32768, min(32767, v)), h1
            out.append(h1 / 32768)
        at += 16
        if flags & 1:
            return out, start if flags & 2 else None
    return out, None


def fit_frames(samples, loop):
    """Stretch a loop by under 14 samples (or pad a one-shot) to whole frames of 28."""
    n = len(samples)
    if not loop:
        return samples + [0.0] * (-n % 28), 1.0
    m = max(2, round(n / 28)) * 28
    if m == n:
        return samples, 1.0
    out = []
    for i in range(m):                           # cubic, round the loop's join
        x = i * n / m
        k, t = int(x), x - int(x)
        a, b, c, d = (samples[(k + j) % n] for j in (-1, 0, 1, 2))
        out.append(b + 0.5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a))))
    return out, m / n


def join_ends(samples, count):
    """Crossfade a loop's end into its start, so that a cut recording repeats without a click."""
    count = min(count, len(samples) // 3)
    if count < 1:
        return samples
    body, tail = samples[:-count], samples[-count:]
    for i, t in enumerate(tail):
        x = (i + 0.5) / count * math.pi / 2
        body[i] = body[i] * math.sin(x) + t * math.cos(x)
    return body


# ---- ENGN: an engine's or an exhaust's loops -----------------------------------------------------

def parse_bank(path):
    d = Path(path).read_bytes()
    if d[:4] != b"ENGN":
        die(f"{path}: not an engine bank (no ENGN at its start)")
    size, data, count, table = struct.unpack_from("<4I", d, 0x10)
    layers = []
    for i in range(count):
        rpm, lo, hi, volume, pitch, offset = struct.unpack_from("<HhhhII", d, table + 16 * i)
        layers.append(dict(rpm=rpm, lo=lo, hi=hi, volume=volume, rate=pitch * UNITY / 4096, at=data + offset))
    return d, layers


def rpm_of(path):
    numbers = re.findall(r"\d+", path.stem)
    if not numbers:
        die(f"{path.name}: the file name must end in the revs, like engine_03000.wav")
    return int(numbers[-1])


def build_bank(folder, volume, fade_ms):
    files = {}
    for p in sorted(folder.iterdir()):
        if p.suffix.lower() in (".wav", ".flac", ".aif", ".aiff", ".ogg"):
            rpm = rpm_of(p)
            if not 200 <= rpm <= 32000:
                die(f"{p.name}: {rpm} is not a number of revs (200 to 32000)")
            if rpm in files:
                die(f"{p.name} and {files[rpm].name} are both at {rpm} rpm")
            files[rpm] = p
    if not files:
        die(f"no sound files in {folder}")
    if len(files) > 64:
        die(f"{folder}: at most 64 loops")
    revs = sorted(files)
    loops = {r: read_audio(files[r]) for r in revs}
    if fade_ms:
        loops = {r: (join_ends(s, int(rate * fade_ms / 1000)), rate) for r, (s, rate) in loops.items()}
    peak = max(max(map(abs, s)) for s, _ in loops.values())
    gain = 0.9 / peak if peak else 1.0            # one gain for all: the loops keep their balance
    table, data = b"", b""
    for i, r in enumerate(revs):
        samples, rate = loops[r]
        samples, stretch = fit_frames([v * gain for v in samples], True)
        pitch = round(rate * stretch * 4096 / UNITY)
        lo, hi = 0 if i == 0 else r, 32767 if i == len(revs) - 1 else r
        table += struct.pack("<HhhhII", r, lo, hi, volume, pitch, len(data))
        data += encode(samples, True)
        print(f"  {r:6d} rpm  {len(samples) / rate:5.2f} s  {files[r].name}")
    head = 0x30 + len(table)
    return struct.pack("<4s11I", b"ENGN", 0, head, 0, len(data), head, len(revs), 0x30, 0, 0, 127, 127) + table + data


def cmd_info(a):
    d, layers = parse_bank(a.bank)
    print(f"{a.bank}: {len(layers)} loops, {len(d)} bytes")
    for l in layers:
        s, loop = decode(d, l["at"])
        print(f"  {l['rpm']:6d} rpm  alone {l['lo']}..{l['hi']}  volume {l['volume']}  {l['rate']:.0f} Hz  "
              f"{len(s) / l['rate']:.2f} s  peak {max(map(abs, s)):.2f}{'' if loop is not None else '  (does not loop)'}")


def cmd_unpack(a):
    d, layers = parse_bank(a.bank)
    for l in layers:
        s, loop = decode(d, l["at"])
        out = Path(a.outdir) / f"loop_{l['rpm']:05d}.wav"
        write_wav(out, s[loop or 0:], l["rate"])
        print(out)


def cmd_build(a):
    if not 1 <= a.id <= 65535:
        die("--id: 1 to 65535")
    src, out = Path(a.srcdir), Path(a.moddir) / "files" / "sound"
    made = 0
    for part, folders in (("engine", ["engine"]), ("exhaust", VARIANTS)):
        if not (src / part).is_dir():
            print(f"{part}: no folder {src / part}, left out")
            continue
        print(f"{part}:")
        bank = build_bank(src / part, a.engine_volume if part == "engine" else a.exhaust_volume, a.fade)
        for f in folders:
            (out / f).mkdir(parents=True, exist_ok=True)
            (out / f / f"{a.id:05d}").write_bytes(bank)
            made += 1
    if not made:
        die(f"{src} has neither an engine nor an exhaust folder")
    print(f"{made} files in {out}\nIn the car's .ini:\n\n[powertrain]\nsound_id = {a.id}")


def cmd_bank(a):
    src, out = Path(a.srcdir), Path(a.out)
    if not src.is_dir():
        die(f"no folder {src}")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(build_bank(src, a.volume, a.fade))
    print(f"{out}\nIn the car's .ini, with the path from the mod's folder:\n\n[sounds]\nengine = sounds/{out.name}      (or exhaust = ...)")


def cmd_preview(a):
    d, layers = parse_bank(a.bank)
    layers.sort(key=lambda l: l["rpm"])
    for l in layers:
        s, loop = decode(d, l["at"])
        l["pcm"], l["pos"] = s[loop or 0:], 0.0
    first, last = layers[0]["rpm"], layers[-1]["rpm"] * 1.05
    out, total = [], int(a.seconds * UNITY)
    for i in range(total):
        rpm, v = first + (last - first) * i / total, 0.0
        for k, l in enumerate(layers):
            n = len(l["pcm"])
            if k and layers[k - 1]["rpm"] < rpm < l["rpm"]:
                g = math.sin((rpm - layers[k - 1]["rpm"]) / (l["rpm"] - layers[k - 1]["rpm"]) * math.pi / 2)
            elif k + 1 < len(layers) and l["rpm"] <= rpm < layers[k + 1]["rpm"]:
                g = math.sin((layers[k + 1]["rpm"] - rpm) / (layers[k + 1]["rpm"] - l["rpm"]) * math.pi / 2)
            else:
                g = float((k == 0 and rpm <= l["rpm"]) or (k == len(layers) - 1 and rpm >= l["rpm"]))
            if g:
                p = l["pos"]
                x, y = l["pcm"][int(p)], l["pcm"][(int(p) + 1) % n]
                v += g * l["volume"] / 0x4000 / 2 * (x + (y - x) * (p % 1))
            l["pos"] = (l["pos"] + l["rate"] / UNITY * rpm / l["rpm"]) % n
        out.append(v)
    write_wav(a.out, out, UNITY)
    print(f"{a.out}: {first} to {last:.0f} rpm in {a.seconds:g} s")


# ---- FSB3 / FSB4: Forza on the Xbox 360, XMA sound -----------------------------------------------

def cmd_fsb(a):
    d = Path(a.fsb).read_bytes()
    kind = d[:4]
    if kind not in (b"FSB3", b"FSB4"):
        die(f"{a.fsb}: not an FSB3 or FSB4 file")
    count, headers, size, _, bank_mode = struct.unpack_from("<5I", d, 4)
    at = 0x18 if kind == b"FSB3" else 0x30
    data, seen, bad, nameless = at + headers, set(), 0, 0
    Path(a.outdir).mkdir(parents=True, exist_ok=True)
    for i in range(count):
        if i and bank_mode & 2:                   # short headers: only the first sound has a name and a rate
            length, packed = struct.unpack_from("<2I", d, at)
            step = 24 + struct.unpack_from("<I", d, at + 20)[0]
            name, nameless = f"unnamed_{i + 1:02d}", nameless + 1
        else:
            step, = struct.unpack_from("<H", d, at)
            name = d[at + 2:at + 32].split(b"\0")[0].decode("latin-1")
            length, packed, _, _, mode, rate = struct.unpack_from("<6I", d, at + 32)
            channels, = struct.unpack_from("<H", d, at + 62)
        body, data, at = d[data:data + packed], data + packed, at + step
        if not mode & 0x01000000:
            print(f"  {name}: not XMA, left out")
            continue
        name = re.sub(r"[^\w.-]", "_", re.sub(r"\.wav$", "", name, flags=re.I)) or "sound"
        while name.lower() in seen:
            name += "_b"
        seen.add(name.lower())
        extra = struct.pack("<HIIIIIIIBBH", 1, 0, length, 0x8000, 0, length, 0, 0, 0, 4, max(1, len(body) // 0x8000))
        fmt = struct.pack("<HHIIHHH", 0x166, channels, rate, rate * 2 * channels, 2 * channels, 16, len(extra)) + extra
        riff = b"WAVEfmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(body)) + body
        out = Path(a.outdir) / f"{name}.wav"
        run = subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", "-", "-af", f"atrim=end_sample={length}", "-ac", "1",
                              "-c:a", "pcm_s16le", str(out)], input=b"RIFF" + struct.pack("<I", len(riff)) + riff, capture_output=True)
        got = 0
        if out.exists():
            with wave.open(str(out)) as w:
                got = w.getnframes()
        note = "" if got == length else f"  WARNING: {got} of {length} samples"
        bad += bool(note)
        print(f"  {out}  {rate} Hz  {length / rate:.2f} s{note}")
        if run.stderr and a.verbose:
            print(run.stderr.decode(errors="replace"))
    if nameless:
        print(f"{nameless} sounds have no name in this bank: rename each to end in its revs before building")
    if bad:
        print(f"{bad} sounds came out short: listen to them before using them")


# ---- INST: the effects every car shares ----------------------------------------------------------

def cmd_effect(a):
    d = bytearray(Path(a.ins).read_bytes())
    if d[:4] != b"INST" or d[0x2C:0x30] != b"SShd":
        die(f"{a.ins}: not an effect bank of the game")
    size, data = struct.unpack_from("<2I", d, 0x10)
    table = 0x20 + struct.unpack_from("<i", d, 0x30)[0]
    last, = struct.unpack_from("<H", d, table)
    offset = struct.unpack_from("<H", d, table + 2 + 2 * a.program)[0] if 0 <= a.program <= last else 0xFFFF
    if offset == 0xFFFF:
        die(f"{a.ins}: no program {a.program}")
    tone = table + offset + 8
    old = (d[tone + 5] << 16 | struct.unpack_from("<H", d, tone + 6)[0]) * 8
    _, loops = decode(d[data:data + size], old)
    loop = loops is not None
    samples, rate = read_audio(a.wav, 44100)
    if loop and a.fade:
        samples = join_ends(samples, int(rate * a.fade / 1000))
    peak = max(map(abs, samples)) or 1.0
    samples, _ = fit_frames([v * 0.9 / peak for v in samples], loop)
    d = d[:data + size]
    d += bytes(-size % 16)
    new = len(d) - data
    d += encode(samples, loop)
    if new // 8 > 0xFFFFFF:
        die("the bank is full")
    d[tone + 2], d[tone + 3] = 60, 0              # the game plays key 60: the WAV at its own pitch
    d[tone + 5] = new // 8 >> 16
    struct.pack_into("<H", d, tone + 6, new // 8 & 0xFFFF)
    if a.volume is not None:
        d[tone + 12] = max(0, min(127, a.volume))
    struct.pack_into("<I", d, 0x10, len(d) - data)
    struct.pack_into("<I", d, 0x24, len(d) - data)
    Path(a.out).parent.mkdir(parents=True, exist_ok=True)
    Path(a.out).write_bytes(d)
    print(f"{a.out}: program {a.program} is now {a.wav} ({'a loop' if loop else 'played once'}, {len(samples) / rate:.2f} s)")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(required=True, metavar="command")

    def add(name, call, *names):
        s = sub.add_parser(name)
        s.set_defaults(call=call)
        for n in names:
            s.add_argument(n)
        return s

    add("info", cmd_info, "bank")
    add("unpack", cmd_unpack, "bank", "outdir")
    b = add("build", cmd_build, "srcdir", "moddir")
    b.add_argument("--id", type=int, required=True, help="the sound's number, 61000 to 65000 for a new one")
    b.add_argument("--engine-volume", type=int, default=20000, help="0 to 32767 (default 20000)")
    b.add_argument("--exhaust-volume", type=int, default=24000, help="as the engine's (default 24000)")
    b.add_argument("--fade", type=float, default=0, metavar="MS", help="crossfade each loop's end into its start")
    k = add("bank", cmd_bank, "srcdir", "out")
    k.add_argument("--volume", type=int, default=24000, help="0 to 32767 (default 24000; an engine's 20000)")
    k.add_argument("--fade", type=float, default=0, metavar="MS", help="crossfade each loop's end into its start")
    v = add("preview", cmd_preview, "bank", "out")
    v.add_argument("--seconds", type=float, default=8)
    f = add("fsb", cmd_fsb, "fsb", "outdir")
    f.add_argument("--verbose", action="store_true")
    e = add("effect", cmd_effect, "ins")
    e.add_argument("program", type=int)
    e.add_argument("wav"), e.add_argument("out")
    e.add_argument("--volume", type=int, help="0 to 127 (default: as it was)")
    e.add_argument("--fade", type=float, default=0, metavar="MS")
    a = p.parse_args()
    a.call(a)


if __name__ == "__main__":
    main()
