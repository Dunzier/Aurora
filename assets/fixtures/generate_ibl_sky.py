#!/usr/bin/env python3
"""Generates ibl-sky.hdr, the equirectangular sky fixture.

The image is 64x32 pixels in the standard Radiance -Y/+X layout and uses
new-style RLE scanlines. Pixels map to directions with the engine's
equirectangular convention: u spans longitude -180..+180 degrees (the image
centre is +Z and u = 0.75 is +X), and v spans latitude +90..-90 degrees from
the top row down. The upper hemisphere is a blue gradient, the lower hemisphere
is dark ground, and a warm bright lobe sits at azimuth 0 (+Z), 30 degrees above
the horizon, centred on u = 0.5 and v = 1/3.

The values use only IEEE arithmetic (plus frexp and sqrt, which are exactly
defined), so the same script produces the same bytes on every platform. It
uses only the Python standard library.

Run it from anywhere:

    python assets/fixtures/generate_ibl_sky.py [output.hdr]
"""

import math
import sys
from pathlib import Path

WIDTH = 64
HEIGHT = 32

SKY_ZENITH = (0.03, 0.08, 0.35)
SKY_HORIZON = (0.15, 0.35, 0.9)
GROUND = (0.02, 0.02, 0.02)

LOBE_CENTRE_U = 0.5
LOBE_CENTRE_V = 1.0 / 3.0
LOBE_U_RADIUS = 12.0 / 360.0
LOBE_V_RADIUS = 12.0 / 180.0
LOBE_RADIANCE = (60.0, 55.0, 45.0)


def lobe_falloff(u, v):
    """1 at the lobe centre, 0 at its angular radius, smooth in between."""
    du = (u - LOBE_CENTRE_U) / LOBE_U_RADIUS
    dv = (v - LOBE_CENTRE_V) / LOBE_V_RADIUS
    distance = math.sqrt(du * du + dv * dv)
    if distance >= 1.0:
        return 0.0
    remaining = 1.0 - distance
    return remaining * remaining


def radiance(u, v):
    if v >= 0.5:
        base = GROUND
    else:
        # Linear blue gradient from the horizon up to the zenith.
        height = (0.5 - v) * 2.0
        base = tuple(
            horizon + (zenith - horizon) * height
            for horizon, zenith in zip(SKY_HORIZON, SKY_ZENITH)
        )
    falloff = lobe_falloff(u, v)
    return tuple(value + lobe * falloff for value, lobe in zip(base, LOBE_RADIANCE))


def encode_rgbe(red, green, blue):
    """Radiance's shared-exponent encoding; see setcolr() in Radiance."""
    maximum = max(red, green, blue)
    if maximum < 1e-32:
        return bytes((0, 0, 0, 0))
    mantissa, exponent = math.frexp(maximum)
    scale = mantissa * 256.0 / maximum
    return bytes((int(red * scale), int(green * scale), int(blue * scale), exponent + 128))


def repeat_length(values, index):
    """One RLE run starting at `index`, capped at the 127 the format allows."""
    run = 1
    count = len(values)
    while index + run < count and values[index + run] == values[index] and run < 127:
        run += 1
    return run


def encode_plane(values):
    """New-style RLE for one channel plane: repeats of 4+ and literal runs."""
    output = bytearray()
    index = 0
    count = len(values)
    while index < count:
        run = repeat_length(values, index)
        if run >= 4:
            output.append(128 + run)
            output.append(values[index])
            index += run
            continue
        start = index
        while index < count and index - start < 128:
            # End a literal run where a repeatable run begins.
            if index - start > 0 and repeat_length(values, index) >= 4:
                break
            index += 1
        output.append(index - start)
        output.extend(values[start:index])
    return bytes(output)


def encode_scanline(pixels):
    assert 8 <= WIDTH <= 32767
    assert len(pixels) == WIDTH
    planes = [bytearray() for _ in range(4)]
    for pixel in pixels:
        for plane, value in zip(planes, pixel):
            plane.append(value)
    output = bytearray((2, 2, (WIDTH >> 8) & 0xFF, WIDTH & 0xFF))
    for plane in planes:
        output.extend(encode_plane(plane))
    return bytes(output)


def build_hdr():
    pixels = []
    for y in range(HEIGHT):
        for x in range(WIDTH):
            u = (x + 0.5) / WIDTH
            v = (y + 0.5) / HEIGHT
            pixels.append(encode_rgbe(*radiance(u, v)))

    header = (
        "#?RADIANCE\n"
        "# Aurora generated IBL sky fixture\n"
        "FORMAT=32-bit_rle_rgbe\n"
        "EXPOSURE=1.0\n"
        "\n"
        f"-Y {HEIGHT} +X {WIDTH}\n"
    ).encode("ascii")
    scanlines = b"".join(
        encode_scanline(pixels[row * WIDTH : (row + 1) * WIDTH]) for row in range(HEIGHT)
    )
    return header + scanlines


def main():
    output = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("ibl-sky.hdr")
    output.write_bytes(build_hdr())
    print(f"wrote {output}")


if __name__ == "__main__":
    main()
