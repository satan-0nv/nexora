# Draws the NEXORA wallpapers (needs numpy and Pillow).
#
#     python assets/wallpapers/draw.py FOLDER [name ...]
#
# No photo and no download: each picture is computed, so there is no licence to
# worry about. The random numbers have a fixed seed: same code, same picture.
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

W, H = 2560, 1440
X = np.linspace(0, 1, W, dtype=np.float32)[None, :]
Y = np.linspace(0, 1, H, dtype=np.float32)[:, None]


def rgb(code):
    return np.array([int(code[i:i + 2], 16) for i in (0, 2, 4)], dtype=np.float32) / 255


# A soft step from 0 to 1, used for nearly every edge below.
def smooth(low, high, value):
    t = np.clip((value - low) / (high - low), 0, 1)
    return t * t * (3 - 2 * t)


def gradient(stops):
    places = [p for p, _ in stops]
    colors = np.array([rgb(c) for _, c in stops])
    column = np.stack([np.interp(Y[:, 0], places, colors[:, i]) for i in range(3)], axis=1)
    return np.repeat(column[:, None, :], W, axis=1).astype(np.float32)


def mix(image, color, amount):
    color = rgb(color) if isinstance(color, str) else color
    return image + (color - image) * np.clip(amount, 0, 1)[..., None]


# Adds light like a projector would: it brightens without burning the colors.
def light(image, color, amount):
    return 1 - (1 - np.clip(image, 0, 1)) * (1 - rgb(color) * np.clip(amount, 0, 1)[..., None])


def blur(values, radius):
    picture = Image.fromarray((np.clip(values, 0, 1) * 255 + 0.5).astype(np.uint8))
    return np.asarray(picture.filter(ImageFilter.GaussianBlur(radius)), np.float32) / 255


# Clouds: random grids, each one finer and weaker than the one before.
def noise(seed, columns, rows, octaves=5, gain=0.5):
    random = np.random.default_rng(seed)
    total, weight, size = np.zeros((H, W), np.float32), 0.0, 1.0
    for _ in range(octaves):
        grid = random.random((max(2, round(rows)) + 1, max(2, round(columns)) + 1)).astype(np.float32)
        total += np.asarray(Image.fromarray(grid).resize((W, H), Image.BICUBIC)) * size
        weight, size, columns, rows = weight + size, size * gain, columns * 2, rows * 2
    return total / weight


# The outline of a mountain, or of a dune when it is not sharp.
def ridge(seed, base, height, points, octaves=8, gain=0.52, sharp=True):
    random = np.random.default_rng(seed)
    line, size, weight = np.zeros(W), 1.0, 0.0
    for _ in range(octaves):
        values = random.random(int(points) + 2)
        at = np.linspace(0, points, W)
        cell = at.astype(int)
        t = at - cell
        t = t if sharp else t * t * (3 - 2 * t)
        line += (values[cell] * (1 - t) + values[cell + 1] * t) * size
        weight, size, points = weight + size, size * gain, points * 2
    return (base - height * (line / weight - 0.5) * 2).astype(np.float32)[None, :]


def stars(image, seed, count, top=1.0, strength=1.0):
    random = np.random.default_rng(seed)
    layer = Image.new("L", (W, H))
    draw = ImageDraw.Draw(layer)
    for _ in range(count):
        x, y = random.random() * W, random.random() * H * top
        shine = int(40 + 215 * random.random() ** 4)
        r = 0.5 + 1.3 * random.random() ** 6
        draw.ellipse((x - r, y - r, x + r, y + r), fill=shine)
    points = np.asarray(layer, np.float32) / 255
    halo = np.asarray(layer.filter(ImageFilter.GaussianBlur(3)), np.float32) / 255
    fade = np.clip(1 - (Y / top) ** 3, 0, 1)
    return light(image, "eaf4ff", (points + halo * 1.5) * fade * strength)


# A sun or a planet, and the distance to its centre for the halo.
def disc(x, y, radius):
    distance = np.hypot((X - x) * W, (Y - y) * H)
    return smooth(radius + 1.5, radius - 1.5, distance), distance


def mountains():
    image = gradient([(0, "1b2f4f"), (0.3, "5d6f95"), (0.5, "e8a58a"), (0.62, "fbd9a6"), (1, "fbd9a6")])
    sun, distance = disc(0.66, 0.5, 62)
    image = light(image, "ffd9a0", np.exp(-distance / 420) * 0.75)
    image = mix(image, "fff4dc", sun)
    colors = ["c79aa0", "9c849d", "6f6d8f", "475a77", "2b4358", "16303a", "0a1c20"]
    for i, color in enumerate(colors):
        line = ridge(20 + i, 0.55 + i * 0.066, 0.2 - i * 0.012, 3.2 + i * 0.9, gain=0.47)
        body = smooth(-0.0006, 0.0006, Y - line)
        haze = smooth(0.0, 0.2, Y - line) * (0.42 - i * 0.05)
        image = mix(image, mix(np.broadcast_to(rgb(color), image.shape), "f6cfae", haze), body)
    return image


def aurora():
    image = gradient([(0, "040b18"), (0.5, "0a2233"), (0.8, "10384a"), (1, "0b2430")])
    image = stars(image, 5, 1500, 0.8)
    for seed, base, color, power in ((1, 0.56, "3df2a0", 0.95), (2, 0.46, "2bd3b4", 0.7), (3, 0.36, "7d6bff", 0.55)):
        wave = ridge(seed + 60, base, 0.16, 2.4, octaves=4, gain=0.4, sharp=False)
        up = wave - Y
        rays = noise(seed + 90, 150, 2, 3, 0.6)
        reach = 0.16 + 0.3 * noise(seed + 95, 9, 2, 3)
        curtain = np.where(up > 0, np.exp(-up / reach), np.exp(up / 0.018))
        curtain = curtain * (0.35 + 1.15 * smooth(0.32, 0.72, rays)) * (0.35 + 0.9 * noise(seed + 97, 4, 2, 2))
        image = light(image, color, blur(curtain, 3) * power)
    shore = 0.8
    for i, color in enumerate(["0c2a35", "071a22"]):
        line = ridge(41 + i, 0.735 + 0.035 * i, 0.075 - 0.02 * i, 4 + 2 * i)
        image = mix(image, color, smooth(-0.0006, 0.0006, Y - line))
    # The lake shows the sky upside down, shaken a little by small waves.
    first = int(shore * H)
    depth = H - first
    mirror = image[first - depth * 2:first][::-1][::2][:depth].copy()
    ripple = (np.sin(np.arange(depth) ** 1.25 * 0.9) * np.linspace(1, 9, depth)).astype(int)
    for row in range(depth):
        mirror[row] = np.roll(mirror[row], ripple[row], axis=0)
    soft = [blur(mirror[..., c], 4) for c in range(3)]
    image[first:] = np.stack(soft, axis=2) * 0.72 + rgb("06161d") * 0.28
    return image


def ocean():
    image = gradient([(0, "1d2456"), (0.25, "6b3f7e"), (0.42, "e0697a"), (0.55, "ffb870"), (1, "ffb870")])
    horizon = 0.58
    clouds = noise(8, 5, 26, 6) * smooth(0.02, 0.25, Y) * smooth(0.6, 0.42, Y)
    image = mix(image, "ffd3ad", smooth(0.5, 0.75, clouds) * 0.65)
    image = mix(image, "43305f", smooth(0.5, 0.72, noise(9, 4, 22, 6)) * smooth(0.5, 0.1, Y) * 0.55)
    sun, distance = disc(0.36, 0.52, 105)
    image = light(image, "ffb066", np.exp(-distance / 380) * 0.8)
    image = mix(image, "fff0c4", sun * (Y < horizon))
    depth = np.clip((Y - horizon) / (1 - horizon), 0, 1)
    sea = gradient([(0, "e58a72"), (0.58, "e58a72"), (0.66, "8a4c7c"), (0.82, "30305f"), (1, "141a3c")])
    waves = np.zeros((H, W), np.float32)
    random = np.random.default_rng(4)
    # Waves get tighter towards the horizon, that is what gives the distance.
    far = 1 / (depth + 0.035)
    for _ in range(26):
        size, angle, phase = random.uniform(3, 20), random.uniform(-0.9, 0.9), random.uniform(0, 6.3)
        waves += np.sin(far * size * 1.6 + (X - 0.5) * far * size * angle * 1.4 + phase) / 26 ** 0.5
    sea = mix(sea, "ffc08a", smooth(0.5, 1.9, waves) * (0.75 - 0.45 * depth))
    sea = mix(sea, "12163a", smooth(-0.4, -1.8, waves) * 0.4)
    path = np.exp(-((X - 0.36) / (0.045 + 0.1 * depth)) ** 2)
    sea = light(sea, "ffd796", path * smooth(-0.1, 1.1, waves) * (1 - 0.55 * depth))
    return np.where((Y >= horizon)[..., None], sea, image)


def forest():
    image = gradient([(0, "dfeee6"), (0.35, "bcd8cb"), (0.7, "86b3a2"), (1, "4d8271")])
    _, distance = disc(0.72, 0.2, 60)
    image = light(image, "fffbe2", np.exp(-distance / 460) * 0.9)
    colors = ["a3c8b8", "7fae9d", "568a7a", "336859", "184839", "0a2c22"]
    for i, color in enumerate(colors):
        random = np.random.default_rng(70 + i)
        ground = ridge(80 + i, 0.5 + i * 0.1, 0.075, 2.5, 5, sharp=False)[0]
        layer = Image.new("L", (W, H))
        draw = ImageDraw.Draw(layer)
        # Row after row the trees come closer: taller, darker and with less fog.
        size, x = 62 + i * i * 13 + i * 26, -80.0
        while x < W + 80:
            tall = size * random.uniform(0.6, 1.3)
            foot = ground[int(np.clip(x, 0, W - 1))] * H + tall * 0.25
            half = tall * random.uniform(0.17, 0.23)
            steps = 7 + i * 2
            left, right = [], []
            for k in range(1, steps + 1):
                y = foot - tall + tall * k / steps
                w = half * (k / steps) ** 0.9
                left += [(x - w * random.uniform(0.85, 1.15), y + tall * 0.012), (x - w * 0.55, y - tall * 0.012)]
                right += [(x + w * random.uniform(0.85, 1.15), y + tall * 0.012), (x + w * 0.55, y - tall * 0.012)]
            draw.polygon([(x, foot - tall)] + left + right[::-1], fill=255)
            x += half * random.uniform(0.7, 1.7)
        mask = np.maximum(np.asarray(layer.filter(ImageFilter.GaussianBlur(0.7)), np.float32) / 255,
                          smooth(0, 0.002, Y - ground[None, :] - 0.01))
        image = mix(image, color, mask)
        fog = smooth(0.3, 0.75, noise(130 + i, 3, 4, 4)) * np.exp(-((Y - ground[None, :] - 0.09) / 0.075) ** 2)
        image = mix(image, "d9ebe2", fog * (0.75 - i * 0.11))
    return image


def dunes():
    image = gradient([(0, "123a4a"), (0.25, "3f7f86"), (0.45, "f2c79a"), (1, "f2c79a")])
    moon, distance = disc(0.24, 0.17, 46)
    image = mix(light(image, "ffe9c9", np.exp(-distance / 200) * 0.4), "fff3df", moon)
    shades = [("e3a171", "b8684f"), ("d98a5c", "98503f"), ("c9713f", "773528"), ("b1592f", "55231f")]
    for i, (bright, dark) in enumerate(shades):
        line = ridge(200 + i * 3, 0.5 + i * 0.12, 0.17, 1.7 + 0.35 * i, 3, 0.28, sharp=False)
        inside = Y - line
        slope = np.gradient(line[0]) * W
        edge = line + 0.1 + 0.09 * np.sin(X * (7 + i) + i * 2.1) + 0.05 * np.sin(X * 17 + i)
        body = np.broadcast_to(rgb(bright), image.shape)
        body = mix(body, dark, smooth(-0.03, 0.03, Y - edge) * 0.85 + np.clip(slope, 0, 1)[None, :] * 0.35)
        grain = np.sin((inside * (260 - 30 * i) + 2.4 * noise(210 + i, 9, 9, 3)) * 6.28)
        body = mix(body, "ffd9ae", smooth(0.35, 1, grain) * np.exp(-np.clip(inside, 0, 1) / 0.16) * 0.13)
        body = mix(body, "ffe6c4", np.exp(-np.clip(inside, 0, 1) / 0.006) * 0.55)
        image = mix(image, body, smooth(-0.0006, 0.0006, inside))
    return image


def space():
    image = gradient([(0, "05070f"), (0.6, "0a1020"), (1, "070a14")])
    cloud, dust = noise(301, 4, 3, 7, 0.55), noise(302, 7, 5, 7, 0.55)
    band = np.exp(-(((Y - 0.5) - (0.5 - X) * 0.55) / 0.26) ** 2)
    image = light(image, "2b6f9f", smooth(0.42, 0.8, cloud) * band * 0.95)
    image = light(image, "2fc48a", smooth(0.5, 0.82, dust) * band * 0.8)
    image = light(image, "c0508f", smooth(0.52, 0.8, noise(303, 5, 4, 6)) * band * 0.65)
    image = image * (1 - 0.7 * smooth(0.5, 0.72, noise(304, 8, 6, 7, 0.6)) * band)[..., None]
    image = stars(image, 11, 3800, 1.4)
    planet, distance = disc(0.8, 1.02, 640)
    shade = smooth(-560, 760, ((X - 0.8) * W) * -0.75 + ((Y - 1.02) * H) * -0.85)
    texture = noise(305, 3, 30, 6)
    surface = mix(np.broadcast_to(rgb("0b3b3f"), image.shape), "3fae8e", smooth(0.35, 0.68, texture))
    surface = surface * (0.03 + 1.05 * shade ** 1.6)[..., None]
    image = mix(image, surface, planet)
    image = light(image, "7ff0d0", np.exp(-np.abs(distance - 640) / 15) * shade ** 2 * 0.8)
    return light(image, "3fd0b0", np.exp(-np.clip(distance - 640, 0, None) / 70) * (distance > 640) * shade ** 2 * 0.4)


def silk():
    image = gradient([(0, "0b1030"), (0.5, "1c2a6b"), (1, "0a0e28")])
    for i in range(17):
        t = i / 16
        color = rgb("2b6cff") * (1 - t) + rgb("d058e8") * t if t < 0.6 else rgb("b052ea") * (1 - t) / 0.4 + rgb("ff8a6b") * (t - 0.6) / 0.4
        middle = 0.68 - 0.3 * t + 0.17 * np.sin(X * 3.4 + 0.5 + t * 1.7) + 0.07 * np.sin(X * 6.9 + 2.3 * t)
        thick = 0.05 + 0.055 * np.abs(np.sin(X * 2.3 + t * 2.6))
        d = (Y - middle) / thick
        sheet = smooth(-0.02, 0.05, d) * np.exp(-np.clip(d, 0, None) * 1.15)
        image = image + (color - image) * (sheet * 0.36)[..., None]
        image = light(image, "ffffff", np.exp(-np.abs(d) * 26) * 0.17)
    return image


def night():
    image = gradient([(0, "14181d"), (0.55, "1a2127"), (1, "101418")])
    _, distance = disc(0.5, 0.46, 1)
    image = light(image, "2f6b52", np.exp(-(distance / 620) ** 2) * 0.55)
    layer = Image.new("L", (W * 2, H * 2))
    draw = ImageDraw.Draw(layer)
    cx, cy, s, w = W, int(H * 0.92), 210, 78
    draw.polygon([(cx - s, cy + s), (cx - s, cy - s), (cx - s + w, cy - s), (cx - s + w, cy + s)], fill=255)
    draw.polygon([(cx + s - w, cy + s), (cx + s - w, cy - s), (cx + s, cy - s), (cx + s, cy + s)], fill=255)
    draw.polygon([(cx - s, cy - s), (cx - s + w * 1.25, cy - s), (cx + s, cy + s), (cx + s - w * 1.25, cy + s)], fill=255)
    small = layer.resize((W, H), Image.LANCZOS)
    glow = np.asarray(small.filter(ImageFilter.GaussianBlur(38)), np.float32) / 255
    image = light(image, "4fd08a", glow * 0.5)
    shine = mix(np.broadcast_to(rgb("3fae6e"), image.shape), "a8e08a", np.broadcast_to(smooth(0.54, 0.38, Y - (X - 0.5) * 0.5), (H, W)))
    return mix(image, shine, np.asarray(small, np.float32) / 255)


SCENES = {"montagnes": mountains, "aurore": aurora, "ocean": ocean, "foret": forest,
          "dunes": dunes, "espace": space, "soie": silk, "nuit": night}


def render(job):
    name, folder = job
    image = np.clip(SCENES[name](), 0, 1)
    # A touch of grain: without it, large gradients show stripes on many screens.
    grain = np.random.default_rng(1).normal(0, 0.0045, (H, W, 1)).astype(np.float32)
    picture = Image.fromarray((np.clip(image + grain, 0, 1) * 255 + 0.5).astype(np.uint8))
    picture.save(Path(folder) / f"nexora-{name}.jpg", quality=88, optimize=True, progressive=True)


if __name__ == "__main__":
    target = sys.argv[1]
    with ProcessPoolExecutor(4) as pool:
        list(pool.map(render, [(name, target) for name in (sys.argv[2:] or SCENES)]))
