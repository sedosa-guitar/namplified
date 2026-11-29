"""Create latency-aligned, level-matched blind pairs from two pitch_render runs."""

import argparse
from array import array
import csv
from pathlib import Path
from random import SystemRandom
from math import sqrt
import sys
import wave

RATE = 48000


def load_float_wav(path):
    contents = path.read_bytes()
    if contents[:4] != b"RIFF" or contents[8:12] != b"WAVE":
        raise ValueError(f"Expected mono float WAV: {path}")
    offset = 12
    float_mono = False
    while offset + 8 <= len(contents):
        name = contents[offset:offset + 4]
        size = int.from_bytes(contents[offset + 4:offset + 8], "little")
        start = offset + 8
        if name == b"fmt ":
            fmt = contents[start:start + size]
            float_mono = fmt[:8] == b"\x03\x00\x01\x00\x80\xbb\x00\x00"
        if name == b"data" and float_mono:
            samples = array("f")
            samples.frombytes(contents[start:start + size])
            if sys.byteorder == "big":
                samples.byteswap()
            return samples
        offset = start + size + (size & 1)
    raise ValueError(f"Expected mono 48 kHz float WAV: {path}")


def shifts_and_latency(directory):
    with (directory / "metrics.csv").open(newline="") as stream:
        return {(row["clip"], int(row["shift"])): int(row["host_samples"])
                for row in csv.DictReader(stream) if row["block"] == "128" and row["shift"] != "0"}


def write_clip(path, clip, gain):
    encoded = array("h", (max(-32768, min(32767, round(x * gain * 32767))) for x in clip))
    if sys.byteorder == "big":
        encoded.byteswap()
    with wave.open(str(path), "wb") as out:
        out.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        out.writeframes(encoded.tobytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    versions = (args.before, args.after)
    latencies = tuple(shifts_and_latency(version) for version in versions)
    rng = SystemRandom()
    args.destination.mkdir(parents=True, exist_ok=False)
    key = []
    for clip, shift in sorted(latencies[0]):
        if clip.startswith("synthetic-"):
            continue
        labels = [0, 1]
        rng.shuffle(labels)
        key.append(f"{clip}, {shift}: A={'baseline' if labels[0] == 0 else 'new'}, B={'baseline' if labels[1] == 0 else 'new'}")
        for stage in ("pitch", "amp"):
            name = f"{clip}/{shift:+d}/{stage}"
            path = args.destination / name
            path.mkdir(parents=True)
            sections = []
            for version in labels:
                start = latencies[version][clip, shift]
                samples = load_float_wav(versions[version] / f"{clip}.{shift}.{stage}.wav")
                sections.append(samples[start:start + 8 * RATE])
            count = min(map(len, sections))
            sections = [section[:count] for section in sections]
            rms = [sqrt(sum(x * x for x in section) / count) for section in sections]
            peak = [max(abs(x) for x in section) for section in sections]
            if min(rms) <= 0.00001:
                raise ValueError(f"Silent input pair for {name}")
            target = min(0.12, *(0.92 * level / crest for level, crest in zip(rms, peak)))
            for label, section, level in zip("AB", sections, rms):
                write_clip(path / f"{label}.wav", section, target / level)
    (args.destination / "Session.txt").write_text(
        "48 kHz, mono. Compare A and B within a folder.\n"
        "pitch = pitch output; amp = same take through the fixed JP2CP high-gain NAM capture.\n"
        "Host delay trimmed. Each complete clip has one RMS matching gain.\n"
        "The key is separate. Listen before opening it.\n")
    args.destination.with_name(args.destination.name + "-unblind.txt").write_text("\n".join(key) + "\n")


if __name__ == "__main__":
    main()
