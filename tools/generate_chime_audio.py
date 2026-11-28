"""Pack the Jianghan hourly melody and single strike for firmware playback."""

import argparse
import audioop
from pathlib import Path
import struct
import subprocess


SAMPLE_RATE = 24000
OUTPUT = Path(__file__).resolve().parents[1] / "main" / "assets" / "chime_audio.bin"


def encode_clip(source: Path, ffmpeg: str) -> bytes:
    pcm = subprocess.check_output([
        ffmpeg, "-nostdin", "-v", "error", "-i", str(source), "-map", "0:a:0",
        "-ac", "1", "-ar", str(SAMPLE_RATE), "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1",
    ])
    if not pcm:
        raise ValueError(f"No audio in {source}")
    # The player resets the IMA state at each clip and reads the high nibble first.
    if len(pcm) % 4:
        pcm += b"\x00\x00"
    encoded, _ = audioop.lin2adpcm(pcm, 2, (0, 0))
    return encoded


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("melody", type=Path, help="complete hourly melody")
    parser.add_argument("strike", type=Path, help="one strike with its tail")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()

    clips = [encode_clip(source, args.ffmpeg) for source in (args.melody, args.strike)]
    offsets = [4 * (len(clips) + 1)]
    for clip in clips:
        offsets.append(offsets[-1] + len(clip))
    OUTPUT.write_bytes(struct.pack(f"<{len(offsets)}I", *offsets) + b"".join(clips))
    print(f"Wrote {len(clips)} clips ({offsets[-1]:,} bytes) to {OUTPUT}")


if __name__ == "__main__":
    main()
