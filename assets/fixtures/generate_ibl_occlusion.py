#!/usr/bin/env python3
"""Generates ibl-occlusion.glb, the image-based-lighting acceptance fixture.

The scene is a single grey 2x2 quad in the XY plane facing an authored camera
at (0, 0, 5). Its occlusion texture is a 4x1 strip: the left half is black and
the right half white, so one screen half is fully occluded and the other is
not while every other material input and the lighting stay identical. The
scene carries no lights, so the loader's synthesized key light lights both
halves equally; an Environment adds indirect light that only the unoccluded
half receives.

Run it from anywhere:

    python assets/fixtures/generate_ibl_occlusion.py [output.glb]

The fixture is deterministic: the same script produces the same bytes. It uses
only the Python standard library, and the PNG's zlib stream uses stored DEFLATE
blocks so its bytes do not depend on the compressor version.
"""

import json
import struct
import sys
import zlib
from pathlib import Path

FLOAT = 5126
UNSIGNED_SHORT = 5123
ARRAY_BUFFER = 34962
ELEMENT_ARRAY_BUFFER = 34963

CAMERA_POSITION = (0.0, 0.0, 5.0)
CAMERA_YFOV = 0.7853981633974483  # 45 degrees

POSITIONS = [(-1.0, -1.0, 0.0), (1.0, -1.0, 0.0), (1.0, 1.0, 0.0), (-1.0, 1.0, 0.0)]
NORMALS = [(0.0, 0.0, 1.0)] * 4
UVS = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
INDICES = [0, 1, 2, 0, 2, 3]

MATERIAL = {
    "name": "Occlusion",
    "pbrMetallicRoughness": {
        "baseColorFactor": [0.8, 0.8, 0.8, 1.0],
        "metallicFactor": 0.0,
        "roughnessFactor": 1.0,
    },
    "occlusionTexture": {"index": 0, "strength": 1.0},
}


def pack_floats(values):
    return struct.pack("<" + "f" * len(values), *values)


def pack_indices(indices):
    return struct.pack("<" + "H" * len(indices), *indices)


def png_chunk(tag, data):
    return (
        struct.pack(">I", len(data))
        + tag
        + data
        + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    )


def zlib_stored(data):
    """A zlib stream of stored DEFLATE blocks, independent of zlib's encoder."""
    output = bytearray(b"\x78\x01")
    position = 0
    while position < len(data):
        block = data[position : position + 65535]
        position += len(block)
        output.append(1 if position >= len(data) else 0)
        output += struct.pack("<HH", len(block), len(block) ^ 0xFFFF)
        output += block
    output += struct.pack(">I", zlib.adler32(data) & 0xFFFFFFFF)
    return bytes(output)


def occlusion_png():
    """A 4x1 grayscale strip with two black and two white texels."""
    pixels = bytes((0, 0, 255, 255))
    raw = b"\x00" + pixels  # filter type 0 for the single scanline
    header = struct.pack(">IIBBBBB", 4, 1, 8, 0, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", header)
        + png_chunk(b"IDAT", zlib_stored(raw))
        + png_chunk(b"IEND", b"")
    )


def build_glb():
    binary = bytearray()
    buffer_views = []
    accessors = []

    def add_view(data, target=None):
        offset = len(binary)
        binary.extend(data)
        binary.extend(b"\x00" * (-len(binary) % 4))
        view = {"buffer": 0, "byteOffset": offset, "byteLength": len(data)}
        if target is not None:
            view["target"] = target
        buffer_views.append(view)
        return len(buffer_views) - 1

    def add_positions():
        view = add_view(
            pack_floats([component for point in POSITIONS for component in point]), ARRAY_BUFFER
        )
        accessors.append(
            {
                "bufferView": view,
                "componentType": FLOAT,
                "count": len(POSITIONS),
                "type": "VEC3",
                "min": [min(point[axis] for point in POSITIONS) for axis in range(3)],
                "max": [max(point[axis] for point in POSITIONS) for axis in range(3)],
            }
        )
        return len(accessors) - 1

    def add_normals():
        view = add_view(pack_floats([component for normal in NORMALS for component in normal]),
                        ARRAY_BUFFER)
        accessors.append(
            {
                "bufferView": view,
                "componentType": FLOAT,
                "count": len(NORMALS),
                "type": "VEC3",
            }
        )
        return len(accessors) - 1

    def add_uvs():
        view = add_view(pack_floats([component for uv in UVS for component in uv]), ARRAY_BUFFER)
        accessors.append(
            {
                "bufferView": view,
                "componentType": FLOAT,
                "count": len(UVS),
                "type": "VEC2",
            }
        )
        return len(accessors) - 1

    def add_indices():
        view = add_view(pack_indices(INDICES), ELEMENT_ARRAY_BUFFER)
        accessors.append(
            {
                "bufferView": view,
                "componentType": UNSIGNED_SHORT,
                "count": len(INDICES),
                "type": "SCALAR",
            }
        )
        return len(accessors) - 1

    primitive = {
        "attributes": {
            "POSITION": add_positions(),
            "NORMAL": add_normals(),
            "TEXCOORD_0": add_uvs(),
        },
        "indices": add_indices(),
        "material": 0,
    }
    image_view = add_view(occlusion_png())

    gltf = {
        "asset": {"version": "2.0", "generator": "Aurora ibl-occlusion fixture generator"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": [
            {"mesh": 0, "name": "Quad"},
            {"camera": 0, "name": "Camera", "translation": list(CAMERA_POSITION)},
        ],
        "cameras": [
            {
                "type": "perspective",
                "name": "Camera",
                "perspective": {"yfov": CAMERA_YFOV, "znear": 0.1, "zfar": 100.0},
            }
        ],
        "meshes": [{"name": "Quad", "primitives": [primitive]}],
        "materials": [MATERIAL],
        "textures": [{"source": 0, "sampler": 0}],
        "images": [{"bufferView": image_view, "mimeType": "image/png"}],
        "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
        "accessors": accessors,
        "bufferViews": buffer_views,
        "buffers": [{"byteLength": len(binary)}],
    }

    json_bytes = json.dumps(gltf, sort_keys=True, separators=(",", ":")).encode("utf-8")
    json_bytes += b" " * (-len(json_bytes) % 4)
    bin_bytes = bytes(binary)
    bin_bytes += b"\x00" * (-len(bin_bytes) % 4)
    total_length = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)
    return b"".join(
        [
            struct.pack("<III", 0x46546C67, 2, total_length),
            struct.pack("<II", len(json_bytes), 0x4E4F534A),
            json_bytes,
            struct.pack("<II", len(bin_bytes), 0x004E4942),
            bin_bytes,
        ]
    )


def main():
    output = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name(
        "ibl-occlusion.glb"
    )
    output.write_bytes(build_glb())
    print(f"wrote {output}")


if __name__ == "__main__":
    main()
