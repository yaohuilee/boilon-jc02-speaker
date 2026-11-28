"""Build the original landscape, flower and orbit samples for the JC-02 album."""

from math import cos, pi, sin, tau
from random import Random

from PIL import Image, ImageDraw

from generate_ui_assets import ASSETS, PHOTO_SIZE, rgb565


SIZE = PHOTO_SIZE * 2


def gradient(top: tuple[int, ...], bottom: tuple[int, ...]) -> Image.Image:
    image = Image.new("RGB", (SIZE, SIZE))
    draw = ImageDraw.Draw(image)
    for y in range(SIZE):
        mix = y / (SIZE - 1)
        color = tuple(round(a + (b - a) * mix) for a, b in zip(top, bottom))
        draw.line((0, y, SIZE, y), fill=color)
    return image


def alpine() -> Image.Image:
    image = gradient((40, 67, 103), (230, 164, 113))
    draw = ImageDraw.Draw(image)
    draw.ellipse((247, 42, 292, 87), fill="#ffe2a3")
    ridges = (
        ("#839ba7", [(0, 120), (41, 99), (79, 118), (133, 69), (159, 106), (189, 90),
                     (218, 116), (276, 92), (328, 123), (360, 113)]),
        ("#4d6a81", [(0, 155), (37, 122), (72, 134), (122, 73), (166, 128), (192, 137),
                     (237, 91), (282, 130), (316, 117), (360, 146)]),
        ("#273f54", [(0, 163), (44, 173), (98, 158), (151, 171), (196, 155), (252, 167),
                     (310, 155), (360, 168)]),
    )
    for color, points in ridges:
        draw.polygon(points + [(360, 190), (0, 190)], fill=color)
    draw.polygon([(96, 106), (122, 73), (154, 113), (136, 105), (125, 108), (115, 100)],
                 fill="#e1e1d5")
    draw.polygon([(219, 109), (237, 91), (257, 109), (247, 106), (241, 112), (231, 105)],
                 fill="#eee4d3")

    horizon = 177
    reflection = image.crop((0, 91, SIZE, horizon)).transpose(Image.Transpose.FLIP_TOP_BOTTOM)
    reflection = reflection.resize((SIZE, 165), Image.Resampling.BILINEAR)
    lake = gradient((68, 111, 125), (18, 50, 63))
    image.paste(lake.crop((0, horizon, SIZE, SIZE)), (0, horizon))
    base = image.crop((0, horizon, SIZE, horizon + 165))
    image.paste(Image.blend(base, reflection, 0.35), (0, horizon))
    draw = ImageDraw.Draw(image)
    rng = Random(61)
    for _ in range(120):
        y = rng.randrange(horizon + 2, SIZE)
        x = rng.randrange(SIZE)
        length = rng.randrange(3, 12 + (y - horizon) // 8)
        color = rng.choice(("#65838b", "#466c7d", "#9da39e", "#315768"))
        draw.line((x, y, x + length, y), fill=color)
    draw.polygon([(0, 327), (54, 335), (89, 354), (165, 360), (0, 360)], fill="#172f38")
    draw.polygon([(360, 290), (333, 309), (301, 322), (280, 341), (247, 360), (360, 360)],
                 fill="#162e37")
    return image


def flower() -> Image.Image:
    image = gradient((44, 77, 64), (18, 43, 51))
    draw = ImageDraw.Draw(image)
    center_x, center_y = 180, 153
    draw.line((179, 155, 164, 258, 137, 360), fill="#83a678", width=11)
    draw.polygon([(155, 291), (119, 253), (68, 246), (93, 282), (133, 301)], fill="#567a61")
    draw.polygon([(165, 275), (199, 232), (245, 216), (223, 255), (188, 284)], fill="#6b9268")
    rng = Random(19)
    palette = ("#d96527", "#ec8a2a", "#f8a138", "#e97926", "#f6ab47")
    for ring, count, inner, outer in ((0, 22, 29, 108), (1, 18, 20, 85), (2, 13, 17, 63)):
        for petal in range(count):
            angle = tau * (petal + 0.45 * ring) / count + rng.uniform(-0.025, 0.025)
            length = outer + rng.uniform(-6, 6)
            width = 12 - ring * 2
            profile = []
            for side in (-1, 1):
                for index in range(13):
                    t = index / 12 if side == -1 else 1 - index / 12
                    along = inner + (length - inner) * t
                    cross = side * width * sin(pi * t) ** 0.7
                    profile.append((center_x + along * cos(angle) - cross * sin(angle),
                                    center_y + along * sin(angle) + cross * cos(angle)))
            draw.polygon(profile, fill=rng.choice(palette))
    draw.ellipse((center_x - 34, center_y - 34, center_x + 34, center_y + 34), fill="#7e361f")
    for index in range(115):
        angle = index * 2.39996
        radius = 2.9 * (index + 1) ** 0.5
        x, y = center_x + radius * cos(angle), center_y + radius * sin(angle)
        draw.ellipse((x - 2, y - 2, x + 2, y + 2), fill=rng.choice(("#cc742f", "#eda449", "#a94f26")))
    return image


def orbit_frame(index: int) -> Image.Image:
    image = gradient((14, 26, 53), (31, 52, 74))
    draw = ImageDraw.Draw(image)
    rng = Random(27)
    for _ in range(116):
        x, y = rng.randrange(SIZE), rng.randrange(SIZE)
        size = rng.choice((1, 1, 1, 2))
        draw.ellipse((x, y, x + size, y + size), fill=rng.choice(("#63789c", "#8da1b9", "#e9dbb5")))
    x, y = 180, 178
    for radius in (75, 106, 135):
        draw.ellipse((x - radius, y - 0.58 * radius, x + radius, y + 0.58 * radius),
                     outline="#577590", width=2)
    draw.ellipse((x - 44, y - 44, x + 44, y + 44), fill="#c47358")
    draw.ellipse((x - 40, y - 41, x + 34, y + 26), fill="#e4a276")
    draw.arc((x - 42, y - 14, x + 43, y + 19), start=8, end=175, fill="#a75c50", width=4)
    phase = tau * index / 10
    for radius, angle, size, color in ((75, phase, 8, "#ecd18c"),
                                       (106, phase + 2.2, 7, "#99d7d9"),
                                       (135, -phase + 0.5, 10, "#e89c81")):
        for step in range(5, 0, -1):
            trail = angle - step * 0.10
            px = x + radius * cos(trail)
            py = y + 0.58 * radius * sin(trail)
            draw.ellipse((px - 2, py - 2, px + 2, py + 2), fill="#8a9aaf")
        px, py = x + radius * cos(angle), y + 0.58 * radius * sin(angle)
        draw.ellipse((px - size, py - size, px + size, py + size), fill=color)
    return image


def render_asset(image: Image.Image) -> bytes:
    return rgb565(image.resize((PHOTO_SIZE, PHOTO_SIZE), Image.Resampling.LANCZOS))


if __name__ == "__main__":
    (ASSETS / "alpine.rgb565").write_bytes(render_asset(alpine()))
    (ASSETS / "calendula.rgb565").write_bytes(render_asset(flower()))
    (ASSETS / "orbit.rgb565").write_bytes(b"".join(render_asset(orbit_frame(i)) for i in range(10)))
