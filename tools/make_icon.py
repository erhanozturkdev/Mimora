"""Draws the icon of Mimora and saves it as src/ui/mimora.ico.

A hood with nobody in it: only the eyes are seen. Needs Pillow. The opening of the program draws
the same figure, see src/ui/opening.cpp. Run it again only after changing the drawing.
"""

import io
import struct
from pathlib import Path

from PIL import Image, ImageDraw

UNITS = 16  # the side of the square in the coordinates below
FULL = 2048
SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)

# As in src/ui/style.h.
GROUND = "#0b0b0c"
CLOTH = "#fbeedd"
EYES = "#2bd598"

HOOD = [(8, 0), (14, 5), (16, 16), (12, 13), (8, 16), (4, 13), (0, 16), (2, 5)]
FACE = [(8, 2.6), (12.4, 6.6), (11.4, 11), (8, 13.2), (4.6, 11), (3.6, 6.6)]
EYE = [(5, 6.6), (7.4, 7.6), (7.4, 10.4), (5.4, 9.4)]


def draw():
    image = Image.new("RGB", (FULL, FULL), GROUND)
    pen = ImageDraw.Draw(image)
    other = [(UNITS - x, y) for x, y in EYE]
    for points, colour in ((HOOD, CLOTH), (FACE, GROUND), (EYE, EYES), (other, EYES)):
        pen.polygon([(x * FULL / UNITS, y * FULL / UNITS) for x, y in points], fill=colour)
    return image


def main():
    large = draw()
    pictures = []
    for size in SIZES:
        data = io.BytesIO()
        large.resize((size, size), Image.LANCZOS).convert("RGBA").save(data, "PNG")
        pictures.append(data.getvalue())
    offset = 6 + 16 * len(SIZES)
    file = struct.pack("<HHH", 0, 1, len(SIZES))
    for size, data in zip(SIZES, pictures):
        file += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    target = Path(__file__).resolve().parent.parent / "src/ui/mimora.ico"
    target.write_bytes(file + b"".join(pictures))


if __name__ == "__main__":
    main()
