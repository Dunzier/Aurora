#!/usr/bin/env python3
"""Generates ibl.glb, the image-based-lighting acceptance fixture.

The scene is a dark grey floor and three floating unit spheres showing the
metallic-roughness range: chrome, rough metal, and a red dielectric. It carries
an authored camera but no lights, so the loader's synthesized key light supplies
direct light and shadows while the fixture is paired with `ibl-sky.hdr` to
supply image-based light. The Environment's sun reflects in the chrome sphere
and lights the floor; the spheres float far enough above the floor that their
shadows fall clear of their silhouettes and can be sampled on screen.

The camera looks down the -Z axis from just above the sphere centres, pitched
down by about 12 degrees, so the top corners of a 3:2 view show sky while the
lower half shows lit floor and the shadows below the spheres.

Run it from anywhere:

    python assets/fixtures/generate_ibl.py [output.glb]

The fixture is deterministic: the same script produces the same bytes. It uses
only the Python standard library.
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

FLOOR_HALF_EXTENT = 20.0
SPHERE_RADIUS = 1.0
# The spheres float with their centres two units above the floor, so their
# key-light shadows land on the floor below and behind them rather than behind
# their own silhouettes.
SPHERE_CENTRES = [
    (-2.8, 2.0, 0.0),
    (0.0, 2.0, 0.0),
    (2.8, 2.0, 0.0),
]
SPHERE_SLICES = 64
SPHERE_STACKS = 32

CAMERA_POSITION = (0.0, 2.6, 7.6)
CAMERA_TARGET = (0.0, 1.0, 0.0)
CAMERA_YFOV = math.radians(45.0)

FLOOR_MATERIAL = {
    "name": "Floor",
    "pbrMetallicRoughness": {
        "baseColorFactor": [0.15, 0.15, 0.15, 1.0],
        "metallicFactor": 0.0,
        "roughnessFactor": 0.9,
    },
}
CHROME_MATERIAL = {
    "name": "Chrome",
    "pbrMetallicRoughness": {
        "baseColorFactor": [0.95, 0.95, 0.95, 1.0],
        "metallicFactor": 1.0,
        "roughnessFactor": 0.1,
    },
}
ROUGH_METAL_MATERIAL = {
    "name": "RoughMetal",
    "pbrMetallicRoughness": {
        "baseColorFactor": [0.3, 0.3, 0.3, 1.0],
        "metallicFactor": 1.0,
        "roughnessFactor": 0.95,
    },
}
RED_DIELECTRIC_MATERIAL = {
    "name": "RedDielectric",
    "pbrMetallicRoughness": {
        "baseColorFactor": [0.62, 0.04, 0.04, 1.0],
        "metallicFactor": 0.0,
        "roughnessFactor": 0.28,
    },
}
MATERIALS = [
    FLOOR_MATERIAL,
    CHROME_MATERIAL,
    ROUGH_METAL_MATERIAL,
    RED_DIELECTRIC_MATERIAL,
]


def normalize(vector):
    length = math.sqrt(sum(component * component for component in vector))
    return tuple(component / length for component in vector)


def floor_quad(half_extent):
    """Four corners of an XZ quad, counter-clockwise seen from above."""
    return [
        (-half_extent, 0.0, half_extent),
        (half_extent, 0.0, half_extent),
        (half_extent, 0.0, -half_extent),
        (-half_extent, 0.0, -half_extent),
    ]


def sphere_geometry(radius, slices, stacks):
    """A UV sphere centred at the origin with outward unit normals.

    Vertices are duplicated along the seam and at the poles for simple,
    non-wrapped indices. The quads at the poles contribute one triangle each,
    so the mesh has no degenerate triangles.
    """
    positions = []
    normals = []
    for stack in range(stacks + 1):
        phi = math.pi * stack / stacks
        y = math.cos(phi)
        ring = math.sin(phi)
        for slice_index in range(slices + 1):
            theta = 2.0 * math.pi * slice_index / slices
            normal = (ring * math.sin(theta), y, ring * math.cos(theta))
            normals.append(normal)
            positions.append(tuple(component * radius for component in normal))

    indices = []
    for stack in range(stacks):
        for slice_index in range(slices):
            a = stack * (slices + 1) + slice_index
            b = a + 1
            d = a + slices + 1
            c = d + 1
            # The quad a-b-c-d is clockwise seen from outside, so the front
            # faces wind a-d-c and a-c-b. At the poles one of the two triangles
            # collapses onto the pole and is skipped.
            if stack < stacks - 1:
                indices.extend((a, d, c))
            if stack > 0:
                indices.extend((a, c, b))
    return positions, normals, indices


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

    def add_normals(normals):
        view = add_view(pack_floats([component for normal in normals for component in normal]),
                        ARRAY_BUFFER)
        accessors.append(
            {
                "bufferView": view,
                "componentType": FLOAT,
                "count": len(normals),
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

    floor_primitive = {
        "attributes": {
            "POSITION": add_positions(floor_quad(FLOOR_HALF_EXTENT)),
            "NORMAL": add_normals([(0.0, 1.0, 0.0)] * 4),
        },
        "indices": add_indices([0, 1, 2, 0, 2, 3]),
        "material": 0,
    }

    sphere_positions, sphere_normals, sphere_indices = sphere_geometry(
        SPHERE_RADIUS, SPHERE_SLICES, SPHERE_STACKS
    )
    sphere_position_accessor = add_positions(sphere_positions)
    sphere_normal_accessor = add_normals(sphere_normals)
    sphere_index_accessor = add_indices(sphere_indices)

    def sphere_primitive(material):
        return {
            "attributes": {
                "POSITION": sphere_position_accessor,
                "NORMAL": sphere_normal_accessor,
            },
            "indices": sphere_index_accessor,
            "material": material,
        }

    # The camera's local -Z points at the target. The camera sits on +Z, so the
    # rotation is a pitch down about +X. glTF quaternions are [x, y, z, w].
    forward = normalize(
        tuple(target - position for target, position in zip(CAMERA_TARGET, CAMERA_POSITION))
    )
    pitch = math.asin(-forward[1])
    half_pitch = pitch * 0.5
    camera_rotation = [-math.sin(half_pitch), 0.0, 0.0, math.cos(half_pitch)]

    gltf = {
        "asset": {"version": "2.0", "generator": "Aurora IBL fixture generator"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1, 2, 3, 4]}],
        "nodes": [
            {"mesh": 0, "name": "Floor"},
            {"mesh": 1, "name": "Chrome", "translation": list(SPHERE_CENTRES[0])},
            {"mesh": 2, "name": "RoughMetal", "translation": list(SPHERE_CENTRES[1])},
            {"mesh": 3, "name": "RedDielectric", "translation": list(SPHERE_CENTRES[2])},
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
            {"name": "ChromeSphere", "primitives": [sphere_primitive(1)]},
            {"name": "RoughMetalSphere", "primitives": [sphere_primitive(2)]},
            {"name": "RedDielectricSphere", "primitives": [sphere_primitive(3)]},
        ],
        "materials": MATERIALS,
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
    output = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("ibl.glb")
    output.write_bytes(build_glb())
    print(f"wrote {output}")


if __name__ == "__main__":
    main()
