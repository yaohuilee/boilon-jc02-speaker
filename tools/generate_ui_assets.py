"""Regenerate the bitmap glyph subset and sample gallery from local inputs."""

import argparse
import struct
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont, ImageOps


ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "main" / "assets"
GLYPH_HEIGHT = 18
PHOTO_SIZE = 180


def generate_glyphs(font_file: Path) -> None:
    font = ImageFont.truetype(font_file, 15)
    sources = ("ui.c", "render.c")
    chars = {chr(code) for code in range(32, 127)}
    for name in sources:
        chars.update(c for c in (ROOT / "main" / name).read_text("utf-8") if 127 < ord(c) <= 65535)

    entries, rows = [], []
    for char in sorted(chars):
        width = max(1, min(16, round(font.getlength(char))))
        image = Image.new("L", (width, GLYPH_HEIGHT))
        ImageDraw.Draw(image).text((0, 14), char, font=font, fill=255, anchor="ls")
        entries.append(f"    {{0x{ord(char):04x}, {len(rows)}, {width}}},")
        rows.extend(sum((image.getpixel((x, y)) >= 120) << x for x in range(width))
                    for y in range(GLYPH_HEIGHT))

    lines = ["    " + ", ".join(f"0x{value:04x}" for value in rows[i:i + 12]) + ","
             for i in range(0, len(rows), 12)]
    (ASSETS / "glyphs.inc").write_text(
        "/* Generated from Noto Sans CJK SC Regular, SIL OFL 1.1. */\n"
        "static const Glyph glyphs[] = {\n" + "\n".join(entries) + "\n};\n"
        "static const uint16_t glyph_rows[] = {\n" + "\n".join(lines) + "\n};\n",
        encoding="utf-8", newline="\n",
    )


def generate_caption_font(font_file: Path) -> None:
    """Write fixed 15×18 glyphs in the same Unicode ranges used by the renderer."""
    font = ImageFont.truetype(font_file, 15)
    ranges = ((0x4E00, 0xA000), (0x3000, 0x3040), (0xFF00, 0xFFF0))
    with (ASSETS / "caption_font.bin").open("wb") as output:
        for start, end in ranges:
            for code in range(start, end):
                image = Image.new("L", (15, GLYPH_HEIGHT))
                ImageDraw.Draw(image).text((0, 14), chr(code), font=font, fill=255, anchor="ls")
                rows = (
                    sum((image.getpixel((x, y)) >= 120) << x for x in range(15))
                    for y in range(GLYPH_HEIGHT)
                )
                output.write(struct.pack(f"<{GLYPH_HEIGHT}H", *rows))


def rgb565(image: Image.Image) -> bytes:
    image = ImageOps.pad(image.convert("RGB"), (PHOTO_SIZE, PHOTO_SIZE), color="black")
    pixels = bytearray()
    for red, green, blue in image.get_flattened_data():
        pixel = (red >> 3) << 11 | (green >> 2) << 5 | blue >> 3
        pixels.extend((pixel & 255, pixel >> 8))
    return bytes(pixels)


def generate_photos(album: Path) -> None:
    for name in ("alpine-lake", "calendula"):
        target = "alpine" if name == "alpine-lake" else name
        with Image.open(album / f"{name}.png") as photo:
            (ASSETS / f"{target}.rgb565").write_bytes(rgb565(photo))
    with Image.open(album / "orbit.gif") as gif, (ASSETS / "orbit.rgb565").open("wb") as output:
        for index in range(10):
            gif.seek(index * gif.n_frames // 10)
            output.write(rgb565(gif))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--font", type=Path, required=True)
    parser.add_argument("--album", type=Path)
    parser.add_argument("--captions-only", action="store_true")
    args = parser.parse_args()
    if args.captions_only:
        generate_caption_font(args.font)
    else:
        generate_glyphs(args.font)
    if args.album:
        generate_photos(args.album)
