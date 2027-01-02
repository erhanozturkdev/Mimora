#!/usr/bin/env python3
"""Draws the masks that come with Mimora and the empty template for the user's own.

    pip install numpy pillow
    python draw_masks.py

Writes assets/masks/*.png. Needs src/face/face_mesh_data.inc.
"""

import re
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "assets" / "masks"
SIZE = 2048  # twice the size of the result
UNIT = SIZE / 1932  # the drawings below were measured on a picture this wide

RIM = [10, 338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288, 397, 365, 379, 378, 400, 377,
       152, 148, 176, 149, 150, 136, 172, 58, 132, 93, 234, 127, 162, 21, 54, 103, 67, 109]
EYES = ([33, 246, 161, 160, 159, 158, 157, 173, 133, 155, 154, 153, 145, 144, 163, 7],
        [263, 466, 388, 387, 386, 385, 384, 398, 362, 382, 381, 380, 374, 373, 390, 249])
LIPS = [61, 185, 40, 39, 37, 0, 267, 269, 270, 409, 291, 375, 321, 405, 314, 17, 84, 181, 91, 146]


def load_mesh():
    vertices, triangles = (ROOT / "src/face/face_mesh_data.inc").read_text().split("kTriangles")
    number = r"-?\d+\.\d+"
    rows = re.findall(r"\{(" + number + "f(?:," + number + r"f){4})\}", vertices)
    values = np.array([[float(v.rstrip("f")) for v in row.split(",")] for row in rows])
    faces = np.array([[int(n) for n in row] for row in re.findall(r"\{(\d+),(\d+),(\d+)\}", triangles)])
    return values[:, :3], values[:, 3:] * SIZE, faces


SHAPE, PLACE, FACES = load_mesh()


def ring(indices, scale=1.0):
    points = PLACE[indices]
    middle = points.mean(0)
    return [tuple(p) for p in middle + (points - middle) * scale]


def at(*points, flip=False):
    return [((1932 - x if flip else x) * UNIT, y * UNIT) for x, y in points]


def save(image, name):
    """Cuts the eyes, the lips and the outline out."""
    alpha = Image.new("L", image.size, 0)
    draw = ImageDraw.Draw(alpha)
    draw.polygon(ring(RIM), fill=255)
    draw.line(ring(RIM) + ring(RIM)[:1], fill=255, width=36)
    for eye in EYES:
        draw.polygon(ring(eye, 1.12), fill=0)
    draw.polygon(ring(LIPS), fill=0)
    image = image.convert("RGBA")
    image.putalpha(alpha.filter(ImageFilter.GaussianBlur(3)))
    image.resize((SIZE // 2, SIZE // 2), Image.LANCZOS).save(OUTPUT / f"{name}.png", optimize=True)
    print(f"Wrote {OUTPUT / name}.png")


def fox():
    base = Image.new("RGB", (SIZE, SIZE), (196, 88, 30))
    draw = ImageDraw.Draw(base)
    draw.polygon(at((966, 150), (740, 330), (880, 660), (966, 940), (1052, 660), (1192, 330)),
                 fill=(150, 58, 20))
    for flip in (False, True):
        def shape(*points, fill):
            draw.polygon(at(*points, flip=flip), fill=fill)

        shape((966, 990), (870, 880), (720, 900), (560, 930), (330, 830), (0, 930), (-20, 1330),
              (260, 1680), (640, 1880), (966, 1932), fill=(238, 228, 212))
        shape((0, 700), (120, 690), (250, 830), (60, 960), (0, 960), fill=(120, 46, 18))
        shape((872, 720), (800, 640), (650, 606), (490, 630), (300, 520), (400, 730), (520, 815),
              (700, 838), (846, 815), fill=(34, 22, 18))
        shape((800, 900), (850, 1010), (700, 1210), (640, 1120), (720, 960), fill=(206, 128, 80))
    base = np.asarray(base.filter(ImageFilter.GaussianBlur(11)), float)

    # Fur: many short hairs that lie away from the nose, each a little lighter or darker.
    random = np.random.default_rng(3)
    nose = np.array(at((966, 1040))[0])
    fur = Image.fromarray(base.astype(np.uint8))
    draw = ImageDraw.Draw(fur)
    for layer, (count, length, width) in enumerate(((26000, 46, 5), (46000, 40, 3), (60000, 32, 2))):
        for x, y in random.uniform(0, SIZE, (count, 2)):
            away = np.array([x, y]) - nose
            distance = np.hypot(*away)
            if distance < 90 * UNIT:
                continue
            angle = np.arctan2(away[1] * 0.85, away[0]) + random.normal(0, 0.2)
            angle += 0.16 * np.sin(x / 90) + 0.12 * np.sin(y / 70)
            reach = length * random.uniform(0.6, 1.3) * min(1.0, 0.35 + distance / 700)
            colour = base[int(y), int(x)] * random.normal(0.80 + 0.12 * layer, 0.13)
            colour += random.normal(0, 4)
            middle = angle + random.normal(0, 0.12)
            points = [(x, y), (x + np.cos(angle) * reach / 2, y + np.sin(angle) * reach / 2),
                      (x + np.cos(angle) * reach / 2 + np.cos(middle) * reach / 2,
                       y + np.sin(angle) * reach / 2 + np.sin(middle) * reach / 2)]
            draw.line(points, fill=tuple(int(c) for c in np.clip(colour, 0, 255)), width=width)

    # A leathery nose with a damp shine, and whiskers.
    nose_shape = at((846, 1006), (900, 972), (966, 962), (1032, 972), (1086, 1006), (1062, 1090),
                    (1000, 1140), (966, 1152), (932, 1140), (870, 1090))
    area = Image.new("L", fur.size, 0)
    ImageDraw.Draw(area).polygon(nose_shape, fill=255)
    skin = np.full((SIZE, SIZE), 34.0)
    small = random.normal(0, 1, (SIZE // 7 + 1, SIZE // 7 + 1))
    pores = Image.fromarray(np.uint8(np.clip(128 + small * 50, 0, 255))).resize((SIZE, SIZE), Image.BICUBIC)
    skin += (np.asarray(pores, float) - 128) * 0.16
    leather = Image.fromarray(np.uint8(np.clip(np.stack([skin * 1.08, skin * 0.94, skin * 0.94], 2), 0, 255)))
    fur.paste(leather, mask=area.filter(ImageFilter.GaussianBlur(5)))
    draw = ImageDraw.Draw(fur)
    draw.line(at((966, 1150), (966, 1262)), fill=(48, 30, 26), width=9)
    for flip in (False, True):
        for x, y in ((720, 1165), (690, 1205), (735, 1240), (670, 1255), (640, 1175)):
            draw.ellipse([at((x, y), flip=flip)[0][0] - 6, y * UNIT - 6,
                          at((x, y), flip=flip)[0][0] + 6, y * UNIT + 6], fill=(70, 46, 36))
            steps = np.linspace(0, 1, 14)
            hair = [(x - 430 * s, y - (1195 - y) * -0.9 * s + 70 * s * s) for s in steps]
            draw.line(at(*hair, flip=flip), fill=(250, 246, 238), width=4)
    save(fur.filter(ImageFilter.GaussianBlur(0.8)), "fox")


def crystal():
    image = Image.new("RGB", (SIZE, SIZE), (70, 104, 122))
    draw = ImageDraw.Draw(image)
    random = np.random.default_rng(4)
    for face in FACES:
        depth = random.uniform(0.80, 1.06)
        colour = np.array([104, 136, 152]) * depth + random.normal(0, 2, 3)
        draw.polygon([tuple(PLACE[i]) for i in face], fill=tuple(int(c) for c in np.clip(colour, 0, 255)))
    # Clouds inside the stone, and edges that catch the light.
    clouds = np.zeros((SIZE, SIZE))
    for cells, weight in ((6, 1.0), (13, 0.6), (29, 0.35), (70, 0.2)):
        noise = Image.fromarray(np.uint8(random.uniform(0, 255, (cells, cells))))
        clouds += (np.asarray(noise.resize((SIZE, SIZE), Image.BICUBIC), float) / 255 - 0.5) * weight
    stone = np.asarray(image, float) * (1 + 0.42 * clouds[..., None]) + 18 * np.clip(clouds, 0, 1)[..., None]
    image = Image.fromarray(np.uint8(np.clip(stone, 0, 255)))
    edges = Image.new("L", image.size, 0)
    draw = ImageDraw.Draw(edges)
    for face in FACES:
        draw.line([tuple(PLACE[i]) for i in (*face, face[0])], fill=int(random.uniform(15, 70)), width=4)
    image.paste((206, 232, 242), mask=edges.filter(ImageFilter.GaussianBlur(1.5)))
    save(image, "crystal")


def template():
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    for face in FACES:
        draw.line([tuple(PLACE[i]) for i in (*face, face[0])], fill=(140, 144, 150, 120), width=2)
    for indices in (RIM, *EYES, LIPS):
        points = ring(indices)
        draw.line(points + points[:1], fill=(210, 40, 50, 255), width=6)
    image.save(OUTPUT / "template.png", optimize=True)
    print(f"Wrote {OUTPUT / 'template.png'}")


if __name__ == "__main__":
    OUTPUT.mkdir(parents=True, exist_ok=True)
    fox()
    crystal()
    template()
