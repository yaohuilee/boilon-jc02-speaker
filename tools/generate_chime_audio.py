"""Generate the default chime, or pack two local recordings for device tests."""

import argparse
import audioop
import math
from pathlib import Path
import struct
import subprocess


SAMPLE_RATE = 24000
OUTPUT = Path(__file__).resolve().parents[1] / "main" / "assets" / "chime_audio.bin"


def load_clip(source: Path, ffmpeg: str) -> bytes:
    return subprocess.check_output([
        ffmpeg, "-nostdin", "-v", "error", "-i", str(source), "-map", "0:a:0",
        "-ac", "1", "-ar", str(SAMPLE_RATE), "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1",
    ])


def add_bell(samples: list[float], onset: float, pitch: float) -> None:
    partials = ((0.5, 0.12, 1.8), (1.0, 0.50, 1.2), (1.19, 0.18, 0.7),
                (1.51, 0.05, 0.5), (2.0, 0.11, 0.38), (2.41, 0.04, 0.25))
    offset = round(onset * SAMPLE_RATE)
    length = min(round(3.2 * SAMPLE_RATE), len(samples) - offset)
    duration = length / SAMPLE_RATE
    for index in range(length):
        time = index / SAMPLE_RATE
        envelope = min(1.0, time / 0.009, (duration - time) / 0.12)
        samples[offset + index] += envelope * sum(
            gain * math.exp(-time / decay) * math.sin(math.tau * pitch * ratio * time)
            for ratio, gain, decay in partials
        )


def to_pcm(samples: list[float], peak: int) -> bytes:
    scale = peak / max(map(abs, samples))
    return struct.pack(f"<{len(samples)}h", *(round(sample * scale) for sample in samples))


def synthesized_chime() -> tuple[bytes, bytes]:
    e, f_sharp, g_sharp, b = 329.628, 369.994, 415.305, 246.942
    phrases = ((e, g_sharp, f_sharp, b), (e, f_sharp, g_sharp, e),
               (g_sharp, e, f_sharp, b), (b, f_sharp, g_sharp, e))
    note_gap, phrase_gap = 0.72, 3.6
    melody = [0.0] * round((len(phrases) * phrase_gap + 0.65) * SAMPLE_RATE)
    for phrase, notes in enumerate(phrases):
        for note, pitch in enumerate(notes):
            add_bell(melody, phrase * phrase_gap + note * note_gap, pitch)
    strike = [0.0] * round(2.25 * SAMPLE_RATE)
    add_bell(strike, 0, e / 2)
    return to_pcm(melody, 18000), to_pcm(strike, 22500)


def encode_clip(pcm: bytes, label: str) -> bytes:
    if not pcm:
        raise ValueError(f"No audio in {label}")
    # The player resets the IMA state at each clip and reads the high nibble first.
    if len(pcm) % 4:
        pcm += b"\x00\x00"
    encoded, _ = audioop.lin2adpcm(pcm, 2, (0, 0))
    return encoded


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("melody", type=Path, nargs="?", help="local recording of the complete hourly melody")
    parser.add_argument("strike", type=Path, nargs="?", help="local recording of one strike with its tail")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--output", type=Path, default=OUTPUT)
    args = parser.parse_args()

    if (args.melody is None) != (args.strike is None):
        parser.error("provide both the melody and the strike, or neither to synthesize the default chime")

    if args.melody is None:
        melody, strike = synthesized_chime()
    else:
        melody = load_clip(args.melody, args.ffmpeg)
        strike = load_clip(args.strike, args.ffmpeg)
    clips = [encode_clip(melody, "melody"), encode_clip(strike, "strike")]
    offsets = [4 * (len(clips) + 1)]
    for clip in clips:
        offsets.append(offsets[-1] + len(clip))
    args.output.write_bytes(struct.pack(f"<{len(offsets)}I", *offsets) + b"".join(clips))
    print(f"Wrote {len(clips)} clips ({offsets[-1]:,} bytes) to {args.output}")


if __name__ == "__main__":
    main()
