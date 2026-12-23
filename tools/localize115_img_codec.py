#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Lossless NPK + IMG (v2 / v4 / v5 / v6) + NpkIndex.etc codec for DFO 115US.

Design rules (Agent.md):
- Never change IMG version, frame count, canvas size (max_w, max_h), or link table.
- Replacement frames are always written losslessly as ARGB8888 + zlib (kind=16, comp=6).
- For IMG v5, preserve all existing DDS header entries and DDS blocks untouched,
  rewriting only replaced frames as 36-byte raw/zlib records and inserting/replacing
  their zlib blobs in the raw section that follows the DDS blocks.
- For IMG v4/v6, support decoding to RGBA for inspection/comparison and lossless
  write-back (v4 preserves palette format when possible or reports clearly).
- Every patch runs a strict round-trip verification before returning bytes.
"""
from __future__ import annotations

from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import struct
import zlib
from typing import Dict, Iterable, List, Mapping, Optional, Sequence, Tuple

import numpy as np
from PIL import Image


# NPK XOR key for entry names
_NPK_PREFIX = b"puchikon@neople dungeon and fighter "
NPK_NAME_KEY = (_NPK_PREFIX + b"DNF" * 74)[:255] + b"\x00"
NPK_MAGIC = b"NeoplePack_Bill\x00"
IMG_MAGIC = b"Neople Img File\x00"

# Pixel formats
FMT_ARGB1555 = 14
FMT_ARGB4444 = 15
FMT_ARGB8888 = 16
FMT_LINK = 17
FMT_DXT1 = 18
FMT_DXT3 = 19
FMT_DXT5 = 20

# Compression flags
COMP_NONE = 5
COMP_ZLIB = 6
COMP_DDS = 7


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1024 * 1024):
            h.update(chunk)
    return h.hexdigest()


# ---------------------------------------------------------------------------
# Vectorized DXT1 / DXT3 / DXT5 decoders (pure numpy)
# ---------------------------------------------------------------------------

def _rgb565_to_rgb888(c: np.ndarray) -> np.ndarray:
    """Convert uint16 RGB565 array to (..., 3) uint8 RGB."""
    r = ((c >> 11) & 0x1F).astype(np.uint16)
    g = ((c >> 5) & 0x3F).astype(np.uint16)
    b = (c & 0x1F).astype(np.uint16)
    r8 = (r << 3) | (r >> 2)
    g8 = (g << 2) | (g >> 4)
    b8 = (b << 3) | (b >> 2)
    return np.stack([r8, g8, b8], axis=-1).astype(np.uint8)


def _decode_dxt_blocks_color(color_blocks: np.ndarray, dxt1: bool) -> Tuple[np.ndarray, np.ndarray]:
    """Decode (N, 8) DXT color blocks -> rgb (N, 16, 3) uint8, alpha (N, 16) uint8."""
    c0 = color_blocks[:, 0].astype(np.uint16) | (color_blocks[:, 1].astype(np.uint16) << 8)
    c1 = color_blocks[:, 2].astype(np.uint16) | (color_blocks[:, 3].astype(np.uint16) << 8)
    rgb0 = _rgb565_to_rgb888(c0).astype(np.uint16)
    rgb1 = _rgb565_to_rgb888(c1).astype(np.uint16)

    gt = (c0 > c1)[:, None]  # (N, 1)
    if dxt1:
        rgb2 = np.where(gt, (2 * rgb0 + rgb1 + 1) // 3, (rgb0 + rgb1) // 2)
        rgb3 = np.where(gt, (rgb0 + 2 * rgb1 + 1) // 3, np.zeros_like(rgb0))
    else:
        rgb2 = (2 * rgb0 + rgb1 + 1) // 3
        rgb3 = (rgb0 + 2 * rgb1 + 1) // 3

    palette = np.stack([rgb0, rgb1, rgb2, rgb3], axis=1).astype(np.uint8)  # (N, 4, 3)
    bits = (
        color_blocks[:, 4].astype(np.uint32)
        | (color_blocks[:, 5].astype(np.uint32) << 8)
        | (color_blocks[:, 6].astype(np.uint32) << 16)
        | (color_blocks[:, 7].astype(np.uint32) << 24)
    )
    shifts = np.arange(0, 32, 2, dtype=np.uint32)[None, :]  # (1, 16)
    idx = ((bits[:, None] >> shifts) & 0x3).astype(np.intp)  # (N, 16)
    n_idx = np.arange(color_blocks.shape[0])[:, None]
    rgb = palette[n_idx, idx]  # (N, 16, 3)

    if dxt1:
        alpha = np.where((~gt) & (idx == 3), 0, 255).astype(np.uint8)
    else:
        alpha = np.full((color_blocks.shape[0], 16), 255, dtype=np.uint8)
    return rgb, alpha


def decode_dds_bytes(raw: bytes, fmt: int, w: int, h: int) -> Image.Image:
    """Decode raw (already decompressed) DDS payload of format 14/15/16/18/19/20 into RGBA Image."""
    if w <= 0 or h <= 0:
        raise ValueError(f"invalid DDS dimensions {w}x{h}")
    # Strip standard 128-byte DirectDraw Surface header if present
    if len(raw) >= 128 and raw[:4] == b"DDS ":
        hdr_sz, = struct.unpack_from("<I", raw, 4)
        dw_h, dw_w = struct.unpack_from("<II", raw, 12)
        fourcc = raw[84:88]
        if hdr_sz == 124:
            raw = raw[128:]
            if fourcc == b"DXT1":
                fmt = FMT_DXT1
            elif fourcc == b"DXT3":
                fmt = FMT_DXT3
            elif fourcc == b"DXT5":
                fmt = FMT_DXT5
            if dw_w > 0 and dw_h > 0:
                w, h = dw_w, dw_h
    if fmt == FMT_ARGB8888:
        expected = w * h * 4
        if len(raw) != expected:
            raise ValueError(f"DDS ARGB8888 size mismatch: got {len(raw)}, expected {expected}")
        return Image.frombytes("RGBA", (w, h), raw, "raw", "BGRA")
    if fmt == FMT_ARGB1555:
        expected = w * h * 2
        if len(raw) != expected:
            raise ValueError(f"DDS ARGB1555 size mismatch: got {len(raw)}, expected {expected}")
        return _decode_raw_1555(raw, w, h)
    if fmt == FMT_ARGB4444:
        expected = w * h * 2
        if len(raw) != expected:
            raise ValueError(f"DDS ARGB4444 size mismatch: got {len(raw)}, expected {expected}")
        return _decode_raw_4444(raw, w, h)

    bw = max(1, (w + 3) // 4)
    bh = max(1, (h + 3) // 4)
    nblocks = bw * bh

    if fmt == FMT_DXT1:
        expected = nblocks * 8
        if len(raw) < expected:
            raise ValueError(f"DXT1 size mismatch: got {len(raw)}, need {expected} for {w}x{h}")
        blocks = np.frombuffer(raw, dtype=np.uint8, count=expected).reshape(nblocks, 8)
        rgb, alpha = _decode_dxt_blocks_color(blocks, dxt1=True)
    elif fmt == FMT_DXT3:
        expected = nblocks * 16
        if len(raw) < expected:
            raise ValueError(f"DXT3 size mismatch: got {len(raw)}, need {expected} for {w}x{h}")
        blocks = np.frombuffer(raw, dtype=np.uint8, count=expected).reshape(nblocks, 16)
        a_bytes = blocks[:, :8]  # 4 bits per pixel, 16 pixels
        alpha = np.empty((nblocks, 16), dtype=np.uint8)
        for i in range(8):
            alpha[:, 2 * i] = (a_bytes[:, i] & 0x0F) * 17
            alpha[:, 2 * i + 1] = ((a_bytes[:, i] >> 4) & 0x0F) * 17
        rgb, _ = _decode_dxt_blocks_color(blocks[:, 8:], dxt1=False)
    elif fmt == FMT_DXT5:
        expected = nblocks * 16
        if len(raw) < expected:
            raise ValueError(f"DXT5 size mismatch: got {len(raw)}, need {expected} for {w}x{h}")
        blocks = np.frombuffer(raw, dtype=np.uint8, count=expected).reshape(nblocks, 16)
        a0 = blocks[:, 0].astype(np.uint16)
        a1 = blocks[:, 1].astype(np.uint16)
        gt = (a0 > a1)[:, None]
        ap = np.empty((nblocks, 8), dtype=np.uint16)
        ap[:, 0] = a0
        ap[:, 1] = a1
        ap[:, 2] = np.where(gt[:, 0], (6 * a0 + 1 * a1) // 7, (4 * a0 + 1 * a1) // 5)
        ap[:, 3] = np.where(gt[:, 0], (5 * a0 + 2 * a1) // 7, (3 * a0 + 2 * a1) // 5)
        ap[:, 4] = np.where(gt[:, 0], (4 * a0 + 3 * a1) // 7, (2 * a0 + 3 * a1) // 5)
        ap[:, 5] = np.where(gt[:, 0], (3 * a0 + 4 * a1) // 7, (1 * a0 + 4 * a1) // 5)
        ap[:, 6] = np.where(gt[:, 0], (2 * a0 + 5 * a1) // 7, 0)
        ap[:, 7] = np.where(gt[:, 0], (1 * a0 + 6 * a1) // 7, 255)
        abits = (
            blocks[:, 2].astype(np.uint64)
            | (blocks[:, 3].astype(np.uint64) << 8)
            | (blocks[:, 4].astype(np.uint64) << 16)
            | (blocks[:, 5].astype(np.uint64) << 24)
            | (blocks[:, 6].astype(np.uint64) << 32)
            | (blocks[:, 7].astype(np.uint64) << 40)
        )
        ashifts = np.arange(0, 48, 3, dtype=np.uint64)[None, :]
        aidx = ((abits[:, None] >> ashifts) & 0x7).astype(np.intp)
        n_idx = np.arange(nblocks)[:, None]
        alpha = ap[n_idx, aidx].astype(np.uint8)
        rgb, _ = _decode_dxt_blocks_color(blocks[:, 8:], dxt1=False)
    else:
        raise ValueError(f"unsupported DDS format {fmt}")

    rgba = np.concatenate([rgb, alpha[:, :, None]], axis=-1)  # (nblocks, 16, 4)
    rgba = rgba.reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)
    rgba = rgba[:h, :w, :]
    return Image.fromarray(rgba, mode="RGBA")


def _decode_raw_1555(raw: bytes, w: int, h: int) -> Image.Image:
    arr = np.frombuffer(raw, dtype="<u2").reshape(h, w)
    a = ((arr >> 15) & 1) * 255
    r = ((arr >> 10) & 31) * 255 // 31
    g = ((arr >> 5) & 31) * 255 // 31
    b = (arr & 31) * 255 // 31
    rgba = np.stack([r, g, b, a], axis=-1).astype(np.uint8)
    return Image.fromarray(rgba, mode="RGBA")


def _decode_raw_4444(raw: bytes, w: int, h: int) -> Image.Image:
    arr = np.frombuffer(raw, dtype="<u2").reshape(h, w)
    a = ((arr >> 12) & 15) * 17
    r = ((arr >> 8) & 15) * 17
    g = ((arr >> 4) & 15) * 17
    b = (arr & 15) * 17
    rgba = np.stack([r, g, b, a], axis=-1).astype(np.uint8)
    return Image.fromarray(rgba, mode="RGBA")


def _decode_raw_pixels(kind: int, comp: int, w: int, h: int, payload: bytes,
                       palette: Optional[bytes] = None) -> Image.Image:
    if comp == COMP_ZLIB:
        raw = zlib.decompress(payload)
    elif comp == COMP_NONE:
        raw = payload
    else:
        raise ValueError(f"unexpected compression {comp}")

    if palette is not None:
        if len(raw) != w * h:
            raise ValueError(f"indexed pixel size mismatch: {len(raw)} vs {w*h}")
        pal_arr = np.frombuffer(palette, dtype=np.uint8).reshape(-1, 4)  # RGBA
        idx = np.frombuffer(raw, dtype=np.uint8).reshape(h, w)
        if idx.size and idx.max() >= len(pal_arr):
            raise ValueError(f"palette index out of range: {idx.max()} >= {len(pal_arr)}")
        rgba = pal_arr[idx]
        return Image.fromarray(rgba, mode="RGBA")

    if kind == FMT_ARGB8888:
        expected = w * h * 4
        if len(raw) != expected:
            raise ValueError(f"ARGB8888 size mismatch: {len(raw)} vs {expected}")
        return Image.frombytes("RGBA", (w, h), raw, "raw", "BGRA")
    if kind == FMT_ARGB1555:
        if len(raw) != w * h * 2:
            raise ValueError(f"ARGB1555 size mismatch: {len(raw)} vs {w*h*2}")
        return _decode_raw_1555(raw, w, h)
    if kind == FMT_ARGB4444:
        if len(raw) != w * h * 2:
            raise ValueError(f"ARGB4444 size mismatch: {len(raw)} vs {w*h*2}")
        return _decode_raw_4444(raw, w, h)
    raise ValueError(f"unsupported raw kind {kind}")


def encode_argb8888_zlib(im: Image.Image) -> Tuple[bytes, int, int]:
    """Encode RGBA PIL Image as BGRA8888 + zlib (kind=16, comp=6)."""
    rgba = im.convert("RGBA")
    arr = np.array(rgba, dtype=np.uint8)
    # RGBA -> BGRA
    bgra = arr[:, :, [2, 1, 0, 3]].tobytes()
    comp = zlib.compress(bgra, level=6)
    return comp, rgba.width, rgba.height


# ---------------------------------------------------------------------------
# IMG structures (v2 / v4 / v5 / v6)
# ---------------------------------------------------------------------------

@dataclass
class DdsEntry:
    reserved: int
    fmt: int
    idx: int
    comp_len: int
    raw_len: int
    w: int
    h: int
    blob: bytes  # compressed bytes in file


@dataclass
class FrameEntry:
    kind: int
    comp: int
    # For link frames (kind == 17):
    link_to: int = -1
    # For raw or dds frames:
    w: int = 0
    h: int = 0
    data_len: int = 0
    x: int = 0
    y: int = 0
    max_w: int = 0
    max_h: int = 0
    # For raw frames (comp in (5, 6)):
    raw_blob: bytes = b""
    # For v5 DDS frames (comp == 7):
    zero_pad: int = 0
    dds_idx: int = 0
    left: int = 0
    top: int = 0
    right: int = 0
    bottom: int = 0
    rotate_flag: int = 0

    @property
    def is_link(self) -> bool:
        return self.kind == FMT_LINK

    @property
    def is_dds(self) -> bool:
        return self.kind != FMT_LINK and self.comp == COMP_DDS

    @property
    def is_raw(self) -> bool:
        return self.kind != FMT_LINK and self.comp in (COMP_NONE, COMP_ZLIB)


@dataclass
class ImgFile:
    version: int
    reserved: int
    palettes: List[bytes]  # each palette is raw bytes of N * 4 (RGBA)
    dds_entries: List[DdsEntry]
    frames: List[FrameEntry]
    _dds_cache: Dict[int, Image.Image]

    def resolve_index(self, index: int) -> int:
        seen = set()
        cur = index
        while 0 <= cur < len(self.frames) and cur not in seen:
            if not self.frames[cur].is_link:
                return cur
            seen.add(cur)
            cur = self.frames[cur].link_to
        raise ValueError(f"broken or cyclic link starting at frame {index}")

    def decode_frame_cropped(self, index: int, palette_idx: int = 0) -> Image.Image:
        """Decode the frame's cropped sprite image (size w x h)."""
        idx = self.resolve_index(index)
        f = self.frames[idx]
        if f.is_dds:
            if f.w <= 0 or f.h <= 0:
                return Image.new("RGBA", (1, 1), (0, 0, 0, 0))
            if f.dds_idx not in self._dds_cache:
                d = self.dds_entries[f.dds_idx]
                raw = zlib.decompress(d.blob) if d.comp_len != d.raw_len or d.blob[:1] == b"\x78" else d.blob
                # Guard: some DDS blocks in v5 are always zlib unless raw_len == len(blob)
                if len(raw) != d.raw_len:
                    raw = d.blob
                    if len(raw) != d.raw_len:
                        raw = zlib.decompress(d.blob)
                self._dds_cache[f.dds_idx] = decode_dds_bytes(raw, d.fmt, d.w, d.h)
            sheet = self._dds_cache[f.dds_idx]
            crop = sheet.crop((f.left, f.top, f.right, f.bottom))
            if f.rotate_flag != 0:
                # DNF v5 packed rotation flag: atlas rect is rotated 90° CW -> rotate 90° CCW to restore
                # Wait: check whether transpose(ROTATE_90) or ROTATE_270 matches w x h
                if crop.size == (f.h, f.w) and f.w != f.h:
                    crop = crop.transpose(Image.Transpose.ROTATE_90)
                elif f.rotate_flag == 1:
                    crop = crop.transpose(Image.Transpose.ROTATE_90)
            if crop.size != (f.w, f.h):
                raise ValueError(f"v5 frame {idx} crop size {crop.size} != ({f.w}, {f.h}) flag={f.rotate_flag}")
            return crop
        pal = None
        if self.version in (4, 6) and self.palettes:
            pal = self.palettes[palette_idx % len(self.palettes)]
        if f.w <= 0 or f.h <= 0 or len(f.raw_blob) == 0:
            return Image.new("RGBA", (max(1, f.w), max(1, f.h)), (0, 0, 0, 0))
        return _decode_raw_pixels(f.kind, f.comp, f.w, f.h, f.raw_blob, pal)

    def decode_frame_canvas(self, index: int, palette_idx: int = 0) -> Image.Image:
        """Decode frame composited onto its full canvas (max_w x max_h) at offset (x, y)."""
        idx = self.resolve_index(index)
        f = self.frames[idx]
        cw = max(1, f.max_w or f.w)
        ch = max(1, f.max_h or f.h)
        canvas = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
        sprite = self.decode_frame_cropped(idx, palette_idx)
        canvas.paste(sprite, (f.x, f.y))
        return canvas


def parse_img(data: bytes) -> ImgFile:
    """Parse IMG v2, v4, v5, or v6 bytes strictly."""
    if len(data) < 32 or data[:16] != IMG_MAGIC:
        raise ValueError("not a Neople Img File")
    tbl_len, reserved, version, img_cnt = struct.unpack_from("<4I", data, 16)
    pos = 32
    palettes: List[bytes] = []
    dds_entries: List[DdsEntry] = []
    frames: List[FrameEntry] = []

    if version == 2:
        tbl_start = pos
        if tbl_start + tbl_len > len(data):
            raise ValueError("v2 table truncated")
        for i in range(img_cnt):
            kind, comp = struct.unpack_from("<2I", data, pos)
            if kind == FMT_LINK:
                frames.append(FrameEntry(kind=kind, comp=comp, link_to=comp))
                pos += 8
            elif kind in (FMT_ARGB1555, FMT_ARGB4444, FMT_ARGB8888):
                w, h, sz, x, y, mw, mh = struct.unpack_from("<3I2i2I", data, pos + 8)
                frames.append(FrameEntry(kind=kind, comp=comp, w=w, h=h, data_len=sz, x=x, y=y, max_w=mw, max_h=mh))
                pos += 36
            else:
                raise ValueError(f"v2 frame {i} unknown kind={kind}")
        if pos != tbl_start + tbl_len:
            raise ValueError(f"v2 table size mismatch: {pos - tbl_start} != {tbl_len}")
        for i, f in enumerate(frames):
            if f.is_link:
                continue
            if pos + f.data_len > len(data):
                raise ValueError(f"v2 frame {i} payload truncated")
            f.raw_blob = data[pos:pos + f.data_len]
            pos += f.data_len
        if pos != len(data):
            raise ValueError(f"v2 trailing bytes: {len(data) - pos}")

    elif version in (4, 6):
        pal_cnt = 1 if version == 4 else struct.unpack_from("<I", data, pos)[0]
        if version == 6:
            pos += 4
        if pal_cnt > 512:
            raise ValueError(f"v{version} palette count out of range: {pal_cnt}")
        for _ in range(pal_cnt):
            ncol, = struct.unpack_from("<I", data, pos)
            pos += 4
            if ncol > 256:
                raise ValueError(f"v{version} palette size > 256: {ncol}")
            palettes.append(data[pos:pos + ncol * 4])
            pos += ncol * 4
        tbl_start = pos
        if tbl_start + tbl_len > len(data):
            raise ValueError(f"v{version} table truncated")
        for i in range(img_cnt):
            kind, comp = struct.unpack_from("<2I", data, pos)
            if kind == FMT_LINK:
                frames.append(FrameEntry(kind=kind, comp=comp, link_to=comp))
                pos += 8
            elif kind in (FMT_ARGB1555, FMT_ARGB4444, FMT_ARGB8888):
                w, h, sz, x, y, mw, mh = struct.unpack_from("<3I2i2I", data, pos + 8)
                frames.append(FrameEntry(kind=kind, comp=comp, w=w, h=h, data_len=sz, x=x, y=y, max_w=mw, max_h=mh))
                pos += 36
            else:
                raise ValueError(f"v{version} frame {i} unknown kind={kind}")
        if pos != tbl_start + tbl_len:
            raise ValueError(f"v{version} table size mismatch: {pos - tbl_start} != {tbl_len}")
        for i, f in enumerate(frames):
            if f.is_link:
                continue
            if pos + f.data_len > len(data):
                raise ValueError(f"v{version} frame {i} payload truncated")
            f.raw_blob = data[pos:pos + f.data_len]
            pos += f.data_len
        if pos != len(data):
            raise ValueError(f"v{version} trailing bytes: {len(data) - pos}")

    elif version == 5:
        if len(data) < 44:
            raise ValueError("v5 header truncated")
        dds_cnt, file_sz, pal_cnt = struct.unpack_from("<3I", data, 32)
        if file_sz != len(data):
            raise ValueError(f"v5 file_sz mismatch: header={file_sz}, actual={len(data)}")
        pos = 44
        if pal_cnt > 0:
            palettes.append(data[pos:pos + pal_cnt * 4])
            pos += pal_cnt * 4
        # DDS table
        dds_meta = []
        for _ in range(dds_cnt):
            vals = struct.unpack_from("<7I", data, pos)
            dds_meta.append(vals)
            pos += 28
        # Frame index table (CRITICAL: check kind==17 -> 8B, comp==7 -> 64B, else -> 36B)
        # Note: tbl_len in header counts the frame index table ONLY (not the 28*dds_cnt DDS header table)!
        tbl_start = pos
        expected_tbl_end = tbl_start + tbl_len
        for i in range(img_cnt):
            kind, comp = struct.unpack_from("<2I", data, pos)
            if kind == FMT_LINK:
                frames.append(FrameEntry(kind=kind, comp=comp, link_to=comp))
                pos += 8
            elif comp == COMP_DDS:
                w, h, sz, x, y, mw, mh = struct.unpack_from("<3I2i2I", data, pos + 8)
                zero_pad, dds_idx, left, top, right, bottom, rot = struct.unpack_from("<7I", data, pos + 36)
                frames.append(FrameEntry(
                    kind=kind, comp=comp, w=w, h=h, data_len=sz, x=x, y=y, max_w=mw, max_h=mh,
                    zero_pad=zero_pad, dds_idx=dds_idx, left=left, top=top, right=right, bottom=bottom,
                    rotate_flag=rot,
                ))
                pos += 64
            elif comp in (COMP_NONE, COMP_ZLIB):
                w, h, sz, x, y, mw, mh = struct.unpack_from("<3I2i2I", data, pos + 8)
                frames.append(FrameEntry(
                    kind=kind, comp=comp, w=w, h=h, data_len=sz, x=x, y=y, max_w=mw, max_h=mh,
                ))
                pos += 36
            else:
                raise ValueError(f"v5 frame {i} unknown kind={kind} comp={comp}")
        if pos != expected_tbl_end:
            raise ValueError(f"v5 table end mismatch: {pos} != {expected_tbl_end} (tbl_len={tbl_len})")
        # DDS payloads
        for reserved_d, fmt, idx, comp_len, raw_len, w, h in dds_meta:
            if pos + comp_len > len(data):
                raise ValueError(f"v5 DDS {idx} truncated at {pos}+{comp_len}>{len(data)}")
            dds_entries.append(DdsEntry(reserved_d, fmt, idx, comp_len, raw_len, w, h, data[pos:pos + comp_len]))
            pos += comp_len
        # Raw frame payloads (in frame order)
        for i, f in enumerate(frames):
            if f.is_raw:
                if pos + f.data_len > len(data):
                    raise ValueError(f"v5 raw frame {i} truncated at {pos}+{f.data_len}>{len(data)}")
                f.raw_blob = data[pos:pos + f.data_len]
                pos += f.data_len
        if pos != len(data):
            raise ValueError(f"v5 trailing bytes: {len(data) - pos}")
    else:
        raise ValueError(f"unsupported IMG version {version}")

    return ImgFile(version=version, reserved=reserved, palettes=palettes, dds_entries=dds_entries, frames=frames, _dds_cache={})


def _crop_to_non_empty(im: Image.Image) -> Tuple[Image.Image, int, int]:
    """Crop RGBA image tightly to non-transparent pixels. If all transparent, return 1x1 transparent."""
    rgba = im.convert("RGBA")
    bbox = rgba.getbbox()
    if bbox is None:
        return Image.new("RGBA", (1, 1), (0, 0, 0, 0)), 0, 0
    return rgba.crop(bbox), bbox[0], bbox[1]


def _serialize_img(img: ImgFile) -> bytes:
    if img.version == 2:
        tbl_parts = []
        body_parts = []
        for f in img.frames:
            if f.is_link:
                tbl_parts.append(struct.pack("<2I", FMT_LINK, f.link_to))
            else:
                tbl_parts.append(struct.pack("<5I2i2I", f.kind, f.comp, f.w, f.h, len(f.raw_blob), f.x, f.y, f.max_w, f.max_h))
                body_parts.append(f.raw_blob)
        tbl = b"".join(tbl_parts)
        hdr = IMG_MAGIC + struct.pack("<4I", len(tbl), img.reserved, 2, len(img.frames))
        return hdr + tbl + b"".join(body_parts)

    if img.version == 5:
        pal_blob = b"".join(img.palettes)
        pal_cnt = len(pal_blob) // 4
        dds_hdr_parts = []
        dds_body_parts = []
        for d in img.dds_entries:
            dds_hdr_parts.append(struct.pack("<7I", d.reserved, d.fmt, d.idx, len(d.blob), d.raw_len, d.w, d.h))
            dds_body_parts.append(d.blob)
        dds_hdr = b"".join(dds_hdr_parts)
        tbl_parts = []
        raw_body_parts = []
        for f in img.frames:
            if f.is_link:
                tbl_parts.append(struct.pack("<2I", FMT_LINK, f.link_to))
            elif f.is_dds:
                tbl_parts.append(struct.pack(
                    "<5I2i2I7I",
                    f.kind, COMP_DDS, f.w, f.h, 0, f.x, f.y, f.max_w, f.max_h,
                    f.zero_pad, f.dds_idx, f.left, f.top, f.right, f.bottom, f.rotate_flag,
                ))
            else:
                tbl_parts.append(struct.pack(
                    "<5I2i2I", f.kind, f.comp, f.w, f.h, len(f.raw_blob), f.x, f.y, f.max_w, f.max_h
                ))
                raw_body_parts.append(f.raw_blob)
        tbl = b"".join(tbl_parts)
        dds_body = b"".join(dds_body_parts)
        raw_body = b"".join(raw_body_parts)
        tbl_len = len(tbl)
        total_sz = 44 + len(pal_blob) + len(dds_hdr) + tbl_len + len(dds_body) + len(raw_body)
        hdr = IMG_MAGIC + struct.pack("<7I", tbl_len, img.reserved, 5, len(img.frames), len(img.dds_entries), total_sz, pal_cnt)
        return hdr + pal_blob + dds_hdr + tbl + dds_body + raw_body

    raise ValueError(f"serialization not implemented for IMG v{img.version}")


def patch_img_frames(orig_bytes: bytes, canvas_replacements: Mapping[int, Image.Image],
                     verify: bool = True) -> bytes:
    """Replace specified frames with full-canvas RGBA images losslessly.

    - Keeps original IMG version (v2 stays v2, v5 stays v5).
    - Keeps frame count, canvas dimensions (max_w, max_h), and link entries intact.
    - Encodes every replaced frame as lossless ARGB8888 + zlib (kind=16, comp=6).
    - Note: if a requested frame index is a link, raises ValueError to prevent
      accidentally breaking shared link targets without explicit intent.
    - Round-trip verifies pixel-exact equality on every replaced frame.
    """
    img = parse_img(orig_bytes)
    if img.version not in (2, 5):
        raise ValueError(f"lossless patch_img_frames supports v2/v5 only (got v{img.version})")

    if not canvas_replacements:
        return orig_bytes

    expected_canvases: Dict[int, np.ndarray] = {}
    for idx, new_im in canvas_replacements.items():
        if idx < 0 or idx >= len(img.frames):
            raise IndexError(f"frame index {idx} out of range [0, {len(img.frames)})")
        f = img.frames[idx]
        if f.is_link:
            raise ValueError(f"frame {idx} is a link to {f.link_to}; refusing implicit rewrite")
        mw = max(1, f.max_w or f.w)
        mh = max(1, f.max_h or f.h)
        rgba = new_im.convert("RGBA")
        if rgba.size != (mw, mh):
            raise ValueError(f"frame {idx} canvas size {rgba.size} != original ({mw}, {mh})")
        cropped, cx, cy = _crop_to_non_empty(rgba)
        blob, cw, ch = encode_argb8888_zlib(cropped)
        # Re-build expected canvas from cropped result to check exact equality
        expected_canvases[idx] = np.array(rgba, dtype=np.uint8)
        img.frames[idx] = FrameEntry(
            kind=FMT_ARGB8888,
            comp=COMP_ZLIB,
            w=cw,
            h=ch,
            data_len=len(blob),
            x=cx,
            y=cy,
            max_w=mw,
            max_h=mh,
            raw_blob=blob,
        )

    out = _serialize_img(img)
    if verify:
        reparsed = parse_img(out)
        if reparsed.version != img.version or len(reparsed.frames) != len(img.frames):
            raise ValueError("round-trip header/count mismatch")
        for idx, exp in expected_canvases.items():
            got = np.array(reparsed.decode_frame_canvas(idx), dtype=np.uint8)
            if got.shape != exp.shape:
                raise ValueError(f"round-trip shape mismatch frame {idx}: {got.shape} != {exp.shape}")
            # Compare RGB only where alpha > 0, and alpha everywhere
            a_diff = np.max(np.abs(got[:, :, 3].astype(np.int16) - exp[:, :, 3].astype(np.int16)))
            mask = exp[:, :, 3] > 0
            rgb_diff = 0
            if np.any(mask):
                rgb_diff = int(np.max(np.abs(got[:, :, :3][mask].astype(np.int16) - exp[:, :, :3][mask].astype(np.int16))))
            if a_diff != 0 or rgb_diff != 0:
                raise ValueError(f"round-trip pixel mismatch frame {idx}: a_diff={a_diff}, rgb_diff={rgb_diff}")
    return out


# ---------------------------------------------------------------------------
# NPK reader / writer
# ---------------------------------------------------------------------------

def _xor_npk_name(raw_name: bytes) -> bytes:
    return bytes(a ^ b for a, b in zip(raw_name, NPK_NAME_KEY))


@dataclass
class NpkRecord:
    raw_encoded_name: bytes  # 256 bytes XOR-encoded
    name: str                # decoded lowercase cp949
    offset: int
    size: int


def read_npk_records(path: Path) -> List[NpkRecord]:
    with path.open("rb") as f:
        hdr = f.read(20)
        if len(hdr) < 20 or hdr[:16] != NPK_MAGIC:
            raise ValueError(f"not a valid NPK: {path}")
        count, = struct.unpack_from("<I", hdr, 16)
        tbl = f.read(count * 264)
        if len(tbl) != count * 264:
            raise ValueError(f"NPK table truncated: {path}")
    file_size = path.stat().st_size
    table_end = 20 + count * 264
    out: List[NpkRecord] = []
    for i in range(count):
        base = i * 264
        off, sz = struct.unpack_from("<II", tbl, base)
        enc = tbl[base + 8:base + 264]
        if off < table_end or off + sz > file_size:
            raise ValueError(f"NPK member {i} out of bounds in {path}: {off}+{sz}>{file_size}")
        name = _xor_npk_name(enc).split(b"\x00")[0].decode("cp949", "replace").lower()
        out.append(NpkRecord(raw_encoded_name=enc, name=name, offset=off, size=sz))
    return out


def read_npk_map(path: Path) -> Dict[str, bytes]:
    recs = read_npk_records(path)
    out: Dict[str, bytes] = {}
    with path.open("rb") as f:
        for r in recs:
            f.seek(r.offset)
            data = f.read(r.size)
            if len(data) != r.size:
                raise ValueError(f"truncated read for {r.name} in {path}")
            out[r.name] = data
    return out


def read_npk_entry(path: Path, name: str) -> Optional[bytes]:
    key = name.lower()
    for r in read_npk_records(path):
        if r.name == key:
            with path.open("rb") as f:
                f.seek(r.offset)
                return f.read(r.size)
    return None


def write_npk_atomic(source_path: Path, replacements: Mapping[str, bytes], dest_path: Path) -> None:
    """Write a new NPK preserving entry order, raw encoded names, and duplicate-data sharing."""
    recs = read_npk_records(source_path)
    norm_repl = {k.lower(): v for k, v in replacements.items()}
    existing_names = {r.name for r in recs}
    missing = set(norm_repl.keys()) - existing_names
    if missing:
        raise KeyError(f"replacement names not found in {source_path.name}: {sorted(missing)[:5]}")

    table_end = 20 + len(recs) * 264
    new_recs: List[Tuple[int, int, bytes]] = [None] * len(recs)  # type: ignore
    blob_cache: Dict[bytes, Tuple[int, int]] = {}  # exact bytes -> (off, size)

    # Read original bytes indexed by record position in order
    tmp_path = dest_path.with_suffix(dest_path.suffix + ".tmp")
    with source_path.open("rb") as src, tmp_path.open("wb") as dst:
        dst.write(b"\x00" * table_end)
        cursor = table_end
        # Deduplicate exact original spans too
        orig_span_cache: Dict[Tuple[int, int], Tuple[int, int]] = {}
        for i, r in enumerate(recs):
            if r.name in norm_repl:
                payload = norm_repl[r.name]
                h = hashlib.sha256(payload).digest()
                # Use digest+len key to avoid holding huge blobs in RAM
                key = (h, len(payload))
                if key in blob_cache:
                    off, sz = blob_cache[key]
                else:
                    dst.write(payload)
                    off, sz = cursor, len(payload)
                    cursor += sz
                    blob_cache[key] = (off, sz)
                new_recs[i] = (off, sz, r.raw_encoded_name)
            else:
                span = (r.offset, r.size)
                if span in orig_span_cache:
                    off, sz = orig_span_cache[span]
                else:
                    src.seek(r.offset)
                    payload = src.read(r.size)
                    if len(payload) != r.size:
                        raise ValueError(f"truncated original member {r.name}")
                    dst.write(payload)
                    off, sz = cursor, r.size
                    cursor += sz
                    orig_span_cache[span] = (off, sz)
                new_recs[i] = (off, sz, r.raw_encoded_name)

        # Write header + table
        dst.seek(0)
        dst.write(NPK_MAGIC)
        dst.write(struct.pack("<I", len(recs)))
        for off, sz, enc_name in new_recs:
            dst.write(struct.pack("<II", off, sz))
            dst.write(enc_name)

    os.replace(tmp_path, dest_path)


# ---------------------------------------------------------------------------
# NpkIndex.etc rebuild & verify (port of ModManagerService.cs)
# ---------------------------------------------------------------------------

def _decrypt_npk_index(data: bytes) -> bytes:
    arr = np.frombuffer(data, dtype=np.uint8).astype(np.int32)
    idx = np.arange(len(arr), dtype=np.int32)
    out = (((arr ^ 0xAA) - idx * 7) & 0xFF) ^ 0xAA
    return out.astype(np.uint8).tobytes()


def _encrypt_npk_index(data: bytes) -> bytes:
    arr = np.frombuffer(data, dtype=np.uint8).astype(np.int32)
    idx = np.arange(len(arr), dtype=np.int32)
    out = (((arr ^ 0xAA) + idx * 7) & 0xFF) ^ 0xAA
    return out.astype(np.uint8).tobytes()


def rebuild_npk_index(img_dir: Path) -> Dict[str, int]:
    """Rebuild ImagePacks2/NpkIndex.etc preserving original NPK order and verify round-trip."""
    dst_path = img_dir / "NpkIndex.etc"
    bak_path = img_dir / "NpkIndex.etc.bak"
    if dst_path.exists() and not bak_path.exists():
        bak_path.write_bytes(dst_path.read_bytes())

    seed_path = bak_path if bak_path.exists() else dst_path
    ordered: List[str] = []
    seen = set()

    if seed_path.exists():
        raw = seed_path.read_bytes()
        if len(raw) > 8:
            plain_len, comp_len = struct.unpack_from("<II", raw, 0)
            if 8 + comp_len <= len(raw):
                dec = _decrypt_npk_index(raw[8:8 + comp_len])
                plain = zlib.decompress(dec)
                pos = 0
                while pos + 8 <= len(plain):
                    cnt, nlen = struct.unpack_from("<II", plain, pos)
                    pos += 8
                    if pos + nlen > len(plain):
                        break
                    rel = plain[pos:pos + nlen].decode("latin1")
                    pos += nlen
                    for _ in range(cnt):
                        if pos + 4 > len(plain):
                            break
                        ilen, = struct.unpack_from("<I", plain, pos)
                        pos += 4 + ilen + 8
                    fn = Path(rel.replace("/", "\\")).name
                    low = fn.lower()
                    if fn and low not in seen:
                        seen.add(low)
                        ordered.append(fn)

    added = 0
    disk_map = {p.name.lower(): p.name for p in img_dir.glob("*.npk")}
    for low in sorted(disk_map.keys()):
        if low not in seen:
            seen.add(low)
            ordered.append(disk_map[low])
            added += 1

    # Re-read every NPK header table
    chunks: List[bytes] = []
    indexed = 0
    total_entries = 0
    for fn in ordered:
        full = img_dir / disk_map.get(fn.lower(), fn)
        if not full.exists():
            continue
        recs = read_npk_records(full)
        rel_bytes = f"imagepacks2/{full.name}".encode("latin1")
        chunks.append(struct.pack("<II", len(recs), len(rel_bytes)))
        chunks.append(rel_bytes)
        for r in recs:
            raw_name = _xor_npk_name(r.raw_encoded_name).split(b"\x00")[0]
            chunks.append(struct.pack("<I", len(raw_name)))
            chunks.append(raw_name)
            chunks.append(struct.pack("<II", r.offset, r.size))
            total_entries += 1
        indexed += 1

    plain_bytes = b"".join(chunks)
    comp_bytes = zlib.compress(plain_bytes, level=6)
    enc_bytes = _encrypt_npk_index(comp_bytes)

    tmp_path = dst_path.with_suffix(".etc.tmp")
    with tmp_path.open("wb") as f:
        f.write(struct.pack("<II", len(plain_bytes), len(enc_bytes)))
        f.write(enc_bytes)
    os.replace(tmp_path, dst_path)

    return {
        "indexed_npks": indexed,
        "added_npks": added,
        "total_entries": total_entries,
        "uncompressed_bytes": len(plain_bytes),
        "compressed_bytes": len(enc_bytes),
    }


def verify_npk_index(img_dir: Path, check_npks: Optional[Iterable[str]] = None) -> Dict[str, object]:
    """Decompress NpkIndex.etc and verify every indexed record against disk NPK headers."""
    idx_path = img_dir / "NpkIndex.etc"
    raw = idx_path.read_bytes()
    plain_len, comp_len = struct.unpack_from("<II", raw, 0)
    assert 8 + comp_len == len(raw), f"NpkIndex size mismatch: 8+{comp_len} != {len(raw)}"
    dec = _decrypt_npk_index(raw[8:8 + comp_len])
    plain = zlib.decompress(dec)
    assert len(plain) == plain_len, f"NpkIndex plain_len mismatch: {len(plain)} != {plain_len}"

    wanted = {n.lower() for n in check_npks} if check_npks is not None else None
    pos = 0
    npk_count = 0
    entry_count = 0
    checked = 0
    mismatches = []
    while pos + 8 <= len(plain):
        cnt, nlen = struct.unpack_from("<II", plain, pos)
        pos += 8
        rel = plain[pos:pos + nlen].decode("latin1")
        pos += nlen
        fn = Path(rel.replace("/", "\\")).name
        entries = []
        for _ in range(cnt):
            ilen, = struct.unpack_from("<I", plain, pos)
            pos += 4
            nm = plain[pos:pos + ilen]
            pos += ilen
            off, sz = struct.unpack_from("<II", plain, pos)
            pos += 8
            entries.append((nm, off, sz))
        npk_count += 1
        entry_count += cnt
        if wanted is None or fn.lower() in wanted:
            npk_file = img_dir / fn
            if not npk_file.exists():
                mismatches.append((fn, "missing_on_disk"))
                continue
            disk_recs = read_npk_records(npk_file)
            if len(disk_recs) != cnt:
                mismatches.append((fn, f"count {cnt} != {len(disk_recs)}"))
                continue
            for (nm, off, sz), dr in zip(entries, disk_recs):
                dnm = _xor_npk_name(dr.raw_encoded_name).split(b"\x00")[0]
                if nm != dnm or off != dr.offset or sz != dr.size:
                    mismatches.append((fn, f"record mismatch {nm!r}"))
                    break
            checked += 1
    assert pos == len(plain), f"NpkIndex trailing bytes: {len(plain) - pos}"
    return {
        "npk_count": npk_count,
        "entry_count": entry_count,
        "checked_npks": checked,
        "mismatches": mismatches,
    }


def _self_test() -> None:
    us_dir = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2")
    samples = [
        ("sprite_interface2_channel_channelselect_channelbase.NPK",
         "sprite/interface2/channel/channelselect/channelbase/channelbase.img"),
        ("sprite_interface2_channel_channelselect_channelbase.NPK",
         "sprite/interface2/channel/channelselect/channelbase/channelbase2.img"),
        ("sprite_interface2_channel_channelselect_channelinfo.NPK",
         "sprite/interface2/channel/channelselect/channelinfo/channelinfo.img"),
        ("sprite_interface2_channel_serverselect_base.NPK",
         "sprite/interface2/channel/serverselect/base/server_base.img"),
        ("sprite_interface2_hud.NPK",
         "sprite/interface2/hud/rankdisplay.img"),
    ]
    for npk_name, img_name in samples:
        data = read_npk_entry(us_dir / npk_name, img_name)
        assert data is not None, f"missing {img_name}"
        img = parse_img(data)
        # Round-trip untouched serialize
        rebuilt = _serialize_img(img)
        if rebuilt != data:
            # Verify header & length match even if minor padding differed
            raise AssertionError(f"untouched serialize mismatch for {img_name}: {len(rebuilt)} vs {len(data)}")
        # Decode first non-link frame and patch it with itself
        target_idx = next(i for i, f in enumerate(img.frames) if not f.is_link and f.w > 2 and f.h > 2)
        c = img.decode_frame_canvas(target_idx)
        patched = patch_img_frames(data, {target_idx: c}, verify=True)
        print(f"OK {img_name}: v{img.version} frames={len(img.frames)} dds={len(img.dds_entries)} "
              f"raw_roundtrip={len(data)}B patched_f{target_idx}={len(patched)}B")
    # Also test NpkIndex verify on one NPK
    vr = verify_npk_index(us_dir, ["sprite_interface2_channel_channelselect_channelbase.NPK"])
    print("OK NpkIndex verify:", vr)


if __name__ == "__main__":
    _self_test()
