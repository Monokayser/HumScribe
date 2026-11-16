#!/usr/bin/env python3
"""Draws the HumScribe icon (dark eighth note on a teal rounded square, as in the app header)
and writes plugin/Resources/icon/icon_{1024,256}.png and installer/HumScribe.ico.

    python scripts/make-icon.py

Needs only numpy. Anti-aliased by 4x supersampling of signed-distance shapes.
"""
import pathlib
import struct
import zlib

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEAL_TOP = np.array([60, 226, 192], dtype=np.float64)     # lighter
TEAL_BOTTOM = np.array([30, 184, 154], dtype=np.float64)  # darker
NOTE = np.array([16, 22, 30], dtype=np.float64)           # app background colour


def render(size: int) -> np.ndarray:
    ss = 4
    n = size * ss
    y, x = np.mgrid[0:n, 0:n].astype(np.float64)
    u = (x + 0.5) / n
    v = (y + 0.5) / n

    # Rounded square with a small margin, so the icon does not touch the edges.
    margin, radius = 0.04, 0.22
    qx = np.abs(u - 0.5) - (0.5 - margin - radius)
    qy = np.abs(v - 0.5) - (0.5 - margin - radius)
    d_box = np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - radius
    box = d_box <= 0

    # Eighth note: tilted elliptical head, stem, curved flag.
    cx, cy, ang = 0.415, 0.665, np.deg2rad(-22)
    rx, ry = 0.135, 0.098
    dx, dy = u - cx, v - cy
    ex = dx * np.cos(ang) - dy * np.sin(ang)
    ey = dx * np.sin(ang) + dy * np.cos(ang)
    head = (ex / rx) ** 2 + (ey / ry) ** 2 <= 1.0

    stem_x0, stem_x1 = 0.515, 0.565
    stem = (u >= stem_x0) & (u <= stem_x1) & (v >= 0.215) & (v <= 0.655)

    # Flag: thick quadratic Bezier from the top of the stem sweeping right and down.
    p0 = np.array([0.54, 0.235]); p1 = np.array([0.585, 0.37]); p2 = np.array([0.745, 0.43])
    t = np.linspace(0, 1, 96)
    curve = ((1 - t) ** 2)[:, None] * p0 + (2 * (1 - t) * t)[:, None] * p1 + (t ** 2)[:, None] * p2
    flag = np.zeros_like(u, dtype=bool)
    width = np.linspace(0.055, 0.022, 96)   # tapers toward the tip
    for (px, py), w in zip(curve, width):
        flag |= (u - px) ** 2 + (v - py) ** 2 <= w * w
    note = head | stem | flag

    grad = (v - margin) / (1 - 2 * margin)
    grad = np.clip(grad, 0, 1)[..., None]
    rgb = TEAL_TOP * (1 - grad) + TEAL_BOTTOM * grad
    rgb = np.where(note[..., None], NOTE, rgb)
    alpha = box.astype(np.float64)

    # Downsample (box filter) with premultiplied colour for clean edges.
    rgba = np.concatenate([rgb * alpha[..., None], alpha[..., None]], axis=-1)
    rgba = rgba.reshape(size, ss, size, ss, 4).mean(axis=(1, 3))
    a = rgba[..., 3:4]
    rgb_out = np.where(a > 0, rgba[..., :3] / np.maximum(a, 1e-9), 0)
    out = np.concatenate([rgb_out, a * 255.0], axis=-1)
    return np.clip(np.round(out), 0, 255).astype(np.uint8)


def png_bytes(img: np.ndarray) -> bytes:
    h, w, _ = img.shape
    raw = b"".join(b"\x00" + img[row].tobytes() for row in range(h))
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def ico_bytes(images) -> bytes:
    """ICO with PNG-encoded entries (supported by Windows Vista and later)."""
    header = struct.pack("<HHH", 0, 1, len(images))
    entries, data = b"", b""
    offset = 6 + 16 * len(images)
    for size, png in images:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(png), offset)
        data += png
        offset += len(png)
    return header + entries + data


def main():
    icon_dir = ROOT / "plugin" / "Resources" / "icon"
    icon_dir.mkdir(parents=True, exist_ok=True)
    for size in (1024, 256):
        (icon_dir / f"icon_{size}.png").write_bytes(png_bytes(render(size)))
    ico = ico_bytes([(s, png_bytes(render(s))) for s in (256, 64, 48, 32, 24, 16)])
    (ROOT / "installer" / "HumScribe.ico").write_bytes(ico)
    print("wrote", icon_dir / "icon_1024.png", icon_dir / "icon_256.png", ROOT / "installer" / "HumScribe.ico")


if __name__ == "__main__":
    main()
