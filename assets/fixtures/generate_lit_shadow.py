#!/usr/bin/env python3
"""Generates lit-shadow.glb, the lit-and-shadowed acceptance fixture.

The scene is a large red floor, a raised red plate, and an authored camera
looking down at the origin. It carries no lights, so the loader's synthesized
key light lights the floor and the plate casts the shadow the acceptance
drivers sample. The camera is placed so the illuminated floor fills the lower
half of a 3:2 view and the plate's shadow lands in a predictable band.

Run it from anywhere:

    python assets/fixtures/generate_lit_shadow.py [output.glb]

The fixture is deterministic: the same script produces the same bytes.
It uses only the Python standard library.
"""

import json
import math
import struct
import sys
from pathlib import Path

FLOAT = 5126
UNSIGNED_SHORT = 5123
ARRAY_BUFFER = 34962
ELEMENT_ARRAY_BUFFER = 34963

FLOOR_HALF_EXTENT = 8.0
OCCLUDER_HALF_EXTENT = 1.0
OCCLUDER_HEIGHT = 2.0
CAMERA_POSITION = (0.0, 3.0, 6.0)
CAMERA_TARGET = (0.0, 0.0, 0.0)
CAMERA_YFOV = math.radians(45.0)

RED_MATERIAL = {
    "name": "Red",
    "pbrMetallicRoughness": {
        "baseColorFactor": [1.0, 0.0, 0.0, 1.0],
        "metallicFactor": 0.0,
        "roughnessFactor": 0.9,
    },
}


def normalize(vector):
    length = math.sqrt(sum(component * component for component in vector))
    return tuple(component / length for component in vector)


def quad(half_extent, height):
    """Four corners of an XZ quad, counter-clockwise seen from above."""
    return [
        (-half_extent, height, half_extent),
        (half_extent, height, half_extent),
        (half_extent, height, -half_extent),
        (-half_extent, height, -half_extent),
    ]


def pack_floats(values):
    return struct.pack("<" + "f" * len(values), *values)


def pack_indices(indices):
    return struct.pack("<" + "H" * len(indices), *indices)


def build_glb():
    binary = bytearray()
    buffer_views = []
    accessors = []

    def add_view(data, target):
        offset = len(binary)
        binary.extend(data)
        binary.extend(b"\x00" * (-len(binary) % 4))
        buffer_views.append(
            {"buffer": 0, "byteOffset": offset, "byteLength": len(data), "target": target}
        )
        return len(buffer_views) - 1

    def add_positions(positions):
        view = add_view(pack_floats([component for point in positions for component in point]),
                        ARRAY_BUFFER)
        accessors.append(
            {
                "bufferView": view,
                "componentType": FLOAT,
                "count": len(positions),
                "type": "VEC3",
                "min": [min(point[axis] for point in positions) for axis in range(3)],
                "max": [max(point[axis] for point in positions) for axis in range(3)],
            }
        )
        return len(accessors) - 1

    def add_normals(count):
        view = add_view(pack_floats([0.0, 1.0, 0.0] * count), ARRAY_BUFFER)
        accessors.append(
            {
                "bufferView": view,
                "componentType": FLOAT,
                "count": count,
                "type": "VEC3",
            }
        )
        return len(accessors) - 1

    def add_indices(indices):
        view = add_view(pack_indices(indices), ELEMENT_ARRAY_BUFFER)
        accessors.append(
            {
                "bufferView": view,
                "componentType": UNSIGNED_SHORT,
                "count": len(indices),
                "type": "SCALAR",
            }
        )
        return len(accessors) - 1

    quad_indices = [0, 1, 2, 0, 2, 3]

    def quad_primitive(half_extent):
        return {
            "attributes": {
                "POSITION": add_positions(quad(half_extent, 0.0)),
                "NORMAL": add_normals(4),
            },
            "indices": add_indices(quad_indices),
            "material": 0,
        }

    floor_primitive = quad_primitive(FLOOR_HALF_EXTENT)
    occluder_primitive = quad_primitive(OCCLUDER_HALF_EXTENT)

    # The camera's local -Z points at the target; the rotation is about X.
    forward = normalize(
        tuple(target - position for target, position in zip(CAMERA_TARGET, CAMERA_POSITION))
    )
    half_angle = math.asin(-forward[1]) * 0.5
    camera_rotation = [-math.sin(half_angle), 0.0, 0.0, math.cos(half_angle)]

    gltf = {
        "asset": {"version": "2.0", "generator": "Aurora lit-shadow fixture generator"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1, 2]}],
        "nodes": [
            {"mesh": 0, "name": "Floor"},
            {"mesh": 1, "name": "Occluder", "translation": [0.0, OCCLUDER_HEIGHT, 0.0]},
            {
                "camera": 0,
                "name": "Camera",
                "translation": list(CAMERA_POSITION),
                "rotation": camera_rotation,
            },
        ],
        "cameras": [
            {
                "type": "perspective",
                "name": "Camera",
                "perspective": {"yfov": CAMERA_YFOV, "znear": 0.1, "zfar": 100.0},
            }
        ],
        "meshes": [
            {"name": "Floor", "primitives": [floor_primitive]},
            {"name": "Occluder", "primitives": [occluder_primitive]},
        ],
        "materials": [RED_MATERIAL],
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
    output = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("lit-shadow.glb")
    output.write_bytes(build_glb())
    print(f"wrote {output}")


if __name__ == "__main__":
    main()
