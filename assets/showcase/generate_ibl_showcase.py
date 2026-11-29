#!/usr/bin/env python3
"""Generates ibl-showcase.glb, the bundled image-based-lighting Showcase.

The scene is a grey floor and four unit spheres showing the metallic-roughness
range: chrome, gold, rough metal, and a red dielectric. It carries an authored
camera but no lights: glTF core has no lighting, so Aurora synthesizes the key
light from the camera. The camera is therefore oriented so that the synthesized
light points from the sun of the bundled Environment.

The synthesis is `normalize(forward - 0.6 * up)`, where `forward` and `up` are
the camera's world axes (ADR-0007). A camera with no roll, pitched down by
`pitch`, yields a light at elevation `pitch + atan(0.6)` and at the camera's
azimuth plus 180 degrees. The bundled Environment,
environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr, has its sun at
elevation 47.9 degrees and azimuth 34.2 degrees in the image's equirectangular
frame. The Viewer's tuned Environment rotation of 34.2 degrees moves that sun
to world azimuth 0, so the camera is placed on the +Z side looking towards -Z,
pitched down by 47.9 - atan(0.6) = 16.94 degrees.

Run it from anywhere:

    python assets/showcase/generate_ibl_showcase.py [output.glb]

The Showcase is deterministic: the same script produces the same bytes. It uses
only the Python standard library and is covered by the repository's MIT
licence. See ../ATTRIBUTION.md.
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

# The Environment's sun, measured from the committed image (see ATTRIBUTION.md):
# its brightest spot is a tight patch centred at elevation 47.9 degrees and
# azimuth 34.2 degrees, where the +Z axis is at the image centre and +X at
# three quarters of its width.
ENVIRONMENT_SUN_ELEVATION_DEG = 47.9
ENVIRONMENT_SUN_AZIMUTH_DEG = 34.2

# The Viewer's tuned rotation aligns the Environment's sun with world azimuth 0;
# the camera's horizontal forward points the opposite way so the synthesized
# key light arrives from the sun.
WORLD_SUN_AZIMUTH_DEG = 0.0
CAMERA_FORWARD_AZIMUTH_DEG = WORLD_SUN_AZIMUTH_DEG + 180.0
CAMERA_PITCH_DEG = ENVIRONMENT_SUN_ELEVATION_DEG - math.degrees(math.atan(0.6))

CAMERA_TARGET = (0.0, 1.0, 0.0)
CAMERA_HORIZONTAL_DISTANCE = 7.6
CAMERA_YFOV = math.radians(45.0)

FLOOR_HALF_EXTENT = 20.0
SPHERE_RADIUS = 1.0
SPHERE_CENTERS = [
    (-3.3, SPHERE_RADIUS, 0.0),
    (-1.1, SPHERE_RADIUS, 0.0),
    (1.1, SPHERE_RADIUS, 0.0),
    (3.3, SPHERE_RADIUS, 0.0),
]
SPHERE_SLICES = 64
SPHERE_STACKS = 32

FLOOR_MATERIAL = {
    "name": "Floor",
    "pbrMetallicRoughness": {
        "baseColorFactor": [0.28, 0.28, 0.28, 1.0],
        "metallicFactor": 0.0,
        "roughnessFactor": 0.85,
    },
}
CHROME_MATERIAL = {
    "name": "Chrome",
    "pbrMetallicRoughness": {
        "baseColorFactor": [0.95, 0.95, 0.95, 1.0],
        "metallicFactor": 1.0,
        "roughnessFactor": 0.03,
    },
}
GOLD_MATERIAL = {
    "name": "Gold",
    "pbrMetallicRoughness": {
        "baseColorFactor": [1.0, 0.78, 0.34, 1.0],
        "metallicFactor": 1.0,
        "roughnessFactor": 0.18,
    },
}
ROUGH_METAL_MATERIAL = {
    "name": "RoughMetal",
    "pbrMetallicRoughness": {
        "baseColorFactor": [0.72, 0.74, 0.78, 1.0],
        "metallicFactor": 1.0,
        "roughnessFactor": 0.55,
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
    GOLD_MATERIAL,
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

    # The camera's local -Z points at the target. Yaw about +Y by `yaw` first,
    # then pitch down by `pitch` about the local X axis. glTF quaternions are
    # stored as [x, y, z, w].
    pitch = math.radians(CAMERA_PITCH_DEG)
    yaw = math.radians(CAMERA_FORWARD_AZIMUTH_DEG) - math.pi
    half_pitch = pitch * 0.5
    half_yaw = yaw * 0.5
    camera_rotation = [
        math.cos(half_yaw) * -math.sin(half_pitch),
        math.sin(half_yaw) * math.cos(half_pitch),
        -math.sin(half_yaw) * -math.sin(half_pitch),
        math.cos(half_yaw) * math.cos(half_pitch),
    ]
    forward_azimuth = math.radians(CAMERA_FORWARD_AZIMUTH_DEG)
    camera_position = (
        CAMERA_TARGET[0] - CAMERA_HORIZONTAL_DISTANCE * math.sin(forward_azimuth),
        CAMERA_TARGET[1] + CAMERA_HORIZONTAL_DISTANCE * math.tan(pitch),
        CAMERA_TARGET[2] - CAMERA_HORIZONTAL_DISTANCE * math.cos(forward_azimuth),
    )

    # The synthesized light direction, for the script's own check.
    forward = normalize(
        tuple(
            target - position
            for target, position in zip(CAMERA_TARGET, camera_position)
        )
    )
    up = (
        math.sin(pitch) * math.sin(forward_azimuth),
        math.cos(pitch),
        math.sin(pitch) * math.cos(forward_azimuth),
    )
    light_direction = normalize(
        tuple(forward[axis] - 0.6 * up[axis] for axis in range(3))
    )
    sun_direction = (
        math.cos(math.radians(ENVIRONMENT_SUN_ELEVATION_DEG))
        * math.sin(math.radians(WORLD_SUN_AZIMUTH_DEG)),
        math.sin(math.radians(ENVIRONMENT_SUN_ELEVATION_DEG)),
        math.cos(math.radians(ENVIRONMENT_SUN_ELEVATION_DEG))
        * math.cos(math.radians(WORLD_SUN_AZIMUTH_DEG)),
    )
    aligned = all(
        abs(light_direction[axis] + sun_direction[axis]) < 1e-6 for axis in range(3)
    )
    if not aligned:
        raise SystemExit(
            f"the synthesized light {light_direction} does not oppose the sun {sun_direction}"
        )

    gltf = {
        "asset": {"version": "2.0", "generator": "Aurora IBL showcase generator"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1, 2, 3, 4, 5]}],
        "nodes": [
            {"mesh": 0, "name": "Floor"},
            {
                "mesh": 1,
                "name": "Chrome",
                "translation": list(SPHERE_CENTERS[0]),
            },
            {
                "mesh": 2,
                "name": "Gold",
                "translation": list(SPHERE_CENTERS[1]),
            },
            {
                "mesh": 3,
                "name": "RoughMetal",
                "translation": list(SPHERE_CENTERS[2]),
            },
            {
                "mesh": 4,
                "name": "RedDielectric",
                "translation": list(SPHERE_CENTERS[3]),
            },
            {
                "camera": 0,
                "name": "Camera",
                "translation": list(camera_position),
                "rotation": camera_rotation,
            },
        ],
        "cameras": [
            {
                "type": "perspective",
                "name": "Camera",
                "perspective": {
                    "yfov": CAMERA_YFOV,
                    "znear": 0.1,
                    "zfar": 100.0,
                },
            }
        ],
        "meshes": [
            {"name": "Floor", "primitives": [floor_primitive]},
            {"name": "ChromeSphere", "primitives": [sphere_primitive(1)]},
            {"name": "GoldSphere", "primitives": [sphere_primitive(2)]},
            {"name": "RoughMetalSphere", "primitives": [sphere_primitive(3)]},
            {"name": "RedDielectricSphere", "primitives": [sphere_primitive(4)]},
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
    output = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name(
        "ibl-showcase.glb"
    )
    output.write_bytes(build_glb())
    print(f"wrote {output}")


if __name__ == "__main__":
    main()
