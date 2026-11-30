#!/usr/bin/env python3
"""Procedural asset generator for Tungsten Engine (audio WAV, glTF 2.0 GLB, Radiance HDR)."""

import json
import math
import os
import struct
import zlib
from pathlib import Path


def ensure_dir(path: Path) -> None:
    path.mkdir(parents=True, exist_ok=True)


# ---------------------------------------------------------------------------
# WAV Audio Synthesis (44.1 kHz, 16-bit mono PCM)
# ---------------------------------------------------------------------------

SAMPLE_RATE = 44100


def write_wav_mono_16(path: Path, samples: list[float]) -> None:
    ensure_dir(path.parent)
    pcm = bytearray()
    for s in samples:
        clamped = max(-1.0, min(1.0, s))
        pcm.extend(struct.pack("<h", int(round(clamped * 32767.0))))

    data_size = len(pcm)
    riff_size = 36 + data_size
    header = struct.pack(
        "<4sI4s4sIHHIIHH4sI",
        b"RIFF",
        riff_size,
        b"WAVE",
        b"fmt ",
        16,          # PCM chunk size
        1,           # AudioFormat = PCM
        1,           # NumChannels = 1
        SAMPLE_RATE, # SampleRate
        SAMPLE_RATE * 2,
        2,           # BlockAlign
        16,          # BitsPerSample
        b"data",
        data_size,
    )
    path.write_bytes(header + bytes(pcm))


def gen_ambient_beacon(out_dir: Path) -> None:
    # Seamless 4.0 second looping warm harmonic synth pad (frequencies multiples of 0.25 Hz)
    duration = 4.0
    n = int(SAMPLE_RATE * duration)
    samples = []
    # Base frequencies chosen to be integer multiples of 0.25 Hz for phase-exact looping
    harmonics = [
        (110.0, 0.30, 0.25),  # A2
        (165.0, 0.20, 0.50),  # E3
        (220.0, 0.18, 0.75),  # A3
        (277.25, 0.12, 0.25), # ~C#4 (exact 0.25 Hz multiple)
        (330.0, 0.10, 0.50),  # E4
        (440.0, 0.06, 1.00),  # A4 shimmer
    ]
    for i in range(n):
        t = i / SAMPLE_RATE
        val = 0.0
        for freq, amp, lfo_hz in harmonics:
            lfo = 0.75 + 0.25 * math.sin(2.0 * math.pi * lfo_hz * t)
            val += amp * lfo * math.sin(2.0 * math.pi * freq * t)
        samples.append(val * 0.45)
    write_wav_mono_16(out_dir / "ambient_beacon.wav", samples)


def gen_impact_wood(out_dir: Path) -> None:
    duration = 0.28
    n = int(SAMPLE_RATE * duration)
    samples = []
    # Deterministic pseudo-random PRNG for transient knock
    seed = 1234567
    for i in range(n):
        t = i / SAMPLE_RATE
        seed = (1664525 * seed + 1013904223) & 0xFFFFFFFF
        noise = ((seed / 0xFFFFFFFF) * 2.0 - 1.0)
        # Pitch drops slightly over first 30 ms
        f1 = 155.0 + 95.0 * math.exp(-t * 45.0)
        f2 = 310.0 + 120.0 * math.exp(-t * 55.0)
        body = 0.65 * math.sin(2.0 * math.pi * f1 * t) * math.exp(-t * 18.0)
        knock = 0.35 * math.sin(2.0 * math.pi * f2 * t) * math.exp(-t * 32.0)
        crack = 0.45 * noise * math.exp(-t * 95.0)
        env = min(1.0, t / 0.002)
        samples.append((body + knock + crack) * env * 0.85)
    write_wav_mono_16(out_dir / "impact_wood.wav", samples)


def gen_impact_metal(out_dir: Path) -> None:
    duration = 0.55
    n = int(SAMPLE_RATE * duration)
    samples = []
    modes = [
        (520.0, 0.35, 11.0),
        (890.0, 0.28, 9.5),
        (1340.0, 0.22, 13.0),
        (2110.0, 0.14, 18.0),
        (3180.0, 0.08, 25.0),
    ]
    for i in range(n):
        t = i / SAMPLE_RATE
        env = min(1.0, t / 0.0015)
        val = 0.0
        for freq, amp, decay in modes:
            val += amp * math.sin(2.0 * math.pi * freq * t) * math.exp(-t * decay)
        samples.append(val * env * 0.75)
    write_wav_mono_16(out_dir / "impact_metal.wav", samples)


def gen_jump(out_dir: Path) -> None:
    duration = 0.22
    n = int(SAMPLE_RATE * duration)
    samples = []
    phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        u = t / duration
        freq = 180.0 + 360.0 * (u ** 1.3)
        phase += 2.0 * math.pi * freq / SAMPLE_RATE
        env = math.sin(math.pi * u) ** 0.7
        val = (0.7 * math.sin(phase) + 0.2 * math.sin(2.0 * phase)) * env
        samples.append(val * 0.55)
    write_wav_mono_16(out_dir / "jump.wav", samples)


def gen_shoot(out_dir: Path) -> None:
    duration = 0.20
    n = int(SAMPLE_RATE * duration)
    samples = []
    seed = 9876543
    phase = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        seed = (1664525 * seed + 1013904223) & 0xFFFFFFFF
        noise = ((seed / 0xFFFFFFFF) * 2.0 - 1.0)
        freq = 90.0 + 280.0 * math.exp(-t * 36.0)
        phase += 2.0 * math.pi * freq / SAMPLE_RATE
        punch = 0.75 * math.sin(phase) * math.exp(-t * 20.0)
        air = 0.45 * noise * math.exp(-t * 50.0)
        env = min(1.0, t / 0.001)
        samples.append((punch + air) * env * 0.8)
    write_wav_mono_16(out_dir / "shoot.wav", samples)


def gen_pickup(out_dir: Path) -> None:
    duration = 0.30
    n = int(SAMPLE_RATE * duration)
    samples = []
    for i in range(n):
        t = i / SAMPLE_RATE
        env = min(1.0, t / 0.005) * math.exp(-t * 10.0)
        # Pleasant two-note rising fifth chime (C5 -> G5)
        s1 = 0.5 * math.sin(2.0 * math.pi * 523.25 * t) * math.exp(-t * 12.0)
        s2 = 0.5 * math.sin(2.0 * math.pi * 783.99 * max(0.0, t - 0.06)) * (1.0 if t >= 0.06 else 0.0)
        samples.append((s1 + s2) * env * 0.7)
    write_wav_mono_16(out_dir / "pickup.wav", samples)


# ---------------------------------------------------------------------------
# Minimal Pure-Python PNG Encoder (RGBA 8-bit)
# ---------------------------------------------------------------------------

def png_chunk(chunk_type: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(chunk_type + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + chunk_type + data + struct.pack(">I", crc)


def encode_png_rgba(width: int, height: int, pixels_rgba: bytes) -> bytes:
    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)  # Filter type 0 (None)
        raw.extend(pixels_rgba[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)  # 8-bit RGBA
    compressed = zlib.compress(bytes(raw), level=6)
    return (
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", ihdr)
        + png_chunk(b"IDAT", compressed)
        + png_chunk(b"IEND", b"")
    )


def make_wood_crate_texture(size: int = 256) -> bytes:
    pixels = bytearray(size * size * 4)
    for y in range(size):
        v = y / (size - 1)
        for x in range(size):
            u = x / (size - 1)
            # Outer wooden frame border
            border = (u < 0.11 or u > 0.89 or v < 0.11 or v > 0.89)
            # Diagonal cross brace
            diag = abs(u - v) < 0.075
            # Plank seams
            plank_idx = int(v * 5.0)
            plank_seam = abs((v * 5.0) - round(v * 5.0)) < 0.04 and not border and not diag

            # Procedural wood grain
            grain = 0.5 + 0.5 * math.sin(u * 42.0 + 2.5 * math.sin(v * 14.0 + plank_idx * 1.7))
            fine = 0.5 + 0.5 * math.sin(u * 130.0 + v * 12.0)

            if border or diag:
                base_r, base_g, base_b = 148, 102, 58
                tone = 0.85 + 0.15 * grain + 0.05 * fine
            else:
                # Alternate plank tint slightly
                tint = (plank_idx % 3 - 1) * 10
                base_r, base_g, base_b = 184 + tint, 134 + tint // 2, 78 + tint // 3
                tone = 0.82 + 0.18 * grain + 0.06 * fine

            if plank_seam:
                tone *= 0.42

            # Subtle corner nail rivets
            r = max(0, min(255, int(base_r * tone)))
            g = max(0, min(255, int(base_g * tone)))
            b = max(0, min(255, int(base_b * tone)))

            for nx, ny in [(0.055, 0.055), (0.945, 0.055), (0.055, 0.945), (0.945, 0.945)]:
                if (u - nx) ** 2 + (v - ny) ** 2 < 0.02 ** 2:
                    r, g, b = 70, 74, 80

            idx = (y * size + x) * 4
            pixels[idx : idx + 4] = bytes((r, g, b, 255))
    return encode_png_rgba(size, size, bytes(pixels))


def make_stone_texture(size: int = 128) -> bytes:
    pixels = bytearray(size * size * 4)
    for y in range(size):
        v = y / (size - 1)
        for x in range(size):
            u = x / (size - 1)
            wave = (
                math.sin(u * 18.0 + v * 11.0)
                + 0.5 * math.cos(u * 37.0 - v * 29.0)
                + 0.25 * math.sin(u * 71.0 + v * 63.0)
            ) / 1.75
            shade = int(135 + 32 * wave)
            r = max(0, min(255, shade + 4))
            g = max(0, min(255, shade + 6))
            b = max(0, min(255, shade + 12))
            idx = (y * size + x) * 4
            pixels[idx : idx + 4] = bytes((r, g, b, 255))
    return encode_png_rgba(size, size, bytes(pixels))


def make_crystal_texture(size: int = 128) -> bytes:
    pixels = bytearray(size * size * 4)
    for y in range(size):
        v = y / (size - 1)
        for x in range(size):
            u = x / (size - 1)
            glow = 0.7 + 0.3 * math.sin(u * 12.0) * math.cos(v * 12.0)
            r = int(40 + 40 * glow)
            g = int(170 + 75 * glow)
            b = int(230 + 25 * glow)
            idx = (y * size + x) * 4
            pixels[idx : idx + 4] = bytes((r, g, b, 255))
    return encode_png_rgba(size, size, bytes(pixels))


# ---------------------------------------------------------------------------
# Mesh Builders (Positions, Normals, UVs, Indices)
# ---------------------------------------------------------------------------

def build_box_mesh(hx: float, hy: float, hz: float):
    # 24 vertices (4 per face), 36 indices, outward normals, valid UVs
    faces = [
        # +Z
        ((0, 0, 1), [(-hx, -hy, hz), (hx, -hy, hz), (hx, hy, hz), (-hx, hy, hz)]),
        # -Z
        ((0, 0, -1), [(hx, -hy, -hz), (-hx, -hy, -hz), (-hx, hy, -hz), (hx, hy, -hz)]),
        # +X
        ((1, 0, 0), [(hx, -hy, hz), (hx, -hy, -hz), (hx, hy, -hz), (hx, hy, hz)]),
        # -X
        ((-1, 0, 0), [(-hx, -hy, -hz), (-hx, -hy, hz), (-hx, hy, hz), (-hx, hy, -hz)]),
        # +Y
        ((0, 1, 0), [(-hx, hy, hz), (hx, hy, hz), (hx, hy, -hz), (-hx, hy, -hz)]),
        # -Y
        ((0, -1, 0), [(-hx, -hy, -hz), (hx, -hy, -hz), (hx, -hy, hz), (-hx, -hy, hz)]),
    ]
    uv_quad = [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)]
    positions = []
    normals = []
    uvs = []
    indices = []
    for nrm, corners in faces:
        base = len(positions)
        for p, uv in zip(corners, uv_quad):
            positions.append(p)
            normals.append(nrm)
            uvs.append(uv)
        indices.extend([base, base + 1, base + 2, base, base + 2, base + 3])
    return positions, normals, uvs, indices


def build_torus_mesh(major_r: float, minor_r: float, major_seg: int = 32, minor_seg: int = 16):
    positions = []
    normals = []
    uvs = []
    indices = []
    for i in range(major_seg + 1):
        u = i / major_seg
        theta = u * 2.0 * math.pi
        ct, st = math.cos(theta), math.sin(theta)
        for j in range(minor_seg + 1):
            v = j / minor_seg
            phi = v * 2.0 * math.pi
            cp, sp = math.cos(phi), math.sin(phi)
            x = (major_r + minor_r * cp) * ct
            y = minor_r * sp
            z = (major_r + minor_r * cp) * st
            nx = cp * ct
            ny = sp
            nz = cp * st
            positions.append((x, y, z))
            normals.append((nx, ny, nz))
            uvs.append((u, v))
    ring = minor_seg + 1
    for i in range(major_seg):
        for j in range(minor_seg):
            a = i * ring + j
            b = (i + 1) * ring + j
            c = (i + 1) * ring + (j + 1)
            d = i * ring + (j + 1)
            indices.extend([a, d, b, b, d, c])
    return positions, normals, uvs, indices


def build_octahedron_mesh(radius_xz: float, radius_y: float):
    # Flat-shaded crystal octahedron (8 triangles, 24 vertices)
    top = (0.0, radius_y, 0.0)
    bot = (0.0, -radius_y, 0.0)
    ring = [
        (radius_xz, 0.0, 0.0),
        (0.0, 0.0, -radius_xz),
        (-radius_xz, 0.0, 0.0),
        (0.0, 0.0, radius_xz),
    ]
    tris = []
    for i in range(4):
        p1 = ring[i]
        p2 = ring[(i + 1) % 4]
        tris.append((p1, p2, top))
        tris.append((p2, p1, bot))

    positions = []
    normals = []
    uvs = []
    indices = []
    for idx, (a, b, c) in enumerate(tris):
        ux, uy, uz = b[0] - a[0], b[1] - a[1], b[2] - a[2]
        vx, vy, vz = c[0] - a[0], c[1] - a[1], c[2] - a[2]
        nx = uy * vz - uz * vy
        ny = uz * vx - ux * vz
        nz = ux * vy - uy * vx
        length = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
        nrm = (nx / length, ny / length, nz / length)
        base = len(positions)
        positions.extend([a, b, c])
        normals.extend([nrm, nrm, nrm])
        uvs.extend([(0.0, 1.0), (1.0, 1.0), (0.5, 0.0)])
        indices.extend([base, base + 1, base + 2])
    return positions, normals, uvs, indices


# ---------------------------------------------------------------------------
# GLB Writer Helper
# ---------------------------------------------------------------------------

class GlbBuilder:
    def __init__(self):
        self.bin = bytearray()
        self.buffer_views = []
        self.accessors = []
        self.images = []
        self.textures = []
        self.samplers = [
            {"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}
        ]
        self.materials = []
        self.meshes = []
        self.nodes = []

    def _align4(self):
        while len(self.bin) % 4 != 0:
            self.bin.append(0)

    def add_buffer_view(self, data: bytes, target: int | None = None) -> int:
        self._align4()
        offset = len(self.bin)
        self.bin.extend(data)
        bv = {"buffer": 0, "byteOffset": offset, "byteLength": len(data)}
        if target is not None:
            bv["target"] = target
        idx = len(self.buffer_views)
        self.buffer_views.append(bv)
        return idx

    def add_image_png(self, png_bytes: bytes, name: str) -> int:
        bv_idx = self.add_buffer_view(png_bytes, target=None)
        img_idx = len(self.images)
        self.images.append({"bufferView": bv_idx, "mimeType": "image/png", "name": name})
        tex_idx = len(self.textures)
        self.textures.append({"sampler": 0, "source": img_idx})
        return tex_idx

    def add_mesh(self, name: str, positions, normals, uvs, indices, material_idx: int) -> int:
        pos_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
        nrm_bytes = b"".join(struct.pack("<3f", *n) for n in normals)
        uv_bytes = b"".join(struct.pack("<2f", *t) for t in uvs)
        idx_bytes = b"".join(struct.pack("<H", i) for i in indices)

        bv_pos = self.add_buffer_view(pos_bytes, target=34962)
        bv_nrm = self.add_buffer_view(nrm_bytes, target=34962)
        bv_uv = self.add_buffer_view(uv_bytes, target=34962)
        bv_idx = self.add_buffer_view(idx_bytes, target=34963)

        xs = [p[0] for p in positions]
        ys = [p[1] for p in positions]
        zs = [p[2] for p in positions]

        acc_pos = len(self.accessors)
        self.accessors.append({
            "bufferView": bv_pos,
            "componentType": 5126,
            "count": len(positions),
            "type": "VEC3",
            "min": [min(xs), min(ys), min(zs)],
            "max": [max(xs), max(ys), max(zs)],
        })
        acc_nrm = len(self.accessors)
        self.accessors.append({
            "bufferView": bv_nrm,
            "componentType": 5126,
            "count": len(normals),
            "type": "VEC3",
        })
        acc_uv = len(self.accessors)
        self.accessors.append({
            "bufferView": bv_uv,
            "componentType": 5126,
            "count": len(uvs),
            "type": "VEC2",
        })
        acc_idx = len(self.accessors)
        self.accessors.append({
            "bufferView": bv_idx,
            "componentType": 5123,
            "count": len(indices),
            "type": "SCALAR",
            "min": [min(indices)],
            "max": [max(indices)],
        })

        mesh_idx = len(self.meshes)
        self.meshes.append({
            "name": name,
            "primitives": [
                {
                    "attributes": {
                        "POSITION": acc_pos,
                        "NORMAL": acc_nrm,
                        "TEXCOORD_0": acc_uv,
                    },
                    "indices": acc_idx,
                    "material": material_idx,
                    "mode": 4,
                }
            ],
        })
        return mesh_idx

    def write_glb(self, path: Path, root_nodes: list[int]) -> None:
        ensure_dir(path.parent)
        self._align4()
        gltf = {
            "asset": {"version": "2.0", "generator": "tungsten-asset-generator"},
            "scene": 0,
            "scenes": [{"nodes": root_nodes}],
            "nodes": self.nodes,
            "meshes": self.meshes,
            "materials": self.materials,
            "textures": self.textures,
            "images": self.images,
            "samplers": self.samplers,
            "accessors": self.accessors,
            "bufferViews": self.buffer_views,
            "buffers": [{"byteLength": len(self.bin)}],
        }
        if not self.textures:
            del gltf["textures"]
            del gltf["images"]
            del gltf["samplers"]

        json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
        while len(json_bytes) % 4 != 0:
            json_bytes += b" "

        bin_bytes = bytes(self.bin)
        total_len = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)

        header = struct.pack("<III", 0x46546C67, 2, total_len)
        json_chunk = struct.pack("<II", len(json_bytes), 0x4E4F534A) + json_bytes
        bin_chunk = struct.pack("<II", len(bin_bytes), 0x004E4942) + bin_bytes
        path.write_bytes(header + json_chunk + bin_chunk)


def gen_wooden_crate_glb(out_dir: Path) -> None:
    glb = GlbBuilder()
    tex_idx = glb.add_image_png(make_wood_crate_texture(256), "wood_albedo")
    glb.materials.append({
        "name": "WoodCrateMat",
        "pbrMetallicRoughness": {
            "baseColorTexture": {"index": tex_idx},
            "metallicFactor": 0.05,
            "roughnessFactor": 0.78,
        },
    })
    pos, nrm, uv, idx = build_box_mesh(0.5, 0.5, 0.5)
    mesh_idx = glb.add_mesh("WoodenCrateMesh", pos, nrm, uv, idx, 0)
    glb.nodes.append({"name": "WoodenCrate", "mesh": mesh_idx})
    glb.write_glb(out_dir / "wooden_crate.glb", [0])


def gen_beacon_monument_glb(out_dir: Path) -> None:
    glb = GlbBuilder()
    stone_tex = glb.add_image_png(make_stone_texture(128), "stone_albedo")
    crystal_tex = glb.add_image_png(make_crystal_texture(128), "crystal_albedo")

    glb.materials.append({
        "name": "StoneMat",
        "pbrMetallicRoughness": {
            "baseColorTexture": {"index": stone_tex},
            "metallicFactor": 0.05,
            "roughnessFactor": 0.85,
        },
    })
    glb.materials.append({
        "name": "BrassRingMat",
        "pbrMetallicRoughness": {
            "baseColorFactor": [0.92, 0.74, 0.36, 1.0],
            "metallicFactor": 0.92,
            "roughnessFactor": 0.24,
        },
    })
    glb.materials.append({
        "name": "CrystalMat",
        "pbrMetallicRoughness": {
            "baseColorTexture": {"index": crystal_tex},
            "metallicFactor": 0.1,
            "roughnessFactor": 0.15,
        },
        "emissiveFactor": [0.15, 0.85, 1.0],
    })

    # Pedestal base + pillar + top cap + torus ring + crystal core (multi-node hierarchy)
    m_base = glb.add_mesh("PedestalBase", *build_box_mesh(0.95, 0.20, 0.95), 0)
    m_col = glb.add_mesh("PedestalColumn", *build_box_mesh(0.55, 0.65, 0.55), 0)
    m_cap = glb.add_mesh("PedestalCap", *build_box_mesh(0.75, 0.12, 0.75), 1)
    m_ring = glb.add_mesh("BeaconRing", *build_torus_mesh(0.72, 0.08, 36, 16), 1)
    m_crystal = glb.add_mesh("BeaconCrystal", *build_octahedron_mesh(0.38, 0.65), 2)

    # Node hierarchy:
    # 0: MonumentRoot -> children [1 (Base), 2 (Column)]
    # 2: Column -> children [3 (Cap), 4 (Ring), 5 (Crystal)]
    glb.nodes = [
        {"name": "MonumentRoot", "children": [1, 2]},
        {"name": "PedestalBaseNode", "mesh": m_base, "translation": [0.0, 0.20, 0.0]},
        {"name": "PedestalColumnNode", "mesh": m_col, "translation": [0.0, 1.05, 0.0], "children": [3, 4, 5]},
        {"name": "PedestalCapNode", "mesh": m_cap, "translation": [0.0, 0.75, 0.0]},
        {"name": "BeaconRingNode", "mesh": m_ring, "translation": [0.0, 1.45, 0.0]},
        {"name": "BeaconCrystalNode", "mesh": m_crystal, "translation": [0.0, 1.85, 0.0]},
    ]
    glb.write_glb(out_dir / "beacon_monument.glb", [0])


# ---------------------------------------------------------------------------
# Radiance HDR Environment Panorama (.hdr)
# ---------------------------------------------------------------------------

def float_to_rgbe(r: float, g: float, b: float) -> tuple[int, int, int, int]:
    v = max(r, g, b)
    if v < 1e-32:
        return (0, 0, 0, 0)
    m, e = math.frexp(v)
    scale = m * 256.0 / v
    return (
        max(0, min(255, int(r * scale))),
        max(0, min(255, int(g * scale))),
        max(0, min(255, int(b * scale))),
        max(0, min(255, e + 128)),
    )


def gen_studio_sky_hdr(path: Path, width: int = 512, height: int = 256) -> None:
    ensure_dir(path.parent)
    sun_dir = (0.45, 0.68, -0.58)
    sl = math.sqrt(sum(c * c for c in sun_dir))
    sun_dir = tuple(c / sl for c in sun_dir)

    lines = [
        b"#?RADIANCE\n",
        b"FORMAT=32-bit_rle_rgbe\n\n",
        f"-Y {height} +X {width}\n".encode("ascii"),
    ]
    body = bytearray()

    for y in range(height):
        v = (y + 0.5) / height
        theta = v * math.pi  # 0 at zenith (+Y), pi at nadir (-Y)
        sin_t = math.sin(theta)
        cos_t = math.cos(theta)
        for x in range(width):
            u = (x + 0.5) / width
            phi = (u - 0.5) * 2.0 * math.pi
            dx = sin_t * math.cos(phi)
            dy = cos_t
            dz = sin_t * math.sin(phi)

            if dy >= 0.0:
                # Sky dome gradient: deep zenith blue to warm crisp horizon
                horizon = (1.0 - dy) ** 2.6
                r = 0.25 + 1.15 * horizon
                g = 0.52 + 0.95 * horizon
                b = 1.10 + 0.55 * horizon
            else:
                # Ground bounce: warm architectural concrete/sandstone
                ground_t = min(1.0, -dy * 2.0)
                r = 0.48 - 0.24 * ground_t
                g = 0.44 - 0.22 * ground_t
                b = 0.38 - 0.19 * ground_t

            # Sun disk + atmospheric aureole
            dot_sun = max(0.0, dx * sun_dir[0] + dy * sun_dir[1] + dz * sun_dir[2])
            aureole = (dot_sun ** 24) * 3.5
            disk = 18.0 if dot_sun > 0.997 else 0.0
            r += aureole * 1.1 + disk * 1.15
            g += aureole * 0.95 + disk * 1.02
            b += aureole * 0.72 + disk * 0.85

            # Soft studio rim panel opposite the sun
            dot_rim = max(0.0, -dx * 0.6 + dy * 0.35 + dz * 0.72)
            rim = (dot_rim ** 10) * 1.4
            r += rim * 0.65
            g += rim * 0.82
            b += rim * 1.10

            body.extend(float_to_rgbe(r, g, b))

    path.write_bytes(b"".join(lines) + bytes(body))


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    assets = root / "assets"
    audio_dir = assets / "audio"
    models_dir = assets / "models"
    ibl_dir = assets / "ibl"

    print("Generating WAV audio assets...")
    gen_ambient_beacon(audio_dir)
    gen_impact_wood(audio_dir)
    gen_impact_metal(audio_dir)
    gen_jump(audio_dir)
    gen_shoot(audio_dir)
    gen_pickup(audio_dir)

    print("Generating glTF 2.0 (.glb) model assets...")
    gen_wooden_crate_glb(models_dir)
    gen_beacon_monument_glb(models_dir)

    print("Generating HDR environment panorama...")
    gen_studio_sky_hdr(ibl_dir / "studio_sky.hdr")

    print("Done generating raw assets.")


if __name__ == "__main__":
    main()
