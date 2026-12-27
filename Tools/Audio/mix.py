"""Render UE combat events into a sample-aligned 48 kHz stereo recording.

python Tools/Audio/mix.py Saved/Logs/Ghost.log shot.wav --fps 60 --frames 900

Each played sound logs GHOST_SFX frame=42 id=HitLight volume=0.9 pitch=1.0
The frame index is relative to --start-frame. Optional pan ranges from -1 to +1.
"""

import argparse
from array import array
from collections import Counter
from functools import lru_cache
from math import isfinite, sqrt, tanh
from pathlib import Path
import re
import sys
import wave


RATE = 48000
WAVES = Path(__file__).with_name("Waves")


def events(log):
    with log.open("rb") as binary:
        encoding = "utf-16" if binary.read(2) in (b"\xff\xfe", b"\xfe\xff") else "utf-8-sig"
    with log.open(encoding=encoding, errors="replace") as lines:
        for index, line in enumerate(lines, 1):
            _, marker, data = line.partition("GHOST_SFX")
            if not marker:
                continue
            values = dict(re.findall(r"(\w+)=([\w.+-]+)", data))
            try:
                name = values["id"].removeprefix("S_")
                frame = int(values["frame"])
                volume = float(values.get("volume", 1))
                pitch = float(values.get("pitch", 1))
                pan = float(values.get("pan", 0))
                if not (0 < pitch <= 8 and 0 <= volume <= 16 and -1 <= pan <= 1):
                    raise ValueError("invalid pitch, volume or pan")
            except (KeyError, ValueError) as error:
                raise ValueError(f"{log} line {index}, invalid combat sound event {data}") from error
            yield frame, name, volume, pitch, pan


@lru_cache(maxsize=None)
def source(name):
    with wave.open(str(WAVES / f"S_{name}.wav"), "rb") as file:
        if (file.getnchannels(), file.getsampwidth(), file.getframerate()) != (1, 2, RATE):
            raise ValueError(f"{name} requires mono 16-bit PCM at {RATE} Hz")
        samples = array("h", file.readframes(file.getnframes()))
    if sys.byteorder != "little":
        samples.byteswap()
    return samples


def render(log, fps, frames, start_frame):
    size = round(frames * RATE / fps)
    left, right = array("f", [0.]) * size, array("f", [0.]) * size
    counts = Counter()
    for frame, name, volume, pitch, pan in events(log):
        first = round((frame - start_frame) * RATE / fps)
        if first >= size or volume == 0:
            continue
        samples = source(name)
        start = max(0, -first)
        stop = min(size - first, int((len(samples) - 1) / pitch))
        if stop <= start:
            continue
        counts[name] += 1
        gain_l, gain_r = sqrt(1 - pan), sqrt(1 + pan)
        # Keep transients centered. A pair of short lateral returns adds space
        # without shifting the direct sound relative to the capture frame.
        for i in range(start, stop):
            pos = i * pitch
            j = int(pos)
            v = (samples[j] + (samples[j + 1] - samples[j]) * (pos - j)) * volume / 32768
            k = first + i
            left[k] += v * gain_l
            right[k] += v * gain_r
            if k + 1392 < size:
                left[k + 1104] += v * .092
                right[k + 1392] += v * .085
    if not counts:
        raise ValueError("No GHOST_SFX events in the video range. Check the log and --start-frame.")
    return left, right, counts


def save(output, left, right):
    # Limit the loudest coincident hits, preserving the relative loudness of moves.
    ceiling = .89
    peak = max(max(map(abs, left)), max(map(abs, right)))
    if peak <= 0:
        raise ValueError("Combat mix is silent")
    scale = 32767 * min(1.8, ceiling / tanh(peak * 1.3))
    pcm = array("h")
    for i, (l, r) in enumerate(zip(left, right)):
        gain = scale * min(1, (len(left) - 1 - i) / (RATE * .04))
        pcm.append(round(tanh(l * 1.3) * gain))
        pcm.append(round(tanh(r * 1.3) * gain))
    if sys.byteorder != "little":
        pcm.byteswap()
    with wave.open(str(output), "wb") as file:
        file.setparams((2, 2, RATE, 0, "NONE", ""))
        file.writeframes(pcm.tobytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--fps", type=float, default=60.)
    parser.add_argument("--frames", type=int, required=True)
    parser.add_argument("--start-frame", type=int, default=0)
    args = parser.parse_args()
    if not isfinite(args.fps) or not 1 <= args.fps <= 1000 or args.frames <= 0:
        parser.error("Specify a positive frame count and fps between 1 and 1000")
    if args.output.suffix.lower() != ".wav" or args.output.resolve() == args.log.resolve():
        parser.error("Provide a separate WAV output path")
    left, right, counts = render(args.log, args.fps, args.frames, args.start_frame)
    save(args.output, left, right)
    print(f"Mixed {sum(counts.values())} events into {len(left)} stereo frames, "
          f"{len(left) / RATE:.3f} s at {RATE} Hz. {dict(counts)}")


if __name__ == "__main__":
    main()
