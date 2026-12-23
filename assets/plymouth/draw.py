#!/usr/bin/env python3
"""Draws the images of the NEXORA boot screen (needs Pillow).

    python assets/plymouth/draw.py

Everything is drawn four times larger, then reduced, for smooth edges.
"""
import math
from pathlib import Path
from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parents[2] / "profile/airootfs/usr/share/plymouth/themes/nexora"
SCALE = 4
GREEN = (53, 168, 84)


def canvas(width, height):
    image = Image.new("RGBA", (width * SCALE, height * SCALE), (0, 0, 0, 0))
    return image, ImageDraw.Draw(image)


def save(image, name):
    image.resize((image.width // SCALE, image.height // SCALE), Image.LANCZOS).save(OUT / name, optimize=True)


# The logo is drawn on a grid of 64, this brings it to the wanted size.
def points(*pairs, unit, left=0, top=0):
    return [((left + x * unit) * SCALE, (top + y * unit) * SCALE) for x, y in pairs]


def logo():
    size = 128
    image, _ = canvas(size, size)
    unit = size / 64
    start, end = (47, 158, 91), (139, 195, 74)
    side = size * SCALE
    small = Image.new("RGB", (64, 64))
    for y in range(64):
        for x in range(64):
            part = (x + y) / 126
            small.putpixel((x, y), tuple(round(a + (b - a) * part) for a, b in zip(start, end)))
    mask = Image.new("L", (side, side), 0)
    edge = 4 * unit * SCALE
    ImageDraw.Draw(mask).rounded_rectangle([edge, edge, side - edge, side - edge], 14 * unit * SCALE, fill=255)
    image.paste(small.resize((side, side), Image.BICUBIC), (0, 0), mask)
    letter = points((19, 46), (19, 18), (25, 18), (39, 36), (39, 18), (45, 18), (45, 46), (39, 46), (25, 28), (25, 46), unit=unit)
    ImageDraw.Draw(image).polygon(letter, fill=(255, 255, 255, 255))
    save(image, "watermark.png")


def spinner(frames=30, size=48, dots=10):
    for frame in range(frames):
        image, draw = canvas(size, size)
        head = frame / frames * dots
        for dot in range(dots):
            # The dot in front is bright, the ones it has passed fade away.
            behind = (head - dot) % dots
            alpha = round(255 * max(0.12, 1 - behind / dots))
            angle = 2 * math.pi * dot / dots - math.pi / 2
            x, y = (size / 2 + (size / 2 - 5) * f(angle) for f in (math.cos, math.sin))
            draw.ellipse([(x - 3.2) * SCALE, (y - 3.2) * SCALE, (x + 3.2) * SCALE, (y + 3.2) * SCALE], fill=GREEN + (alpha,))
        save(image, f"throbber-{frame + 1:04d}.png")


def password():
    image, draw = canvas(280, 36)
    draw.rounded_rectangle([SCALE, SCALE, 279 * SCALE, 35 * SCALE], 9 * SCALE, fill=(47, 47, 47, 255), outline=GREEN + (255,), width=2 * SCALE)
    save(image, "entry.png")

    image, draw = canvas(10, 10)
    draw.ellipse([SCALE, SCALE, 9 * SCALE, 9 * SCALE], fill=(240, 240, 240, 255))
    save(image, "bullet.png")

    image, draw = canvas(28, 36)
    white = (225, 225, 225, 255)
    draw.arc([6 * SCALE, 4 * SCALE, 22 * SCALE, 24 * SCALE], 180, 360, fill=white, width=3 * SCALE)
    for x in (6, 19):
        draw.rectangle([x * SCALE, 13 * SCALE, (x + 3) * SCALE - 1, 18 * SCALE], fill=white)
    draw.rounded_rectangle([3 * SCALE, 16 * SCALE, 25 * SCALE, 32 * SCALE], 3 * SCALE, fill=white)
    save(image, "lock.png")

    image, draw = canvas(24, 24)
    amber = (240, 180, 60, 255)
    draw.polygon(points((12, 3), (21, 13), (16, 13), (16, 17), (8, 17), (8, 13), (3, 13), unit=1), fill=amber)
    draw.rectangle([8 * SCALE, 19 * SCALE, 16 * SCALE, 21 * SCALE], fill=amber)
    save(image, "capslock.png")


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    logo()
    spinner()
    password()
