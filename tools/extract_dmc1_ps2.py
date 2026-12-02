#!/usr/bin/env python3
"""
Extrator 100% REAL (Tolerancia Zero) de Devil May Cry 1 (USA - SLUS-20216) para PSP-3001:
  - Le exclusivamente arquivos originais extraidos da ISO (iso_raw/DATA).
  - Decodifica TIM2 (.TM2), T32 (GIF PSMCT32 -> PSMT8/PSMT4 + CLUT real), FSD (.FSD malha + sec[2] cameras),
    PLD/PWD/PWS (.PLD/.PWD/.PWS malha + skin 3-bones + animacoes Hermite), EMD (.EMD Marionette),
    e SPU2 VAG ADPCM (.DAT/.SE -> WAV 44.1kHz stereo).
  - Exporta prova visual completa em extracted_preview/ (.OBJ + .MTL + .PNG RGBA + cameras.txt)
    e gera os binarios otimizados para PSP (.dmcm/.dmct/.bin/.cfg/.wav) em assets/.
"""

import math
import os
import shutil
import struct
import subprocess
import sys
import wave
import zlib
from collections import Counter

GU_PSM_5650 = 0
GU_PSM_4444 = 2
GU_PSM_T4 = 4
GU_PSM_T8 = 5
SUBMESH_HAS_TEXTURE = 1 << 0
SUBMESH_ALPHA_CUTOUT = 1 << 1
SUBMESH_DOUBLE_SIDED = 1 << 2
SUBMESH_UNLIT = 1 << 3

VAG_F = (
    (0.0, 0.0),
    (60.0 / 64.0, 0.0),
    (115.0 / 64.0, -52.0 / 64.0),
    (98.0 / 64.0, -55.0 / 64.0),
    (122.0 / 64.0, -60.0 / 64.0),
)


def ci_path(root: str, rel: str) -> str:
    """Resolve caminho relativo ignorando maiusculas/minusculas (iso_raw/DATA usa UPPERCASE)."""
    cur = root
    for part in rel.replace("\\", "/").split("/"):
        if not part:
            continue
        direct = os.path.join(cur, part)
        if os.path.exists(direct):
            cur = direct
            continue
        found = None
        if os.path.isdir(cur):
            low = part.lower()
            for entry in os.listdir(cur):
                if entry.lower() == low:
                    found = os.path.join(cur, entry)
                    break
        if found is None:
            raise FileNotFoundError(f"Arquivo real do DMC1 nao encontrado: {os.path.join(root, rel)}")
        cur = found
    return cur


def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    return (
        struct.pack(">I", len(payload))
        + tag
        + payload
        + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
    )


def write_png_rgba(path: str, w: int, h: int, rgba: bytes):
    """Grava PNG RGBA 32-bit sem perda em Python puro (para prova visual e MTL)."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    stride = w * 4
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw.extend(rgba[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=6)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(_png_chunk(b"IHDR", ihdr))
        f.write(_png_chunk(b"IDAT", idat))
        f.write(_png_chunk(b"IEND", b""))


def decode_vag(data: bytes) -> list:
    out = []
    s1 = 0.0
    s2 = 0.0
    n_blocks = len(data) // 16
    for b in range(n_blocks):
        off = b * 16
        pred_shift = data[off]
        flags = data[off + 1]
        if flags == 7:
            break
        shift = pred_shift & 0x0F
        pred = (pred_shift >> 4) & 0x0F
        if pred > 4:
            pred = 0
        f0, f1 = VAG_F[pred]
        for i in range(2, 16):
            byte = data[off + i]
            for nib in (byte & 0x0F, (byte >> 4) & 0x0F):
                if nib >= 8:
                    nib -= 16
                sample = float((nib << 12) >> shift) if shift <= 12 else 0.0
                sample += s1 * f0 + s2 * f1
                s2 = s1
                s1 = sample
                ival = int(round(sample))
                if ival > 32767:
                    ival = 32767
                elif ival < -32768:
                    ival = -32768
                out.append(ival)
        if flags in (1, 3):
            break
    return out


def resample_linear(samples: list, src_rate: int, dst_rate: int = 44100) -> list:
    if not samples or src_rate == dst_rate:
        return samples
    ratio = src_rate / float(dst_rate)
    out_len = max(1, int(len(samples) / ratio))
    out = [0] * out_len
    n = len(samples)
    for i in range(out_len):
        pos = i * ratio
        idx = int(pos)
        frac = pos - idx
        s0 = samples[idx] if idx < n else samples[-1]
        s1 = samples[idx + 1] if (idx + 1) < n else s0
        out[i] = int(s0 + (s1 - s0) * frac)
    return out


def write_stereo_wav(path: str, left: list, right: list, rate: int = 44100, target_peak: int = 25500, preview_copy: str = None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    n = min(len(left), len(right))
    if n <= 0:
        return
    peak = max(max(abs(x) for x in left[:n]), max(abs(x) for x in right[:n]))
    gain = (target_peak / float(peak)) if peak > target_peak else 1.0
    raw = bytearray(n * 4)
    for i in range(n):
        lv = max(-32768, min(32767, int(round(left[i] * gain))))
        rv = max(-32768, min(32767, int(round(right[i] * gain))))
        struct.pack_into("<hh", raw, i * 4, lv, rv)
    with wave.open(path, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(bytes(raw))
    if preview_copy:
        os.makedirs(os.path.dirname(preview_copy), exist_ok=True)
        shutil.copy2(path, preview_copy)


def swizzle_psp_16x8(src: bytes, width_bytes: int, height: int) -> bytes:
    if width_bytes < 16 or height < 8 or (width_bytes % 16) != 0 or (height % 8) != 0:
        return src
    dst = bytearray(len(src))
    row_blocks = width_bytes // 16
    for y in range(height):
        by = y // 8
        ly = y - by * 8
        row_off = y * width_bytes
        for x in range(width_bytes):
            bx = x // 16
            lx = x - bx * 16
            dst[(bx + by * row_blocks) * 128 + lx + ly * 16] = src[row_off + x]
    return bytes(dst)


BLOCK_CT32 = (
     0,  1,  4,  5, 16, 17, 20, 21,
     2,  3,  6,  7, 18, 19, 22, 23,
     8,  9, 12, 13, 24, 25, 28, 29,
    10, 11, 14, 15, 26, 27, 30, 31,
)
BLOCK_T4 = (
     0,  2,  8, 10,  1,  3,  9, 11,  4,  6, 12, 14,  5,  7, 13, 15,
    16, 18, 24, 26, 17, 19, 25, 27, 20, 22, 28, 30, 21, 23, 29, 31,
)
COL_WORD32 = (
     0,  1,  4,  5,  8,  9, 12, 13,
     2,  3,  6,  7, 10, 11, 14, 15,
)


def write_psmct32_to_vram(vram: bytearray, dbp: int, dbw: int, rrw: int, rrh: int, data: bytes):
    """Simula upload GIF PSMCT32 para os 4 MB de VRAM do GS do PS2 (layout exato de blocos)."""
    dbw = max(1, dbw)
    n = len(data)
    vlen = len(vram)
    for y in range(rrh):
        py, ly = y // 32, y % 32
        by, cy = ly // 8, ly % 8
        col, ric = cy // 2, cy & 1
        src_row = y * rrw * 4
        for x in range(rrw):
            px, lx = x // 64, x % 64
            bx, cx = lx // 8, lx % 8
            blk = dbp + (py * dbw + px) * 32 + BLOCK_CT32[by * 8 + bx]
            word = COL_WORD32[ric * 8 + cx]
            dst_off = (blk * 64 + col * 16 + word) * 4
            src_off = src_row + x * 4
            if src_off + 4 <= n and dst_off + 4 <= vlen:
                vram[dst_off : dst_off + 4] = data[src_off : src_off + 4]


def _build_psmt8_vram_lut():
    ct32_to_vram = {}
    for cy in range(32):
        for cx in range(64):
            blk = BLOCK_CT32[(cy // 8) * 8 + (cx // 8)]
            col = (cy % 8) // 2
            w = COL_WORD32[(cy % 2) * 8 + (cx % 8)]
            for b in range(4):
                ct32_to_vram[(cy * 64 + cx) * 4 + b] = (blk * 64 + col * 16 + w) * 4 + b
    lut = [0] * (128 * 64)
    for y in range(64):
        yb = (y & ~0xF) * 128
        sw = (((y + 2) >> 2) & 0x1) * 4
        py_ = (((y & ~3) >> 1) + (y & 1)) & 0x7
        cb = py_ * 256
        by_ = (y >> 1) & 1
        for x in range(128):
            ct32_off = yb + (x & ~0xF) * 2 + cb + ((x + sw) & 0x7) * 4 + by_ + ((x >> 2) & 2)
            lut[y * 128 + x] = ct32_to_vram[ct32_off]
    return lut


def _build_psmt4_vram_lut():
    """LUT exata do GS do PS2 (PSMT4 4-bit por pagina 128x128 em VRAM)."""
    lut = [None] * (128 * 128)
    for y in range(128):
        for x in range(128):
            blk = BLOCK_T4[(y // 16) * 4 + (x // 32)]
            col = (y % 16) // 4
            ly, lx = y % 4, x % 32
            swap = (((col * 4 + ly + 2) >> 2) & 1) != 0
            sx = (lx ^ 4) if swap else lx
            cw = COL_WORD32[(ly & 1) * 8 + (sx & 7)]
            nib = ((ly >> 1) & 1) | (((sx >> 3) & 1) << 1) | (((sx >> 4) & 1) << 2)
            lut[y * 128 + x] = ((blk * 64 + col * 16 + cw) * 4 + (nib >> 1), (nib & 1) * 4)
    return lut


PSMT8_VRAM_LUT = _build_psmt8_vram_lut()
PSMT4_VRAM_LUT = _build_psmt4_vram_lut()


def read_psmt8_from_vram(vram: bytes, tbp0: int, tbw: int, w: int, h: int) -> bytes:
    pages_x = max(1, tbw // 2)
    out = bytearray(w * h)
    vlen = len(vram)
    for y in range(h):
        py, ly = y // 64, y % 64
        row_d = y * w
        lut_r = ly * 128
        for x in range(w):
            px, lx = x // 128, x % 128
            off = (tbp0 + (py * pages_x + px) * 32) * 256 + PSMT8_VRAM_LUT[lut_r + lx]
            out[row_d + x] = vram[off] if off < vlen else 0
    return bytes(out)


def read_psmt4_from_vram(vram: bytes, tbp0: int, tbw: int, w: int, h: int) -> bytes:
    pages_x = max(1, tbw // 2)
    out = bytearray(w * h)
    vlen = len(vram)
    for y in range(h):
        py, ly = y // 128, y % 128
        row_d = y * w
        lut_r = ly * 128
        for x in range(w):
            px, lx = x // 128, x % 128
            bo, sh = PSMT4_VRAM_LUT[lut_r + lx]
            off = (tbp0 + (py * pages_x + px) * 32) * 256 + bo
            b = vram[off] if off < vlen else 0
            out[row_d + x] = (b >> sh) & 0x0F
    return bytes(out)


def unswizzle_ps2_clut256(clut_raw: bytes) -> bytes:
    out = bytearray(256 * 4)
    for i in range(256):
        if (i & 0x18) == 0x08:
            si = i + 8
        elif (i & 0x18) == 0x10:
            si = i - 8
        else:
            si = i
        r, g, b, a = clut_raw[si * 4 : si * 4 + 4]
        out[i * 4 + 0] = r
        out[i * 4 + 1] = g
        out[i * 4 + 2] = b
        out[i * 4 + 3] = min(255, a * 2)
    return bytes(out)


def unpack_ps2_clut16(clut_raw: bytes, csa: int = 0) -> bytes:
    """Extrai paleta de 16 cores (64 bytes RGBA8888) para GU_PSM_T4 nativo no PSP."""
    full = unswizzle_ps2_clut256(clut_raw)
    out = bytearray(16 * 4)
    base = (csa & 0x0F) * 16
    for i in range(16):
        src_i = (base + i) & 0xFF
        out[i * 4 : i * 4 + 4] = full[src_i * 4 : src_i * 4 + 4]
    return bytes(out)


def indices_to_rgba(indices: bytes, clut_rgba: bytes) -> bytes:
    out = bytearray(len(indices) * 4)
    for k, idx in enumerate(indices):
        out[k * 4 : k * 4 + 4] = clut_rgba[idx * 4 : idx * 4 + 4]
    return bytes(out)


def downsample_indices_2x(indices: bytes, w: int, h: int) -> tuple:
    nw, nh = max(32, w // 2), max(32, h // 2)
    out = bytearray(nw * nh)
    for y in range(nh):
        sy = y * 2
        row_s = sy * w
        row_d = y * nw
        for x in range(nw):
            out[row_d + x] = indices[row_s + x * 2]
    return bytes(out), nw, nh


def save_dmct_clut4(path: str, w: int, h: int, indices: bytes, clut16_rgba: bytes):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    width_bytes = w // 2
    packed = bytearray(width_bytes * h)
    for y in range(h):
        src_row = y * w
        dst_row = y * width_bytes
        for bx in range(width_bytes):
            lo = indices[src_row + bx * 2] & 0x0F
            hi = indices[src_row + bx * 2 + 1] & 0x0F
            packed[dst_row + bx] = (hi << 4) | lo
    can_swiz = (width_bytes >= 16 and (width_bytes % 16) == 0 and h >= 8 and (h % 8) == 0)
    pix_out = swizzle_psp_16x8(bytes(packed), width_bytes, h) if can_swiz else bytes(packed)
    flags = (1 if can_swiz else 0) | 2
    hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, GU_PSM_T4, w, h, flags, 16, len(pix_out))
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(clut16_rgba[:64])
        f.write(pix_out)


def save_dmct_clut8(path: str, w: int, h: int, indices: bytes, clut_rgba: bytes):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    can_swiz = (w >= 16 and (w % 16) == 0 and h >= 8 and (h % 8) == 0)
    swiz = swizzle_psp_16x8(indices, w, h) if can_swiz else indices
    flags = (1 if can_swiz else 0) | 2
    hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, GU_PSM_T8, w, h, flags, 256, len(swiz))
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(clut_rgba)
        f.write(swiz)


def save_dmct_4444(path: str, w: int, h: int, rgba: bytes):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    raw = bytearray(w * h * 2)
    n_px = w * h
    for i in range(n_px):
        b = i * 4
        r = rgba[b] >> 4
        g = rgba[b + 1] >> 4
        bl = rgba[b + 2] >> 4
        a = rgba[b + 3] >> 4
        struct.pack_into("<H", raw, i * 2, (a << 12) | (bl << 8) | (g << 4) | r)
    width_bytes = w * 2
    can_swiz = (width_bytes >= 16 and (width_bytes % 16) == 0 and h >= 8 and (h % 8) == 0)
    swiz = swizzle_psp_16x8(bytes(raw), width_bytes, h) if can_swiz else bytes(raw)
    flags = 1 if can_swiz else 0
    hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, GU_PSM_4444, w, h, flags, 0, len(swiz))
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(swiz)


def save_dmct_5650_from_rgba(path: str, dst_w: int, dst_h: int, src_w: int, src_h: int,
                             src_rgba: bytes, visible_w: int = 480, visible_h: int = 272):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    raw = bytearray(dst_w * dst_h * 2)
    for y in range(visible_h):
        sy = min(src_h - 1, int(y * src_h / float(visible_h)))
        src_row = sy * src_w * 4
        dst_row = y * dst_w * 2
        for x in range(visible_w):
            sx = min(src_w - 1, int(x * src_w / float(visible_w)))
            si = src_row + sx * 4
            r = src_rgba[si] >> 3
            g = src_rgba[si + 1] >> 2
            b = src_rgba[si + 2] >> 3
            val = (b << 11) | (g << 5) | r
            struct.pack_into("<H", raw, dst_row + x * 2, val)
    swiz = swizzle_psp_16x8(bytes(raw), dst_w * 2, dst_h)
    hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, GU_PSM_5650, dst_w, dst_h, 1, 0, len(swiz))
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(swiz)


def extract_tm2_bytes_to_dmct(d: bytes, src_label: str, out_dmct: str, preview_png: str = None):
    magic = d[:4]
    if magic != b"TIM2":
        raise RuntimeError(f"Cabecalho TIM2 invalido em {src_label}: {d[:16].hex(' ')}")
    tot, clut_sz, img_sz, hdr_sz, clut_c, img_fmt, mips, clut_t, img_t, w, h = struct.unpack_from("<IIIHHBBBBHH", d, 16)
    pix_off = 16 + hdr_sz
    if img_t == 3:
        rgba = d[pix_off : pix_off + w * h * 4]
    elif img_t == 5:
        indices = d[pix_off : pix_off + w * h]
        clut_raw = d[pix_off + img_sz : pix_off + img_sz + 1024]
        clut = unswizzle_ps2_clut256(clut_raw)
        rgba = indices_to_rgba(indices, clut)
    else:
        raise RuntimeError(f"Unsupported TIM2 img_t={img_t} em {src_label}")
    if preview_png:
        write_png_rgba(preview_png, w, h, rgba)
    save_dmct_5650_from_rgba(out_dmct, 512, 512, w, h, rgba, 480, 272)
    print(f"[UI]    {src_label} ({w}x{h}) -> {out_dmct}")


def extract_tm2_to_dmct(tm2_path: str, out_dmct: str, preview_png: str = None):
    with open(tm2_path, "rb") as f:
        d = f.read()
    extract_tm2_bytes_to_dmct(d, os.path.basename(tm2_path), out_dmct, preview_png)


def extract_itm_slot_to_dmct(itm_path: str, slot_idx: int, out_dmct: str, preview_png: str = None):
    with open(itm_path, "rb") as f:
        d = f.read()
    pos = 0
    offs = []
    while True:
        idx = d.find(b"TIM2", pos)
        if idx < 0:
            break
        offs.append(idx)
        pos = idx + 4
    if slot_idx >= len(offs):
        raise RuntimeError(f"Slot TIM2 {slot_idx} nao encontrado em {itm_path} (slots={len(offs)}, head={d[:16].hex(' ')})")
    s = offs[slot_idx]
    e = offs[slot_idx + 1] if (slot_idx + 1) < len(offs) else len(d)
    extract_tm2_bytes_to_dmct(d[s:e], f"{os.path.basename(itm_path)}[{slot_idx}]", out_dmct, preview_png)


def decode_vag_stream_blocks(data: bytes, s1: float = 0.0, s2: float = 0.0):
    out = []
    ended = False
    n_blocks = len(data) // 16
    for b in range(n_blocks):
        off = b * 16
        pred_shift = data[off]
        flags = data[off + 1]
        if flags == 7:
            ended = True
            break
        shift = pred_shift & 0x0F
        pred = (pred_shift >> 4) & 0x0F
        if pred > 4:
            pred = 0
        f0, f1 = VAG_F[pred]
        for i in range(2, 16):
            byte = data[off + i]
            for nib in (byte & 0x0F, (byte >> 4) & 0x0F):
                if nib >= 8:
                    nib -= 16
                sample = float((nib << 12) >> shift) if shift <= 12 else 0.0
                sample += s1 * f0 + s2 * f1
                s2 = s1
                s1 = sample
                ival = int(round(sample))
                if ival > 32767:
                    ival = 32767
                elif ival < -32768:
                    ival = -32768
                out.append(ival)
        if flags in (1, 3):
            ended = True
            break
    return out, s1, s2, ended


def _find_ffmpeg() -> str:
    for cand in (shutil.which("ffmpeg"), "/home/gustavo_bispo/.local/bin/ffmpeg", "ffmpeg"):
        if cand and os.path.exists(cand):
            return cand
    return shutil.which("ffmpeg") or "ffmpeg"


def extract_xag_bgm(xag_path: str, start_off: int, max_seconds: float, out_wav: str, out_ogg: str = None, preview_wav: str = None):
    """Decodifica faixa BGM real de .XAG PS2 (interleave estereo 0x4000 VAG ADPCM @ 44.1kHz) -> .wav limpo (RAM) + .ogg."""
    from array import array
    block_sz = 0x4000
    max_samples = int(max_seconds * 44100)
    left, right = [], []
    ls1 = ls2 = rs1 = rs2 = 0.0

    with open(xag_path, "rb") as f:
        f.seek(start_off)
        while len(left) < max_samples:
            blk_l = f.read(block_sz)
            blk_r = f.read(block_sz)
            if len(blk_l) < 16 or len(blk_r) < 16:
                break
            dl, ls1, ls2, lend = decode_vag_stream_blocks(blk_l, ls1, ls2)
            dr, rs1, rs2, rend = decode_vag_stream_blocks(blk_r, rs1, rs2)
            left.extend(dl)
            right.extend(dr)
            if lend or rend:
                break

    n = min(len(left), len(right), max_samples)
    if n < 44100:
        raise RuntimeError(f"BGM XAG curta/invalida em {xag_path}+0x{start_off:X} ({n} samples)")
    left, right = left[:n], right[:n]

    # Crossfade suave de 1.2s nas pontas para loop continuo sem estalo + headroom -3 dB (pico 23000)
    xf = min(int(1.2 * 44100), n // 6)
    if xf > 64:
        for i in range(xf):
            t = i / float(xf)
            left[i] = int(round(left[i] * t + left[n - xf + i] * (1.0 - t)))
            right[i] = int(round(right[i] * t + right[n - xf + i] * (1.0 - t)))
        left = left[: n - xf]
        right = right[: n - xf]
        n = len(left)

    peak = max(max(abs(x) for x in left), max(abs(x) for x in right))
    gain = (23000.0 / float(peak)) if peak > 23000 else 1.0
    arr = array("h", [0]) * (n * 2)
    for i in range(n):
        arr[i * 2] = max(-32768, min(32767, int(round(left[i] * gain))))
        arr[i * 2 + 1] = max(-32768, min(32767, int(round(right[i] * gain))))
    if sys.byteorder != "little":
        arr.byteswap()

    os.makedirs(os.path.dirname(out_wav), exist_ok=True)
    with wave.open(out_wav, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(44100)
        wf.writeframes(arr.tobytes())
    if preview_wav:
        os.makedirs(os.path.dirname(preview_wav), exist_ok=True)
        shutil.copy2(out_wav, preview_wav)
    if out_ogg:
        ffmpeg_bin = _find_ffmpeg()
        subprocess.run(
            [ffmpeg_bin, "-y", "-v", "error", "-i", out_wav, "-c:a", "libvorbis", "-q:a", "3", out_ogg],
            check=True,
        )
    print(f"[BGM]   {os.path.basename(xag_path)}@0x{start_off:X} -> {out_wav} ({n/44100:.2f}s stereo 44.1kHz, {os.path.getsize(out_wav)//1024} KB)")


def extract_xag_cutscene_audio(
    xag_path: str,
    start_off: int,
    duration_s: float,
    out_wav: str,
    src_rate: int = 48000,
    dst_rate: int = 44100,
    preview_wav: str = None,
):
    """Decodifica faixa de cutscene de .XAG PS2 (VAG ADPCM estereo 0x4000) com resample PS2 -> PSP 44.1 kHz."""
    block_sz = 0x4000
    max_src_samples = int(duration_s * src_rate)
    left, right = [], []
    ls1 = ls2 = rs1 = rs2 = 0.0

    with open(xag_path, "rb") as f:
        f.seek(start_off)
        while len(left) < max_src_samples:
            blk_l = f.read(block_sz)
            blk_r = f.read(block_sz)
            if len(blk_l) < 16 or len(blk_r) < 16:
                break
            dl, ls1, ls2, lend = decode_vag_stream_blocks(blk_l, ls1, ls2)
            dr, rs1, rs2, rend = decode_vag_stream_blocks(blk_r, rs1, rs2)
            left.extend(dl)
            right.extend(dr)
            if lend or rend:
                break

    n = min(len(left), len(right), max_src_samples)
    if n < 1024:
        raise RuntimeError(f"Faixa XAG curta/invalida em {xag_path}+0x{start_off:X} ({n} samples)")
    left, right = left[:n], right[:n]

    # Adapta taxa de amostragem PS2 (ex: 48 kHz) -> PSP nativo (44.1 kHz)
    if src_rate != dst_rate:
        left = resample_linear(left, src_rate, dst_rate)
        right = resample_linear(right, src_rate, dst_rate)

    # Fade curto nas pontas (80 ms) para evitar estalo no canal de hardware do PSP
    fade = min(int(0.08 * dst_rate), len(left) // 8)
    for i in range(fade):
        g = i / float(fade)
        left[i] = int(round(left[i] * g))
        right[i] = int(round(right[i] * g))
        left[-1 - i] = int(round(left[-1 - i] * g))
        right[-1 - i] = int(round(right[-1 - i] * g))

    write_stereo_wav(out_wav, left, right, rate=dst_rate, target_peak=23000, preview_copy=preview_wav)
    print(
        f"[CS-AUD] {os.path.basename(xag_path)}@0x{start_off:X} ({src_rate}Hz -> {dst_rate}Hz) -> "
        f"{out_wav} ({len(left) / float(dst_rate):.2f}s, {os.path.getsize(out_wav) // 1024} KB)"
    )


def extract_first_red_orb_card(dmc_data: str, out_dmct: str, preview_png: str = None):
    """Compoe tela classica do 1o Red Orb com 100% arte real da ISO: SH_IMG_U.ITM[0] + ITEM_BIG.ITM[2]."""
    def decode_itm_slot_rgba(itm_path: str, slot_idx: int):
        with open(itm_path, "rb") as f:
            d = f.read()
        pos, offs = 0, []
        while True:
            i = d.find(b"TIM2", pos)
            if i < 0:
                break
            offs.append(i)
            pos = i + 4
        s = offs[slot_idx]
        e = offs[slot_idx + 1] if (slot_idx + 1) < len(offs) else len(d)
        b = d[s:e]
        _, _, img_sz, hdr_sz, _, _, _, _, img_t, w, h = struct.unpack_from("<IIIHHBBBBHH", b, 16)
        pix_off = 16 + hdr_sz
        if img_t == 3:
            rgba = b[pix_off : pix_off + w * h * 4]
        elif img_t == 5:
            clut = unswizzle_ps2_clut256(b[pix_off + img_sz : pix_off + img_sz + 1024])
            rgba = indices_to_rgba(b[pix_off : pix_off + w * h], clut)
        else:
            raise RuntimeError(f"TIM2 img_t={img_t} nao suportado em {itm_path}")
        return w, h, rgba

    bw, bh, bg_rgba = decode_itm_slot_rgba(ci_path(dmc_data, "Status_u/sh_img_u.itm"), 0)
    ow, oh, orb_rgba = decode_itm_slot_rgba(ci_path(dmc_data, "Status/item_big.itm"), 2)

    # Monta canvas 480x272: fundo pergaminho gotico real + Red Orb gigante a esquerda com alpha blend
    cw, ch = 480, 272
    canvas = bytearray(cw * ch * 4)
    for y in range(ch):
        sy = min(bh - 1, int(y * bh / float(ch)))
        for x in range(cw):
            sx = min(bw - 1, int(x * bw / float(cw)))
            si = (sy * bw + sx) * 4
            di = (y * cw + x) * 4
            canvas[di + 0] = int(bg_rgba[si + 0] * 0.65)
            canvas[di + 1] = int(bg_rgba[si + 1] * 0.65)
            canvas[di + 2] = int(bg_rgba[si + 2] * 0.65)
            canvas[di + 3] = 255

    # Red Orb real (156x156) posicionado em x=26, y=54
    dst_sz = 156
    ox0, oy0 = 26, 54
    for dy in range(dst_sz):
        sy = min(oh - 1, int(dy * oh / float(dst_sz)))
        for dx in range(dst_sz):
            sx = min(ow - 1, int(dx * ow / float(dst_sz)))
            si = (sy * ow + sx) * 4
            a = orb_rgba[si + 3] / 255.0
            if a <= 0.02:
                continue
            di = ((oy0 + dy) * cw + (ox0 + dx)) * 4
            inv = 1.0 - a
            canvas[di + 0] = min(255, int(orb_rgba[si + 0] * a + canvas[di + 0] * inv))
            canvas[di + 1] = min(255, int(orb_rgba[si + 1] * a + canvas[di + 1] * inv))
            canvas[di + 2] = min(255, int(orb_rgba[si + 2] * a + canvas[di + 2] * inv))

    if preview_png:
        write_png_rgba(preview_png, cw, ch, bytes(canvas))
    save_dmct_5650_from_rgba(out_dmct, 512, 512, cw, ch, bytes(canvas), 480, 272)
    print(f"[UI]    SH_IMG_U.ITM[0] + ITEM_BIG.ITM[2] (Red Orb) -> {out_dmct}")


def extract_all_audio(dmc_data: str, out_audio_dir: str, preview_audio_dir: str = None):
    with open(ci_path(dmc_data, "Etc/first.dat"), "rb") as f:
        fd = f.read()

    bd9_off = 0x109000
    left = decode_vag(fd[bd9_off : bd9_off + 0x144C0])
    right = decode_vag(fd[bd9_off + 0x144C0 : bd9_off + 0x28980])
    prev = os.path.join(preview_audio_dir, "dmc_title.wav") if preview_audio_dir else None
    write_stereo_wav(os.path.join(out_audio_dir, "dmc_title.wav"), left, right, 44100, preview_copy=prev)
    print(f"[SFX]   first.dat Bank9 -> dmc_title.wav ({len(left)/44100:.2f}s stereo)")

    def dump_vagi_bank(raw_bytes: bytes, vagi_off: int, bd_off: int, bd_sz: int, mapping: dict):
        _, _, max_idx = struct.unpack_from("<8sII", raw_bytes, vagi_off)
        entries = []
        for i in range(max_idx + 1):
            eo = struct.unpack_from("<I", raw_bytes, vagi_off + 16 + i * 4)[0]
            if eo == 0xFFFFFFFF:
                continue
            addr, rate, _, _ = struct.unpack_from("<IHBB", raw_bytes, vagi_off + eo)
            entries.append((i, addr, rate))
        for idx, fname in mapping.items():
            if idx >= len(entries):
                continue
            _, addr, rate = entries[idx]
            nxt = entries[idx + 1][1] if (idx + 1) < len(entries) else bd_sz
            pcm = decode_vag(raw_bytes[bd_off + addr : bd_off + nxt])
            if pcm:
                pcm44 = resample_linear(pcm, rate, 44100)
                p_copy = os.path.join(preview_audio_dir, fname) if preview_audio_dir else None
                write_stereo_wav(os.path.join(out_audio_dir, fname), pcm44, pcm44, 44100, preview_copy=p_copy)
                print(f"[SFX]   bank[{idx}] ({rate}Hz) -> {fname} ({len(pcm44)/44100:.2f}s)")

    dump_vagi_bank(fd, 0xE1070, 0xE2800, 0x25850, {
        0: "menu_move.wav",
        1: "menu_ok.wav",
        4: "sword.wav",
        8: "gun.wav",
        5: "hit.wav",
    })

    majin_path = ci_path(dmc_data, "Etc/majin.se")
    with open(majin_path, "rb") as f:
        ms = f.read()
    bd_off = 0x1000
    if len(ms) > bd_off:
        dump_vagi_bank(ms, 0x870, bd_off, len(ms) - bd_off, {0: "dt.wav"})


def parse_t32_textures(t32_bytes: bytes, out_dir: str, prefix: str, max_tex_dim: int = 256, preview_dir: str = None):
    """Extrai texturas PSMT8/PSMT4 reais para .dmct (PSP) e .png (prova visual resolucao nativa)."""
    nt = struct.unpack_from("<I", t32_bytes, 0)[0]
    vram_buf = bytearray(4 * 1024 * 1024)
    cluts_by_dbp = {}
    clut_list = []
    off = 0
    while off + 16 <= len(t32_bytes):
        w0, w1, w2, w3 = struct.unpack_from("<4I", t32_bytes, off)
        if w1 == 0x10000000 and w2 == 0x0000000E:
            q = struct.unpack_from("<16I", t32_bytes, off + 16)
            dbp = q[1] & 0x3FFF
            dbw = (q[1] >> 16) & 0x3F
            rrw, rrh = q[8] & 0xFFF, q[9] & 0xFFF
            data_start = off + 0x60
            nbytes = rrw * rrh * 4
            blob = t32_bytes[data_start : data_start + nbytes]
            if rrw <= 16 and rrh <= 16:
                raw_clut = blob + b"\x00" * max(0, 1024 - len(blob))
                cluts_by_dbp[dbp] = raw_clut
                clut_list.append(raw_clut)
            else:
                write_psmct32_to_vram(vram_buf, dbp, dbw, rrw, rrh, blob)
            off = data_start + nbytes
            continue
        off += 16

    tex_files = []
    for i in range(nt):
        entry_off = 0x1C + i * 24
        if entry_off + 24 > len(t32_bytes):
            break
        u0, tex0_lo, tex0_hi, u3, u4, u5 = struct.unpack_from("<6I", t32_bytes, entry_off)
        tbp0 = tex0_lo & 0x3FFF
        tbw = (tex0_lo >> 14) & 0x3F
        psm = (tex0_lo >> 20) & 0x3F
        tw = (tex0_lo >> 26) & 0xF
        th = ((tex0_lo >> 30) & 0x3) | ((tex0_hi & 0x3) << 2)
        cbp = (tex0_hi >> 5) & 0x3FFF
        csa = (tex0_hi >> 24) & 0x1F
        orig_w = 1 << tw if 4 <= tw <= 9 else 128
        orig_h = 1 << th if 4 <= th <= 9 else 128

        raw_clut = cluts_by_dbp.get(cbp)
        if raw_clut is None and clut_list:
            raw_clut = clut_list[min(i, len(clut_list) - 1)]
        if raw_clut is None:
            raw_clut = bytes([255] * 1024)

        if psm == 0x14:
            orig_linear = read_psmt4_from_vram(vram_buf, tbp0, tbw, orig_w, orig_h)
            clut = unpack_ps2_clut16(raw_clut, csa)
        else:
            orig_linear = read_psmt8_from_vram(vram_buf, tbp0, tbw, orig_w, orig_h)
            clut = unswizzle_ps2_clut256(raw_clut)

        if preview_dir:
            png_name = f"{prefix}_t{i:02d}.png"
            write_png_rgba(os.path.join(preview_dir, png_name), orig_w, orig_h, indices_to_rgba(orig_linear, clut))

        w, h, linear = orig_w, orig_h, orig_linear
        while w > max_tex_dim or h > max_tex_dim:
            linear, w, h = downsample_indices_2x(linear, w, h)

        trans_count = 0
        for px_idx in linear[::4]:
            if clut[px_idx * 4 + 3] < 64:
                trans_count += 1
        has_cutout = trans_count > max(8, (len(linear) // 4) // 80)

        fname = f"{prefix}_t{i:02d}.dmct"
        out_path = os.path.join(out_dir, fname)
        if psm == 0x14:
            save_dmct_clut4(out_path, w, h, linear, clut)
        else:
            save_dmct_clut8(out_path, w, h, linear, clut)
        tex_files.append((fname, w, h, psm, has_cutout))
    return tex_files


def _decode_t32_to_rgba_layers(t32_bytes: bytes):
    """Decodifica T32 em (imagens 8-bit brutas, CLUTs por dbp) para atlas de UI/HUD."""
    nt = struct.unpack_from("<I", t32_bytes, 0)[0]
    vram_buf = bytearray(4 * 1024 * 1024)
    cluts = {}
    off = 0
    while off + 16 <= len(t32_bytes):
        w0, w1, w2, w3 = struct.unpack_from("<4I", t32_bytes, off)
        if w1 == 0x10000000 and w2 == 0x0000000E:
            q = struct.unpack_from("<16I", t32_bytes, off + 16)
            dbp = q[1] & 0x3FFF
            dbw = (q[1] >> 16) & 0x3F
            rrw, rrh = q[8] & 0xFFF, q[9] & 0xFFF
            blob = t32_bytes[off + 0x60 : off + 0x60 + rrw * rrh * 4]
            if rrw <= 16 and rrh <= 16:
                cluts[dbp] = unswizzle_ps2_clut256(blob + b"\x00" * max(0, 1024 - len(blob)))
            else:
                write_psmct32_to_vram(vram_buf, dbp, dbw, rrw, rrh, blob)
            off += 0x60 + rrw * rrh * 4
            continue
        off += 16
    tex_entries = []
    for i in range(nt):
        eo = 0x1C + i * 24
        if eo + 24 > len(t32_bytes):
            break
        u0, tlo, thi, u3, u4, u5 = struct.unpack_from("<6I", t32_bytes, eo)
        tbp0 = tlo & 0x3FFF
        tbw = (tlo >> 14) & 0x3F
        psm = (tlo >> 20) & 0x3F
        tw = (tlo >> 26) & 0xF
        th = ((tlo >> 30) & 0x3) | ((thi & 0x3) << 2)
        cbp = (thi >> 5) & 0x3FFF
        w, h = 1 << tw, 1 << th
        idx = read_psmt8_from_vram(vram_buf, tbp0, tbw, w, h)
        tex_entries.append((w, h, psm, cbp, idx))
    return tex_entries, cluts


def extract_hud_atlas(dmc_data: str, out_dmct: str, preview_hud_dir: str = None):
    """Monta atlas gotico 256x256 (GU_PSM_4444) real da HUD do DMC1 a partir de Status/cockpit*.t32."""
    cp1_path = ci_path(dmc_data, "Status/cockpit.t32")
    cp2_path = ci_path(dmc_data, "Status/cockpit2.t32")

    with open(cp1_path, "rb") as f:
        cp1_entries, cp1_cluts = _decode_t32_to_rgba_layers(f.read())
    with open(cp2_path, "rb") as f:
        cp2_entries, cp2_cluts = _decode_t32_to_rgba_layers(f.read())

    def apply_clut(entry, clut):
        w, h, _, _, idx = entry
        return w, h, bytearray(indices_to_rgba(idx, clut))

    def blit_rect(dst, dw, src, sw, sx0, sy0, rw, rh, dx0, dy0, alpha_fn=None):
        for y in range(rh):
            for x in range(rw):
                si = ((sy0 + y) * sw + (sx0 + x)) * 4
                r, g, b, a = src[si], src[si + 1], src[si + 2], src[si + 3]
                if alpha_fn is not None:
                    r, g, b, a = alpha_fn(r, g, b, a)
                if a <= 2:
                    continue
                di = ((dy0 + y) * dw + (dx0 + x)) * 4
                dst[di : di + 4] = bytes((r, g, b, a))

    def blit_scaled(dst, dw, src, sw, sx0, sy0, sw_r, sh_r, dx0, dy0, dw_r, dh_r):
        for y in range(dh_r):
            sy = sy0 + min(sh_r - 1, int(y * sh_r / float(dh_r)))
            for x in range(dw_r):
                sx = sx0 + min(sw_r - 1, int(x * sw_r / float(dw_r)))
                si = (sy * sw + sx) * 4
                a = src[si + 3]
                if a <= 4:
                    continue
                di = ((dy0 + y) * dw + (dx0 + x)) * 4
                dst[di : di + 4] = src[si : si + 4]

    atlas = bytearray(256 * 256 * 4)

    # 1) Moldura metalica da barra de vida e preenchimento sombreado (cockpit2[0])
    w2, h2, bar_rgba = apply_clut(cp2_entries[0], cp2_cluts[0])
    blit_rect(atlas, 256, bar_rgba, w2, 0, 0, 256, 24, 0, 0)
    blit_rect(atlas, 256, bar_rgba, w2, 0, 22, 155, 14, 0, 24)

    # 2) Brasao cranio gotico de cockpit[0]
    w1, h1, crest_rgba = apply_clut(cp1_entries[0], cp1_cluts[0])

    def crest_key(r, g, b, a):
        lum = max(r, g, b)
        if lum <= 18:
            return r, g, b, 0
        if lum < 40:
            return r, g, b, min(a, int((lum - 18) * 255 / 22))
        return r, g, b, a

    blit_rect(atlas, 256, crest_rgba, w1, 162, 0, 74, 48, 160, 40, crest_key)

    # 3) 5 Runas caligraficas Devil Trigger (32x32 em x=0,32,64,96,128, y=40..72)
    _, _, dt_rgba = apply_clut(cp1_entries[0], cp1_cluts[1])
    glyph_rects = [
        (4, 96, 28, 28),
        (36, 98, 28, 26),
        (64, 98, 32, 26),
        (0, 130, 32, 28),
        (142, 126, 32, 28),
    ]
    glow_rects = [
        (3, 60, 30, 28),
        (37, 60, 28, 28),
        (64, 60, 32, 28),
        (110, 56, 32, 30),
        (150, 56, 28, 30),
    ]
    for ri in range(5):
        tx = ri * 32
        ty = 40
        gx, gy, gw, gh = glyph_rects[ri]
        lx, ly, lw, lh = glow_rects[ri]
        ox_l = tx + (32 - lw) // 2
        oy_l = ty + (32 - lh) // 2
        for y in range(lh):
            for x in range(lw):
                px_d, py_d = ox_l + x, oy_l + y
                if 0 <= x < lw and 0 <= y < lh and 0 <= px_d < 256 and 0 <= py_d < 256:
                    si = ((ly + y) * w1 + (lx + x)) * 4
                    ga = min(195, int(dt_rgba[si + 3] * 0.78))
                    if ga > 4:
                        di = (py_d * 256 + px_d) * 4
                        atlas[di : di + 4] = bytes((175, 225, 255, ga))
        ox_g = tx + (32 - gw) // 2
        oy_g = ty + (32 - gh) // 2
        for y in range(gh):
            for x in range(gw):
                px_d, py_d = ox_g + x, oy_g + y
                si = ((gy + y) * w1 + (gx + x)) * 4
                sa = dt_rgba[si + 3]
                lum = max(dt_rgba[si], dt_rgba[si + 1], dt_rgba[si + 2])
                ga = min(255, (sa * lum) // 200)
                if ga > 8 and 0 <= px_d < 256 and 0 <= py_d < 256:
                    di = (py_d * 256 + px_d) * 4
                    old_a = atlas[di + 3]
                    new_a = max(old_a, ga)
                    t = ga / 255.0
                    atlas[di + 0] = min(255, int(atlas[di + 0] * (1.0 - t) + 255 * t))
                    atlas[di + 1] = min(255, int(atlas[di + 1] * (1.0 - t) + 255 * t))
                    atlas[di + 2] = min(255, int(atlas[di + 2] * (1.0 - t) + 255 * t))
                    atlas[di + 3] = new_a

    # 4) Red Orb icon de cockpit[1]
    w_orb, h_orb, orb_rgba = apply_clut(cp1_entries[1], cp1_cluts[2])
    for dy in range(36):
        sy = min(63, int(dy * 64 / 36.0))
        for dx in range(32):
            sx = 110 + min(57, int(dx * 58 / 32.0))
            si = (sy * w_orb + sx) * 4
            r, g, b, a = orb_rgba[si], orb_rgba[si + 1], orb_rgba[si + 2], orb_rgba[si + 3]
            if r < 68 and g < 22 and b < 36:
                continue
            key_a = 255 if r >= 100 else max(0, min(255, int((r - 68) * 255 / 32)))
            fa = min(a, key_a)
            if fa > 8:
                di = ((100 + dy) * 256 + (184 + dx)) * 4
                atlas[di : di + 4] = bytes((r, g, b, fa))

    # 5) Emblemas Stylish Rank de cockpit[2]
    w_st, h_st, st_rgba = apply_clut(cp1_entries[2], cp1_cluts[3])
    rank_src = [
        (71, 208, 80, 48),   # Dull
        (75, 158, 96, 50),   # Cool!
        (71, 108, 114, 50),  # Bravo!
        (42, 56, 144, 52),   # Absolute!
        (20, 0, 231, 56),    # Stylish!
    ]
    for idx_r, (rx, ry, rw, rh) in enumerate(rank_src):
        dw_r = min(160, max(56, int(rw * 30.0 / float(rh))))
        blit_scaled(atlas, 256, st_rgba, w_st, rx, ry, rw, rh, 0, 106 + idx_r * 30, dw_r, 30)

    if preview_hud_dir:
        write_png_rgba(os.path.join(preview_hud_dir, "cockpit2_t00_hpbar.png"), w2, h2, bytes(bar_rgba))
        write_png_rgba(os.path.join(preview_hud_dir, "cockpit_t00_runas_gargula.png"), w1, h1, bytes(crest_rgba))
        write_png_rgba(os.path.join(preview_hud_dir, "cockpit_t01_orbs.png"), w_orb, h_orb, bytes(orb_rgba))
        write_png_rgba(os.path.join(preview_hud_dir, "cockpit_t02_ranks.png"), w_st, h_st, bytes(st_rgba))
        write_png_rgba(os.path.join(preview_hud_dir, "hud_dmc1_atlas.png"), 256, 256, bytes(atlas))

    save_dmct_4444(out_dmct, 256, 256, bytes(atlas))
    print(f"[HUD]   cockpit.t32 + cockpit2.t32 -> {out_dmct} (256x256 GU_PSM_4444 = 128 KB VRAM)")


def pack_abgr8888(r: int, g: int, b: int, a: int = 255) -> int:
    return ((a & 0xFF) << 24) | ((b & 0xFF) << 16) | ((g & 0xFF) << 8) | (r & 0xFF)


def ensure_cw_winding(v0, v1, v2):
    e1x, e1y, e1z = v1[6] - v0[6], v1[7] - v0[7], v1[8] - v0[8]
    e2x, e2y, e2z = v2[6] - v0[6], v2[7] - v0[7], v2[8] - v0[8]
    cx = e1y * e2z - e1z * e2y
    cy = e1z * e2x - e1x * e2z
    cz = e1x * e2y - e1y * e2x
    nx = v0[3] + v1[3] + v2[3]
    ny = v0[4] + v1[4] + v2[4]
    nz = v0[5] + v1[5] + v2[5]
    if (cx * nx + cy * ny + cz * nz) > 0.0:
        return (v0, v2, v1), True
    return (v0, v1, v2), False


def export_obj_mtl(obj_path: str, submesh_buckets: dict, tex_png_dir: str):
    """Exporta Wavefront .OBJ + .MTL real com V invertido (1.0 - v) e CCW padrao."""
    os.makedirs(os.path.dirname(obj_path), exist_ok=True)
    mtl_path = os.path.splitext(obj_path)[0] + ".mtl"
    mtl_name = os.path.basename(mtl_path)

    mats = []
    seen_mats = {}
    for key in submesh_buckets:
        tname = key[0]
        if not tname:
            mat_id = "mat_untextured"
        else:
            mat_id = os.path.splitext(tname)[0]
        if mat_id not in seen_mats:
            seen_mats[mat_id] = (tname, (key[1] & SUBMESH_ALPHA_CUTOUT) != 0)
            mats.append(mat_id)

    with open(mtl_path, "w", encoding="utf-8") as mf:
        mf.write("# Devil May Cry 1 (PS2 Real Extraction)\n")
        for mat_id in mats:
            tname, is_cutout = seen_mats[mat_id]
            mf.write(f"newmtl {mat_id}\n")
            mf.write("Ka 0.25 0.25 0.25\n")
            mf.write("Kd 1.00 1.00 1.00\n")
            mf.write("Ks 0.05 0.05 0.05\n")
            mf.write("d 1.0\n")
            if tname:
                png_name = os.path.splitext(tname)[0] + ".png"
                if os.path.exists(os.path.join(tex_png_dir, png_name)):
                    mf.write(f"map_Kd {png_name}\n")
                    if is_cutout:
                        mf.write(f"map_d {png_name}\n")
            mf.write("\n")

    with open(obj_path, "w", encoding="utf-8") as of:
        of.write(f"# Devil May Cry 1 (PS2 Real Extraction)\nmtllib {mtl_name}\n")
        vi = 1
        cur_mat = None
        for key, verts in submesh_buckets.items():
            if not verts:
                continue
            tname = key[0]
            mat_id = os.path.splitext(tname)[0] if tname else "mat_untextured"
            if mat_id != cur_mat:
                of.write(f"usemtl {mat_id}\n")
                cur_mat = mat_id
            for t in range(0, len(verts) - 2, 3):
                # Inverte CW->CCW para visualizadores OBJ padrao
                v0, v1, v2 = verts[t], verts[t + 2], verts[t + 1]
                for v in (v0, v1, v2):
                    u, tv, _, nx, ny, nz, px, py, pz = v
                    of.write(f"v {px:.6f} {py:.6f} {pz:.6f}\n")
                    of.write(f"vt {u:.6f} {1.0 - tv:.6f}\n")
                    of.write(f"vn {nx:.6f} {ny:.6f} {nz:.6f}\n")
                of.write(f"f {vi}/{vi}/{vi} {vi+1}/{vi+1}/{vi+1} {vi+2}/{vi+2}/{vi+2}\n")
                vi += 3


def write_dmcm_v2(out_path: str, submesh_buckets: dict):
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    min_v = [1e9, 1e9, 1e9]
    max_v = [-1e9, -1e9, -1e9]
    submeshes = []
    all_verts = bytearray()
    voff = 0
    written_keys = []

    for key, verts in submesh_buckets.items():
        tex_name = key[0]
        flags = key[1]
        if not verts or len(submeshes) >= 96:
            continue
        for v in verts:
            u, tv, col, nx, ny, nz, px, py, pz = v
            if px < min_v[0]: min_v[0] = px
            if py < min_v[1]: min_v[1] = py
            if pz < min_v[2]: min_v[2] = pz
            if px > max_v[0]: max_v[0] = px
            if py > max_v[1]: max_v[1] = py
            if pz > max_v[2]: max_v[2] = pz
            all_verts += struct.pack("<ffIffffff", u, tv, col, nx, ny, nz, px, py, pz)
        submeshes.append((tex_name, voff, len(verts), flags))
        written_keys.append(key)
        voff += len(verts)

    hdr = struct.pack(
        "<4sHHIffffff",
        b"DMCM", 2, len(submeshes), voff,
        min_v[0], min_v[1], min_v[2],
        max_v[0], max_v[1], max_v[2],
    )
    with open(out_path, "wb") as f:
        f.write(hdr)
        for tex_name, off, cnt, flags in submeshes:
            tbytes = tex_name.encode("ascii", errors="ignore")[:31].ljust(32, b"\x00")
            f.write(struct.pack("<32sIII", tbytes, off, cnt, flags))
        f.write(all_verts)
    return voff // 3, len(submeshes), min_v, max_v, written_keys


def _wrap_pi(a: float) -> float:
    return ((a + math.pi) % (2.0 * math.pi)) - math.pi


def eval_hermite_track(frames, keys, frame_f: float) -> float:
    if not frames or not keys:
        return 0.0
    if frame_f <= frames[0] or len(frames) == 1:
        return _wrap_pi(keys[0][0])
    if frame_f >= frames[-1]:
        return _wrap_pi(keys[-1][0])
    for i in range(len(frames) - 1):
        f0, f1 = frames[i], frames[i + 1]
        if f0 <= frame_f <= f1:
            dt = float(max(1, f1 - f0))
            t = (frame_f - f0) / dt
            p0, _, m0 = keys[i]
            p1, m1, _ = keys[i + 1]
            t2 = t * t
            t3 = t2 * t
            h00 = 2.0 * t3 - 3.0 * t2 + 1.0
            h10 = t3 - 2.0 * t2 + t
            h01 = -2.0 * t3 + 3.0 * t2
            h11 = t3 - t2
            val = h00 * p0 + h10 * (m0 * dt) + h01 * p1 + h11 * (m1 * dt)
            # Protege contra overshoot de tangentes Hermite usando menor caminho angular
            lo, hi = min(p0, p1) - 0.85, max(p0, p1) + 0.85
            if not math.isfinite(val) or val < lo or val > hi:
                d = _wrap_pi(p1 - p0)
                val = p0 + d * t
            return _wrap_pi(val)
    return _wrap_pi(keys[-1][0])


def _eval_linear_track(frames, keys, frame_f: float) -> float:
    if not frames or not keys:
        return 0.0
    if frame_f <= frames[0] or len(frames) == 1:
        return keys[0][0]
    if frame_f >= frames[-1]:
        return keys[-1][0]
    for i in range(len(frames) - 1):
        f0, f1 = frames[i], frames[i + 1]
        if f0 <= frame_f <= f1:
            dt = float(f1 - f0)
            t = ((frame_f - f0) / dt) if dt > 0.0 else 0.0
            return keys[i][0] * (1.0 - t) + keys[i + 1][0] * t
    return keys[-1][0]


def _solve_2bone_leg_ik(hip_pos, ankle_tgt, l1: float, l2: float):
    """Resolve IK analitico de 2 ossos (coxa + canela) no espaco do personagem (+Z frente, -Y baixo)."""
    dx = ankle_tgt[0] - hip_pos[0]
    dy = ankle_tgt[1] - hip_pos[1]
    dz = ankle_tgt[2] - hip_pos[2]
    dist = math.sqrt(dx * dx + dy * dy + dz * dz)
    d = max(0.18, min(l1 + l2 - 0.004, dist))

    cos_knee = max(-1.0, min(1.0, (l1 * l1 + l2 * l2 - d * d) / (2.0 * l1 * l2)))
    rx_knee = math.pi - math.acos(cos_knee)  # >= 0: dobra o joelho para tras (-Z), apontando patela para +Z

    down = max(0.08, -dy)
    alpha_fwd = math.atan2(dz, down)
    cos_beta = max(-1.0, min(1.0, (l1 * l1 + d * d - l2 * l2) / (2.0 * l1 * d)))
    beta = math.acos(cos_beta)
    rx_thigh = -(alpha_fwd + beta)
    rz_thigh = max(-0.42, min(0.42, math.atan2(dx, down)))
    return rx_thigh, rz_thigh, rx_knee


def decode_ps2_anim_clip(pl: bytes, anim_idx: int, sample_step: int = 2):
    """Decodifica um clipe real de pl00.pld[06] para TODOS os 28 ossos (tronco/bracos + pelve/IK real das pernas)."""
    s6 = 0x042C20
    n_anim = struct.unpack_from("<I", pl, s6)[0]
    if anim_idx >= n_anim:
        return None
    off = struct.unpack_from("<I", pl, s6 + 4 + anim_idx * 4)[0]
    if off == 0:
        return None
    a = pl[s6 + off:]
    nframes = struct.unpack_from("<H", a, 0)[0]
    n_ch = a[2]
    if nframes == 0 or n_ch == 0 or n_ch > 48:
        return None
    cids = list(a[3 : 3 + n_ch])
    ptr_base = (3 + n_ch + 3) & ~3
    ptrs = struct.unpack_from(f"<{n_ch}I", a, ptr_base)

    def parse_3axes(p: int):
        if p == 0 or p + 12 > len(a):
            return None
        pos = p
        axes = []
        for _ in range(3):
            if pos + 4 > len(a):
                return None
            nk = struct.unpack_from("<H", a, pos)[0]
            pos += 2
            if nk == 0 or nk > 400 or pos + nk * 2 > len(a):
                return None
            fr = struct.unpack_from(f"<{nk}H", a, pos)
            pos = (pos + nk * 2 + 3) & ~3
            if pos + nk * 12 > len(a):
                return None
            ks = [struct.unpack_from("<3f", a, pos + k * 12) for k in range(nk)]
            pos += nk * 12
            axes.append((fr, ks))
        return axes

    raw_tracks = {}
    parsed_bones = {}
    for ci in range(n_ch):
        bid_raw = cids[ci]
        if bid_raw == 0xFF:
            continue
        axes = parse_3axes(ptrs[ci])
        if not axes:
            continue
        raw_tracks[bid_raw] = axes
        # Ossos superiores 1..18 (1-indexed em PL00.PLD[06]: 0x02=Waist .. 0x13=L Fingers B)
        if not (bid_raw & 0x80):
            bone_id = bid_raw - 1
            if 1 <= bone_id <= 18:
                parsed_bones[bone_id] = axes

    if not parsed_bones:
        return None

    scale = 0.002
    l1_leg, l2_leg = 0.4703, 0.4259

    out_frames = []
    f = 0
    while f < nframes:
        ff = float(f)
        pose = [(0.0, 0.0, 0.0)] * 28
        for bid, axes in parsed_bones.items():
            rx = eval_hermite_track(axes[0][0], axes[0][1], ff)
            ry = eval_hermite_track(axes[1][0], axes[1][1], ff)
            rz = eval_hermite_track(axes[2][0], axes[2][1], ff)
            if (math.isfinite(rx) and math.isfinite(ry) and math.isfinite(rz) and
                    abs(rx) < 12.0 and abs(ry) < 12.0 and abs(rz) < 12.0):
                pose[bid] = (rx, ry, rz)

        # Pelve real (0x94 -> bone 19) + deslocamento vertical real da pelve (0x01) em pose[0][1]
        root_x = root_z = 0.0
        if 0x80 in raw_tracks:
            ax80 = raw_tracks[0x80]
            root_x = _eval_linear_track(ax80[0][0], ax80[0][1], ff) * scale
            root_z = _eval_linear_track(ax80[2][0], ax80[2][1], ff) * scale

        pelv_dy = 0.0
        if 0x01 in raw_tracks:
            ax01 = raw_tracks[0x01]
            py_m = _eval_linear_track(ax01[1][0], ax01[1][1], ff) * scale
            if 0.35 <= py_m <= 1.65:
                pelv_dy = max(-0.32, min(0.28, py_m - 1.077))
        pose[0] = (0.0, pelv_dy, 0.0)

        if 0x94 in raw_tracks:
            ax94 = raw_tracks[0x94]
            px = max(-0.55, min(0.55, eval_hermite_track(ax94[0][0], ax94[0][1], ff)))
            py = max(-0.65, min(0.65, eval_hermite_track(ax94[1][0], ax94[1][1], ff)))
            pz = max(-0.45, min(0.45, eval_hermite_track(ax94[2][0], ax94[2][1], ff)))
            pose[19] = (px, py, pz)

        # IK analitico real das pernas Direita (0x17 -> bones 20,21,22,23) e Esquerda (0x1B -> bones 24,25,26,27)
        if 0x17 in raw_tracks:
            ax17 = raw_tracks[0x17]
            ak_x = _eval_linear_track(ax17[0][0], ax17[0][1], ff) * scale - root_x - 0.025
            ak_y = _eval_linear_track(ax17[1][0], ax17[1][1], ff) * scale + 0.115
            ak_z = _eval_linear_track(ax17[2][0], ax17[2][1], ff) * scale - root_z
            hip_r = (-0.1100, 1.0300 + pelv_dy, 0.0200)
            rxt, rzt, rxk = _solve_2bone_leg_ik(hip_r, (ak_x, ak_y, ak_z), l1_leg, l2_leg)
            pose[20] = (rxt - pose[19][0] * 0.6, 0.0, rzt - pose[19][2] * 0.5)
            pose[21] = (rxk, 0.0, 0.0)
            foot_rx = max(-0.65, min(0.65, -(pose[20][0] + rxk) * 0.65))
            pose[22] = (foot_rx, 0.0, 0.0)
            if 0x98 in raw_tracks:
                ax98 = raw_tracks[0x98]
                pose[23] = (max(-0.6, min(0.4, eval_hermite_track(ax98[0][0], ax98[0][1], ff))), 0.0, 0.0)

        if 0x1B in raw_tracks:
            ax1b = raw_tracks[0x1B]
            ak_x = _eval_linear_track(ax1b[0][0], ax1b[0][1], ff) * scale - root_x + 0.025
            ak_y = _eval_linear_track(ax1b[1][0], ax1b[1][1], ff) * scale + 0.115
            ak_z = _eval_linear_track(ax1b[2][0], ax1b[2][1], ff) * scale - root_z
            hip_l = (0.1100, 1.0300 + pelv_dy, 0.0200)
            lxt, lzt, lxk = _solve_2bone_leg_ik(hip_l, (ak_x, ak_y, ak_z), l1_leg, l2_leg)
            pose[24] = (lxt - pose[19][0] * 0.6, 0.0, lzt - pose[19][2] * 0.5)
            pose[25] = (lxk, 0.0, 0.0)
            foot_lx = max(-0.65, min(0.65, -(pose[24][0] + lxk) * 0.65))
            pose[26] = (foot_lx, 0.0, 0.0)
            if 0x1C in raw_tracks:
                ax1c = raw_tracks[0x1C]
                pose[27] = (max(-0.6, min(0.4, eval_hermite_track(ax1c[0][0], ax1c[0][1], ff))), 0.0, 0.0)

        out_frames.append(pose)
        f += sample_step
    return out_frames


def compute_coat_skirt_skin(wx: float, wy: float, wz: float) -> tuple:
    """Pesos suaves 3-bones da saia do sobretudo (sec[2]) acoplada a pelve (19), coxas (20/24) e canelas (21/25)."""
    if wy >= 1.04:
        return (19, 1, 19, 25, 6, 0)

    if wy >= 0.56:
        t = max(0.0, min(1.0, (1.04 - wy) / 0.48)) * 0.78
        w_pelvis = max(1, min(31, int(round(31.0 * (1.0 - t)))))
        w_leg = max(0, 31 - w_pelvis)
        if wx < -0.025:
            return (19, 20, 19, w_pelvis, w_leg, 0)
        if wx > 0.025:
            return (19, 24, 19, w_pelvis, w_leg, 0)
        w_r = w_leg // 2
        w_l = w_leg - w_r
        return (19, 20, 24, w_pelvis, w_r, w_l)

    s = max(0.0, min(1.0, (0.56 - wy) / 0.36))
    f_pelvis = 0.22 * (1.0 - 0.40 * s)
    f_shin = 0.36 * s
    f_thigh = max(0.0, 1.0 - f_pelvis - f_shin)
    w_p = max(1, int(round(31.0 * f_pelvis)))
    w_s = max(0, int(round(31.0 * f_shin)))
    w_t = max(0, 31 - w_p - w_s)
    if wx < -0.025:
        return (19, 20, 21, w_p, w_t, w_s)
    if wx > 0.025:
        return (19, 24, 25, w_p, w_t, w_s)
    w_leg_tot = max(0, 31 - w_p)
    w_r = w_leg_tot // 2
    w_l = w_leg_tot - w_r
    return (19, 20, 24, w_p, w_r, w_l)


def extract_dante_and_weapons(dmc_data: str, out_dir: str, preview_dir: str):
    with open(ci_path(dmc_data, "Pld/pl00.pld"), "rb") as f:
        pl = f.read()

    t32 = pl[0x144E60:0x176AC0]
    tex_files = parse_t32_textures(t32, out_dir, "dante", max_tex_dim=256, preview_dir=preview_dir)
    print(f"[DANTE] Extraidas {len(tex_files)} texturas PS2 nativas (256x256 PSMT8)")

    m0 = pl[0x30:0x37B60]
    # Todas as 17 submalhas humanas reais de Dante (inclui camadas do cabelo prateado 1,2,3,5, bota esq 11 e luvas 4,13; exclui apenas 17,18 DT)
    main_parts = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]
    hair_parts = {1, 2, 3, 5}
    coat_double_parts = {9, 14, 16}
    scale = 0.002

    buckets = {}
    skin_buckets = {}
    for p_idx in main_parts:
        sub_cnt, _, base_ptr, c, d = struct.unpack_from("<HHIII", m0, 8 + p_idx * 16)
        for sub_i in range(max(1, sub_cnt)):
            ptr = base_ptr + sub_i * 0x20
            vc, tex_idx = struct.unpack_from("<HH", m0, ptr)
            off_pos, off_nrm, off_uv, off_c4, off_st = struct.unpack_from("<5I", m0, ptr + 4)

            verts = []
            skins = []
            for k in range(vc):
                px, py, pz = struct.unpack_from("<3f", m0, off_pos + k * 12)
                nx, ny, nz = struct.unpack_from("<3f", m0, off_nrm + k * 12)
                u16, v16 = struct.unpack_from("<hh", m0, off_uv + k * 4)
                st_w = struct.unpack_from("<H", m0, off_st + k * 2)[0]
                b1 = m0[off_c4 + k * 4 + 1] // 4
                b2 = m0[off_c4 + k * 4 + 2] // 4
                b3 = m0[off_c4 + k * 4 + 3] // 4
                w1 = st_w & 0x1F
                w2 = (st_w >> 5) & 0x1F
                w3 = (st_w >> 10) & 0x1F
                if b1 == 0 or b1 >= 28:
                    b1 = 1
                if b2 == 0 or b2 >= 28:
                    b2, w2 = b1, 0
                if b3 == 0 or b3 >= 28:
                    b3, w3 = b1, 0
                if (w1 + w2 + w3) == 0:
                    w1, w2, w3 = 31, 0, 0
                verts.append((
                    u16 / 4096.0, v16 / 4096.0,
                    pack_abgr8888(255, 255, 255, 255),
                    nx, ny, nz,
                    px * scale, py * scale, pz * scale,
                    (st_w & 0x8000) != 0,
                ))
                skins.append((b1, b2, b3, w1, w2, w3))

            if tex_idx >= len(tex_files):
                tex_idx = 0
            tname = tex_files[tex_idx][0] if tex_files else ""
            sm_flags = SUBMESH_HAS_TEXTURE if tname else 0
            if p_idx in hair_parts:
                sm_flags |= SUBMESH_ALPHA_CUTOUT | SUBMESH_DOUBLE_SIDED
            elif p_idx in coat_double_parts:
                sm_flags |= SUBMESH_DOUBLE_SIDED

            key = (tname, sm_flags)
            buckets.setdefault(key, [])
            skin_buckets.setdefault(key, bytearray())
            dst = buckets[key]
            sdst = skin_buckets[key]

            for k in range(vc):
                if verts[k][9]:
                    continue
                if k >= 2:
                    v0, v1, v2 = verts[k - 2][:9], verts[k - 1][:9], verts[k][:9]
                    s0, s1, s2 = skins[k - 2], skins[k - 1], skins[k]
                    tri, swapped = ensure_cw_winding(v0, v1, v2)
                    dst.extend(tri)
                    if swapped:
                        sdst += struct.pack("<6B6B6B", *s0, *s2, *s1)
                    else:
                        sdst += struct.pack("<6B6B6B", *s0, *s1, *s2)

    # sec[2] de PL00.PLD: Saia/caudas longas do sobretudo vermelho de couro do Dante (410 verts / 376 tris)
    m2 = pl[0x03C070:0x03F780]
    sk0 = struct.unpack_from("<I", m0, 4)[0]
    v_off0 = struct.unpack_from("<I", m0, sk0 + 8)[0]
    b0_x, b0_y, b0_z, _ = struct.unpack_from("<4f", m0, sk0 + v_off0)
    b0_off = (b0_x * scale, b0_y * scale, b0_z * scale)

    _, ptr2, _, _ = struct.unpack_from("<4I", m2, 8)
    vc2, _ = struct.unpack_from("<HH", m2, ptr2)
    op2, on2, ou2, oc2, os2 = struct.unpack_from("<5I", m2, ptr2 + 4)

    coat_verts = []
    coat_skins = []
    for k in range(vc2):
        px, py, pz = struct.unpack_from("<3f", m2, op2 + k * 12)
        nx, ny, nz = struct.unpack_from("<3f", m2, on2 + k * 12)
        u16, v16 = struct.unpack_from("<HH", m2, ou2 + k * 4)
        st_w = struct.unpack_from("<H", m2, os2 + k * 2)[0]
        wx = px * scale + b0_off[0]
        wy = py * scale + b0_off[1]
        wz = pz * scale + b0_off[2]
        coat_verts.append((
            u16 / 4096.0, v16 / 4096.0,
            pack_abgr8888(255, 255, 255, 255),
            nx, ny, nz,
            wx, wy, wz,
            (st_w & 0x8000) != 0,
        ))
        coat_skins.append(compute_coat_skirt_skin(wx, wy, wz))

    coat_tex = tex_files[1][0] if len(tex_files) > 1 else ""
    coat_key = (coat_tex, (SUBMESH_HAS_TEXTURE | SUBMESH_DOUBLE_SIDED) if coat_tex else SUBMESH_DOUBLE_SIDED)
    buckets.setdefault(coat_key, [])
    skin_buckets.setdefault(coat_key, bytearray())
    cdst = buckets[coat_key]
    csdst = skin_buckets[coat_key]
    for k in range(vc2):
        if coat_verts[k][9]:
            continue
        if k >= 2:
            v0, v1, v2 = coat_verts[k - 2][:9], coat_verts[k - 1][:9], coat_verts[k][:9]
            s0, s1, s2 = coat_skins[k - 2], coat_skins[k - 1], coat_skins[k]
            tri, swapped = ensure_cw_winding(v0, v1, v2)
            cdst.extend(tri)
            if swapped:
                csdst += struct.pack("<6B6B6B", *s0, *s2, *s1)
            else:
                csdst += struct.pack("<6B6B6B", *s0, *s1, *s2)

    tris, nsub, bmin, bmax, wkeys = write_dmcm_v2(os.path.join(out_dir, "dante.dmcm"), buckets)
    export_obj_mtl(os.path.join(preview_dir, "dante.obj"), buckets, preview_dir)
    all_skin = bytearray()
    for key in wkeys:
        all_skin += skin_buckets[key]
    with open(os.path.join(out_dir, "dante_skin.bin"), "wb") as sf:
        sf.write(struct.pack("<4sII", b"DMCS", 1, len(all_skin) // 6))
        sf.write(all_skin)
    print(f"[DANTE] pl00.pld (sec[0]+sec[2]) -> dante.dmcm + dante.obj ({tris * 3} verts, {tris} tris, {nsub} submeshes, Y=[{bmin[1]:.2f}..{bmax[1]:.2f}m])")

    # 14 clipes reais de corpo inteiro (28 ossos) de PL00.PLD[06]:
    # [0]=Idle(1), [1]=Walk(1), [2]=Run(3), [3..5]=Combos(131,193,203), [6]=Jump(67), [7]=Dodge(155),
    # [8]=HighTime(211), [9]=Stinger(137), [10]=HelmBreaker(195), [11]=Shoot(171), [12]=Hitstun(167), [13]=Death(161)
    clip_map = [1, 1, 3, 131, 193, 203, 67, 155, 211, 137, 195, 171, 167, 161]
    baked_clips = []
    for cid in clip_map:
        frames = decode_ps2_anim_clip(pl, cid, sample_step=2)
        if not frames:
            frames = [[(0.0, 0.0, 0.0)] * 28]
        baked_clips.append(frames)
    with open(os.path.join(out_dir, "dante_anims.bin"), "wb") as af:
        af.write(struct.pack("<4sHH", b"DMCA", 1, len(baked_clips)))
        for frames in baked_clips:
            af.write(struct.pack("<HH", len(frames), 30))
            for pose in frames:
                for b in range(28):
                    af.write(struct.pack("<3f", pose[b][0], pose[b][1], pose[b][2]))
    print(f"[DANTE] pl00.pld[06] -> dante_anims.bin ({len(baked_clips)} clipes reais PS2: {[len(c) for c in baked_clips]} frames)")

    def extract_weapon(rel_path: str, base_off: int, md_idx: int, t32_idx: int, out_stem: str, tex_dim: int):
        p = ci_path(dmc_data, rel_path)
        with open(p, "rb") as f:
            wd = f.read()
        cnt = struct.unpack_from("<I", wd, base_off)[0]
        offs = list(struct.unpack_from(f"<{cnt}I", wd, base_off + 4)) + [len(wd) - base_off]
        md_s = base_off + offs[md_idx]
        md_e = base_off + next((x for x in offs[md_idx + 1:] if x > offs[md_idx]), len(wd) - base_off)
        t32_s = base_off + offs[t32_idx]
        t32_e = base_off + next((x for x in offs[t32_idx + 1:] if x > offs[t32_idx]), len(wd) - base_off)
        wtex = parse_t32_textures(wd[t32_s:t32_e], out_dir, out_stem, max_tex_dim=tex_dim, preview_dir=preview_dir)
        wm = wd[md_s:md_e]
        np_w = wm[0]
        wbuckets = {}
        for i in range(np_w):
            sub_cnt, _, base_ptr, c, d = struct.unpack_from("<HHIII", wm, 8 + i * 16)
            for sub_i in range(max(1, sub_cnt)):
                ptr = base_ptr + sub_i * 0x20
                vc, tid = struct.unpack_from("<HH", wm, ptr)
                op, on, ou, oc, os_ = struct.unpack_from("<5I", wm, ptr + 4)
                sv = []
                for k in range(vc):
                    px, py, pz = struct.unpack_from("<3f", wm, op + k * 12)
                    nx, ny, nz = struct.unpack_from("<3f", wm, on + k * 12)
                    u16, v16 = struct.unpack_from("<hh", wm, ou + k * 4)
                    st_w = struct.unpack_from("<H", wm, os_ + k * 2)[0]
                    sv.append((
                        u16 / 4096.0, v16 / 4096.0,
                        pack_abgr8888(255, 255, 255, 255),
                        nx, ny, nz,
                        px * scale, py * scale, pz * scale,
                        (st_w & 0x8000) != 0,
                    ))
                tname = wtex[min(tid, len(wtex) - 1)][0] if wtex else ""
                key = (tname, SUBMESH_HAS_TEXTURE if tname else 0)
                wbuckets.setdefault(key, [])
                for k in range(vc):
                    if sv[k][9]:
                        continue
                    if k >= 2:
                        tri, _ = ensure_cw_winding(sv[k - 2][:9], sv[k - 1][:9], sv[k][:9])
                        wbuckets[key].extend(tri)
        wtris, wsub, _, _, _ = write_dmcm_v2(os.path.join(out_dir, f"{out_stem}.dmcm"), wbuckets)
        export_obj_mtl(os.path.join(preview_dir, f"{out_stem}.obj"), wbuckets, preview_dir)
        print(f"[WEAP]  {rel_path} -> {out_stem}.dmcm + {out_stem}.obj ({wtris * 3} verts, {wtris} tris, {wsub} submeshes)")

    extract_weapon("Pld/pw06.pwd", 0x0, 0, 3, "sword", 256)
    extract_weapon("Pld/pw01.pws", 0x800, 0, 3, "gun", 128)


def extract_emd_model(
    dmc_data: str,
    emd_rel: str,
    out_dir: str,
    out_stem: str,
    tex_prefix: str,
    preview_dir: str,
    max_tex_dim: int = 128,
):
    p = ci_path(dmc_data, emd_rel)
    with open(p, "rb") as f:
        em = f.read()
    cnt = struct.unpack_from("<I", em, 0x800)[0]
    offs = list(struct.unpack_from(f"<{cnt}I", em, 0x804))
    md_s = 0x800 + offs[0]
    md_e = 0x800 + next((x for x in offs[1:] if x > offs[0]), len(em) - 0x800)
    t32_s = 0x800 + offs[14]
    etex = parse_t32_textures(em[t32_s:], out_dir, tex_prefix, max_tex_dim=max_tex_dim, preview_dir=preview_dir)
    md = em[md_s:md_e]
    np_ = md[0]
    scale = 0.002

    min_y = 1e9
    for i in range(np_):
        a, ptr, c, d = struct.unpack_from("<4I", md, 8 + i * 16)
        if ptr == 0 or ptr + 24 > len(md):
            continue
        vc, _ = struct.unpack_from("<HH", md, ptr)
        op = struct.unpack_from("<I", md, ptr + 4)[0]
        if op + vc * 12 > len(md):
            continue
        for k in range(vc):
            _, py, _ = struct.unpack_from("<3f", md, op + k * 12)
            if py * scale < min_y:
                min_y = py * scale
    y_shift = -min_y if min_y < 1e8 else 0.0

    buckets = {}
    for i in range(np_):
        a, ptr, c, d = struct.unpack_from("<4I", md, 8 + i * 16)
        if ptr == 0 or ptr + 24 > len(md):
            continue
        vc, tid = struct.unpack_from("<HH", md, ptr)
        op, on, ou, oc, os_ = struct.unpack_from("<5I", md, ptr + 4)
        if vc < 3 or op + vc * 12 > len(md) or on + vc * 12 > len(md) or ou + vc * 4 > len(md) or os_ + vc * 2 > len(md):
            continue
        ev = []
        for k in range(vc):
            px, py, pz = struct.unpack_from("<3f", md, op + k * 12)
            nx, ny, nz = struct.unpack_from("<3f", md, on + k * 12)
            u16, v16 = struct.unpack_from("<HH", md, ou + k * 4)
            st_w = struct.unpack_from("<H", md, os_ + k * 2)[0]
            ev.append((
                u16 / 4096.0, v16 / 4096.0,
                pack_abgr8888(255, 255, 255, 255),
                nx, ny, nz,
                px * scale, py * scale + y_shift, pz * scale,
                (st_w & 0x8000) != 0,
            ))
        tname = etex[min(tid, len(etex) - 1)][0] if etex else ""
        key = (tname, SUBMESH_HAS_TEXTURE if tname else 0)
        buckets.setdefault(key, [])
        for k in range(vc):
            if ev[k][9]:
                continue
            if k >= 2:
                tri, _ = ensure_cw_winding(ev[k - 2][:9], ev[k - 1][:9], ev[k][:9])
                buckets[key].extend(tri)

    tris, nsub, bmin, bmax, _ = write_dmcm_v2(os.path.join(out_dir, f"{out_stem}.dmcm"), buckets)
    export_obj_mtl(os.path.join(preview_dir, f"{out_stem}.obj"), buckets, preview_dir)
    vram_kb = sum(
        (w * h // 2 if psm == 0x14 else w * h)
        for (_, w, h, psm, _) in etex
    ) / 1024.0
    print(f"[EMD]   {emd_rel} -> {out_stem}.dmcm: {tris} tris, {nsub} submeshes, {len(etex)} tex ({vram_kb:.1f} KB VRAM), Y=[{bmin[1]:.2f}..{bmax[1]:.2f}m]")


def extract_marionette(dmc_data: str, out_dir: str, preview_dir: str):
    extract_emd_model(dmc_data, "Emd/em02.emd", out_dir, "marionette", "mari", preview_dir, max_tex_dim=128)


OFFICE_CUTSCENE_ROOM = {
    "idx": 99,
    "fsd": "r002.fsd",
    "include_c2000": True,
    "dir": "rooms/r00d_office",
    "room_id": "r00d_office",
    "preview_dir": "room_r002_office",
    "obj_name": "room_r002_office.obj",
    "comment": "Escritorio do Dante (R002.FSD) - Cutscene In-Engine Dante vs Trish",
    "spawn": "-5.20 0.00 0.00 1.57",
    "bounds": "-12.50 -2.00 -5.20  3.00 4.00 5.40",
    "doors": [],
    "orbs": [],
    "key_item": "",
    "enemies": [],
    "fog": "18 14 22  18.0 62.0",
    "ambient": "135 120 112",
    "light0": "-0.35 0.85 0.40  255 215 170",
    "light1": "0.60 0.35 -0.70  115 155 240",
}


def extract_office_cutscene_assets(dmc_data: str, proj_assets: str, preview_root: str):
    """Extrai os assets reais da cutscene in-engine do escritorio (R002.FSD + Trish EM24 + Moto EM40 + Audio 44.1kHz)."""
    cs_dir = os.path.join(proj_assets, "cutscenes")
    cs_prev = os.path.join(preview_root, "office_cutscene")
    os.makedirs(cs_dir, exist_ok=True)
    extract_fsd_room(dmc_data, OFFICE_CUTSCENE_ROOM, proj_assets, preview_root, max_tex_dim=128)
    extract_emd_model(dmc_data, "Emd/em24.emd", cs_dir, "trish", "trish", os.path.join(cs_prev, "trish"), max_tex_dim=128)
    extract_emd_model(dmc_data, "Emd/em40.emd", cs_dir, "trish_bike", "bike", os.path.join(cs_prev, "bike"), max_tex_dim=128)
    extract_xag_cutscene_audio(
        ci_path(dmc_data, "Ads/event.xag"),
        start_off=0x000000,
        duration_s=21.0,
        out_wav=os.path.join(cs_dir, "trish_office_fight.wav"),
        src_rate=48000,
        dst_rate=44100,
        preview_wav=os.path.join(cs_prev, "trish_office_fight.wav"),
    )


def extract_fsd_cameras(fsd_bytes: bytes) -> list:
    """Decodifica a tabela real sec[2] de cameras fixas do PS2 (.FSD)."""
    cnt = struct.unpack_from("<I", fsd_bytes, 0x800)[0]
    offs = list(struct.unpack_from(f"<{cnt}I", fsd_bytes, 0x804))
    s2 = fsd_bytes[0x800 + offs[2] : 0x800 + offs[3]]
    cams = []
    pos = 0x10
    while pos + 0xB0 <= len(s2):
        qs = [struct.unpack_from("<4f", s2, pos + i * 16) for i in range(11)]
        if (abs(qs[0][3] - 1.0) < 1e-4 and abs(qs[1][3] - 1.0) < 1e-4 and
                all(abs(qs[k][3]) < 1e-4 for k in range(2, 8))):
            mn = [min(qs[0][k], qs[1][k]) * 0.002 for k in range(3)]
            mx = [max(qs[0][k], qs[1][k]) * 0.002 for k in range(3)]
            focal = qs[8][1]
            e = [qs[9][k] * 0.002 for k in range(3)]
            t = [qs[10][k] * 0.002 for k in range(3)]
            if (200.0 <= focal <= 3000.0 and
                    all(math.isfinite(v) and abs(v) < 500.0 for v in mn + mx + e + t) and
                    math.dist(e, t) > 0.25):
                fov = max(35.0, min(85.0, math.degrees(2.0 * math.atan(448.0 / focal))))
                cams.append({
                    "id": len(cams),
                    "min": mn,
                    "max": mx,
                    "eye": e,
                    "tgt": t,
                    "fov": fov,
                    "track": 0.12,
                })
            pos += 11 * 16
        else:
            pos += 16
    return cams


MISSION1_ROOMS = [
    {
        "idx": 0,
        "fsd": "r121.fsd",
        "dir": "rooms/r121_exterior",
        "room_id": "r121_exterior",
        "preview_dir": "room0_r121_exterior",
        "obj_name": "room_r121_exterior.obj",
        "comment": "Exterior do Castelo (Ilha Mallet - Ponte e Portoes)",
        "spawn": "17.90 -7.06 5.22 -1.50",
        "bounds": "-42.00 -9.00 -6.00 26.00 24.00 32.50",
        "doors": [
            # door x y z radius tgt sx sy sz syaw seal_orbs req_key req_clear mission_end
            "-34.82 1.60 27.21 2.20 1  -5.50 0.00 -17.40 0.00  0 0 0 0",
        ],
        "orbs": [
            "8.00 -6.70 4.50 2",
            "0.00 -5.30 4.50 3",
            "-8.00 -5.30 8.40 5",
            "-16.00 -4.00 8.00 3",
            "-24.00 -2.50 8.00 3",
            "-28.00 0.40 16.00 4",
            "-32.00 0.80 24.00 5",
        ],
        "key_item": "",
        "enemies": [],
        "fog": "16 20 26 12.0 78.0",
        "ambient": "74 78 90",
        "light0": "-12.00 6.00 12.00 230 205 188",
        "light1": "-0.35 0.90 0.25 110 132 152",
    },
    {
        "idx": 1,
        "fsd": "r100.fsd",
        "dir": "rooms/r100_hall",
        "room_id": "r100_hall",
        "preview_dir": "room1_r100_hall",
        "obj_name": "room_r100_hall.obj",
        "comment": "Salao Principal do Castelo",
        "spawn": "-5.50 0.00 -17.40 0.00",
        "bounds": "-16.40 -0.20 -19.00 16.40 24.00 18.60",
        "doors": [
            "0.50 0.00 -17.60 2.00 0  -33.20 1.40 25.50 2.55  0 0 0 0",
            "0.10 0.00 17.90 2.00 2   4.28 0.00 -12.65 0.00 45 0 0 0",
            "15.98 0.00 10.47 1.90 5  4.60 0.00 -11.50 0.00  0 1 0 0",
        ],
        "orbs": [
            "0.00 0.00 -8.00 5",
            "-7.50 0.00 0.00 5",
            "7.50 0.00 0.00 5",
            "-6.00 3.00 10.00 5",
            "6.00 3.00 10.00 5",
            "-0.93 11.20 0.57 10",
        ],
        "key_item": "",
        "enemies": [],
        "fog": "20 24 22 6.0 34.0",
        "ambient": "76 78 84",
        "light0": "-2.40 3.20 7.20 245 205 178",
        "light1": "-0.40 0.85 0.35 102 128 134",
    },
    {
        "idx": 2,
        "fsd": "r101.fsd",
        "dir": "rooms/r101_corridor",
        "room_id": "r101_corridor",
        "preview_dir": "room2_r101_corridor",
        "obj_name": "room_r101_corridor.obj",
        "comment": "Corredor Leste das Armaduras",
        "spawn": "4.28 0.00 -12.65 0.00",
        "bounds": "-1.00 -2.00 -14.40 9.40 6.00 0.00",
        "doors": [
            "4.51 0.00 -13.80 1.65 1  0.10 0.00 16.30 3.14159  0 0 0 0",
            "9.01 0.00 -8.77 1.65 3   0.80 0.00 -10.00 1.5708  0 0 0 0",
        ],
        "orbs": [
            "1.20 0.00 -2.20 5",
        ],
        "key_item": "",
        "enemies": [],
        "fog": "18 20 22 5.5 28.0",
        "ambient": "74 74 82",
        "light0": "4.40 3.00 -6.00 240 198 170",
        "light1": "-0.30 0.85 0.35 100 118 128",
    },
    {
        "idx": 3,
        "fsd": "r103.fsd",
        "dir": "rooms/r103_tower",
        "room_id": "r103_tower",
        "preview_dir": "room3_r103_tower",
        "obj_name": "room_r103_tower.obj",
        "comment": "Torre da Escadaria Quebrada",
        "spawn": "0.80 0.00 -10.00 1.5708",
        "bounds": "-2.20 -0.50 -16.80 6.50 14.50 0.80",
        "doors": [
            "0.15 0.00 -10.00 1.55 2  8.00 0.00 -8.77 -1.5708  0 0 0 0",
            "0.29 6.00 -9.93 1.65 4   8.20 0.00 -8.60 -1.5708  0 0 0 0",
        ],
        "orbs": [
            "2.00 0.60 -15.50 3",
            "4.00 1.80 -14.00 3",
            "0.30 3.50 -13.50 4",
        ],
        "key_item": "",
        "enemies": [],
        "fog": "18 22 24 5.5 30.0",
        "ambient": "76 78 86",
        "light0": "2.40 6.00 -8.00 245 205 178",
        "light1": "-0.40 0.85 0.35 102 126 138",
    },
    {
        "idx": 4,
        "fsd": "r11c.fsd",
        "dir": "rooms/r11c_bedroom",
        "room_id": "r11c_bedroom",
        "preview_dir": "room4_r11c_bedroom",
        "obj_name": "room_r11c_bedroom.obj",
        "comment": "Quarto Superior - Rusty Key e Primeiro Encontro",
        "spawn": "8.20 0.00 -8.60 -1.5708",
        "bounds": "-0.40 -1.00 -13.50 10.20 6.00 0.40",
        "doors": [
            "8.98 0.00 -8.52 1.65 3  1.00 6.00 -9.93 1.5708  0 0 1 0",
        ],
        "orbs": [
            "0.90 0.00 -3.32 10",
        ],
        "key_item": "7.49 0.00 -3.70",
        "enemies": [
            "3.68 0.00 -6.26",
            "5.29 0.00 -6.22",
            "4.48 0.00 -9.20",
        ],
        "fog": "22 18 20 5.0 26.0",
        "ambient": "78 72 78",
        "light0": "4.50 3.20 -6.20 245 196 172",
        "light1": "-0.35 0.85 0.35 110 112 128",
    },
    {
        "idx": 5,
        "fsd": "r11b.fsd",
        "dir": "rooms/r11b_biplane",
        "room_id": "r11b_biplane",
        "preview_dir": "room5_r11b_biplane",
        "obj_name": "room_r11b_biplane.obj",
        "comment": "Salao do Biplano - Sala Final da Missao 1",
        "spawn": "4.60 0.00 -11.50 0.00",
        "bounds": "-0.40 -1.00 -15.60 22.00 12.50 0.40",
        "doors": [
            "4.00 0.00 -11.99 1.65 1  14.80 0.00 10.47 -1.5708  0 0 1 0",
            "10.16 0.00 -14.90 1.95 1  0.00 0.00 0.00 0.00      0 0 1 1",
        ],
        "orbs": [],
        "key_item": "",
        "enemies": [
            "6.00 0.00 -3.20",
            "8.59 0.00 -2.00",
            "14.20 0.00 -7.91",
            "13.50 0.00 -10.50",
        ],
        "fog": "20 20 24 6.0 34.0",
        "ambient": "76 76 84",
        "light0": "10.00 4.50 -7.00 245 205 178",
        "light1": "-0.40 0.85 0.35 102 128 134",
    },
]


def extract_fsd_room(dmc_data: str, spec: dict, proj_assets: str, preview_root: str, max_tex_dim: int = 128):
    fsd_name = spec["fsd"]
    out_dir = os.path.join(proj_assets, spec["dir"])
    preview_dir = os.path.join(preview_root, spec["preview_dir"])
    room_id = spec["room_id"]
    preview_obj_name = spec["obj_name"]

    with open(ci_path(dmc_data, f"Fsd/{fsd_name}"), "rb") as f:
        fsd = f.read()
    cnt = struct.unpack_from("<I", fsd, 0x800)[0]
    offs = list(struct.unpack_from(f"<{cnt}I", fsd, 0x804))
    rm_s = 0x800 + offs[14]
    rm_e = 0x800 + next((x for x in offs[15:] if x > offs[14]), len(fsd) - 0x800)
    t32_s = 0x800 + offs[27]

    tex_files = parse_t32_textures(fsd[t32_s:], out_dir, room_id, max_tex_dim=max_tex_dim, preview_dir=preview_dir)
    real_cams = extract_fsd_cameras(fsd)

    rm = fsd[rm_s:rm_e]
    w0 = struct.unpack_from("<I", rm, 0)[0]
    n_parts = w0 & 0xFFFF
    scale = 0.002

    include_c2000 = bool(spec.get("include_c2000", False))
    part_zs = []
    for i in range(n_parts):
        a, ptr, c, _ = struct.unpack_from("<4I", rm, 8 + i * 32)
        if ptr == 0 or ptr + 32 >= len(rm) or ((not include_c2000) and (c & 0x002000)):
            continue
        h = struct.unpack_from("<6h", rm, 8 + i * 32 + 16)
        part_zs.append(((h[4] + h[5]) * 0.5) * scale)
    mid_z = (min(part_zs) + max(part_zs)) * 0.5 if part_zs else 0.0

    buckets = {}
    up_y = Counter()

    for i in range(n_parts):
        a, ptr, c, _ = struct.unpack_from("<4I", rm, 8 + i * 32)
        if ptr == 0 or ptr + 32 >= len(rm):
            continue
        lo16 = a & 0xFFFF
        if lo16 == 0 or ((not include_c2000) and (c & 0x002000)):
            continue

        hb = struct.unpack_from("<6h", rm, 8 + i * 32 + 16)
        cx = (hb[0] + hb[1]) * 0.5
        cy = (hb[2] + hb[3]) * 0.5
        cz = (hb[4] + hb[5]) * 0.5

        cur = ptr
        for _ in range(lo16):
            if cur + 0x20 > len(rm):
                break
            h16 = struct.unpack_from("<16H", rm, cur)
            vc, tid = h16[0], h16[1]
            pos_off = cur + h16[2] * 16
            nrm_off = cur + h16[3] * 16
            uv_off = cur + h16[4] * 16
            col_off = cur + h16[5] * 16
            step = h16[7] * 16
            cur += max(32, step)

            if vc < 3 or col_off + vc * 4 > len(rm):
                continue

            if tid < len(tex_files):
                tname, _, _, _, has_cutout = tex_files[tid]
            elif tex_files:
                tname, _, _, _, has_cutout = tex_files[0]
            else:
                tname, has_cutout = "", False

            sm_flags = (SUBMESH_HAS_TEXTURE if tname else 0) | SUBMESH_UNLIT
            if has_cutout:
                sm_flags |= SUBMESH_ALPHA_CUTOUT

            verts = []
            for k in range(vc):
                px, py, pz = struct.unpack_from("<3f", rm, pos_off + k * 12)
                nx, ny, nz = struct.unpack_from("<3f", rm, nrm_off + k * 12)
                u16, v16 = struct.unpack_from("<hh", rm, uv_off + k * 4)
                r, g, b, flg = rm[col_off + k * 4 : col_off + k * 4 + 4]
                col = pack_abgr8888(
                    min(255, int(r * 1.18 + 12)),
                    min(255, int(g * 1.24 + 14)),
                    min(255, int(b * 1.14 + 12)),
                    255,
                )
                sx = (px + cx) * scale
                sy = (py + cy) * scale
                sz = (pz + cz) * scale
                if ny > 0.80:
                    up_y[round(sy, 1)] += 1
                verts.append((
                    u16 / 4096.0, v16 / 4096.0, col,
                    nx, ny, nz,
                    sx, sy, sz,
                    flg,
                ))

            for k in range(vc):
                if (k % 68) < 2:
                    continue
                flg = verts[k][9]
                if (flg & 2) != 0:
                    continue
                v0, v1, v2 = verts[k - 2][:9], verts[k - 1][:9], verts[k][:9]
                e0 = math.dist(v0[6:9], v1[6:9])
                e1 = math.dist(v1[6:9], v2[6:9])
                e2 = math.dist(v2[6:9], v0[6:9])
                if max(e0, e1, e2) > 12.0 or min(e0, e1, e2) < 1e-4:
                    continue

                tri_in = (v0, v1, v2) if (flg & 1) == 0 else (v0, v2, v1)
                tri, _ = ensure_cw_winding(tri_in[0], tri_in[1], tri_in[2])
                z_half = 0 if ((tri[0][8] + tri[1][8] + tri[2][8]) / 3.0) < mid_z else 1
                key = (tname, sm_flags, z_half)
                buckets.setdefault(key, []).extend(tri)

    tris, nsub, bmin, bmax, _ = write_dmcm_v2(os.path.join(out_dir, "room.dmcm"), buckets)
    export_obj_mtl(os.path.join(preview_dir, preview_obj_name), buckets, preview_dir)

    cam_txt_path = os.path.join(preview_dir, "cameras.txt")
    with open(cam_txt_path, "w", encoding="utf-8") as cf:
        cf.write(f"# Cameras reais sec[2] de Fsd/{fsd_name} ({len(real_cams)} decodificadas)\n")
        for c in real_cams:
            mn, mx, e, t = c["min"], c["max"], c["eye"], c["tgt"]
            cf.write(
                f"cam[{c['id']:02d}] AABB=[({mn[0]:.2f},{mn[1]:.2f},{mn[2]:.2f})..({mx[0]:.2f},{mx[1]:.2f},{mx[2]:.2f})] "
                f"eye=({e[0]:.2f},{e[1]:.2f},{e[2]:.2f}) tgt=({t[0]:.2f},{t[1]:.2f},{t[2]:.2f}) fov={c['fov']:.1f}\n"
            )

    rel_model = f"assets/rooms/{os.path.basename(out_dir)}/room.dmcm"
    cfg_path = os.path.join(out_dir, "room.cfg")
    cams_selected = real_cams[:64]

    lines = [
        f"# Sala real extraida de Devil May Cry 1 (USA) - Fsd/{fsd_name.upper()} ({spec['comment']})\n",
        f"room_name {room_id}\n",
        f"model {rel_model}\n",
        f"spawn {spec['spawn']}\n",
        f"bounds {spec['bounds']}\n",
    ]
    for dl in spec["doors"]:
        lines.append(f"door {dl}\n")
    for ob in spec["orbs"]:
        lines.append(f"orb {ob}\n")
    if spec["key_item"]:
        lines.append(f"key_item {spec['key_item']}\n")
    for en in spec["enemies"]:
        lines.append(f"enemy {en}\n")
    lines.extend([
        f"\nfog {spec['fog']}\n",
        f"ambient {spec['ambient']}\n",
        f"light0 {spec['light0']}\n",
        f"light1 {spec['light1']}\n\n",
    ])
    for c in cams_selected:
        mn, mx, e, t = c["min"], c["max"], c["eye"], c["tgt"]
        lines.append(
            f"# FSD sec[2] cam[{c['id']}]\n"
            f"cam {mn[0]:.2f} {mn[2]:.2f} {mx[0]:.2f} {mx[2]:.2f}  "
            f"{e[0]:.2f} {e[1]:.2f} {e[2]:.2f}  {t[0]:.2f} {t[1]:.2f} {t[2]:.2f}  "
            f"{c['fov']:.1f} {c['track']:.2f} {mn[1]:.2f} {mx[1]:.2f}\n"
        )

    with open(cfg_path, "w", encoding="utf-8") as f:
        f.writelines(lines)

    vram_kb = sum(
        (w * h // 2 if psm == 0x14 else w * h)
        for (_, w, h, psm, _) in tex_files
    ) / 1024.0
    floor_y = up_y.most_common(1)[0][0] if up_y else 0.0
    print(f"[ROOM {spec['idx']}] Fsd/{fsd_name.upper()} -> {rel_model}: {tris} tris, {len(tex_files)} tex ({vram_kb:.1f} KB VRAM), {len(cams_selected)}/{len(real_cams)} cams reais PS2, floorY={floor_y:.2f}")


def main():
    flags = {a for a in sys.argv[1:] if a.startswith("--")}
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    only_dante = "--only-dante" in flags
    only_office = "--only-office-cutscene" in flags
    dmc_data = args[0] if len(args) > 0 else "./iso_raw/DATA"
    proj_assets = args[1] if len(args) > 1 else "./assets"
    preview_root = args[2] if len(args) > 2 else "./extracted_preview"

    dante_prev = os.path.join(preview_root, "dante")
    if only_dante:
        print(f"=== Extraindo APENAS Dante + Armas (PS2 PL00/PW06/PW01) de: {dmc_data} ===")
        extract_dante_and_weapons(dmc_data, os.path.join(proj_assets, "dante"), dante_prev)
        print(f"=== Extracao Dante concluida! Preview: {dante_prev} ===")
        return

    if only_office:
        print(f"=== Extraindo Cutscene In-Engine Dante vs Trish (R002 + EM24 + EM40 + Audio 44.1kHz) de: {dmc_data} ===")
        extract_office_cutscene_assets(dmc_data, proj_assets, preview_root)
        print(f"=== Extracao da cutscene do escritorio concluida! Preview: {preview_root} ===")
        return

    # Remove diretorios obsoletos (incluindo o falso spawn antigo r000_entrance)
    for stale in ("rooms/r000_hall", "rooms/r101_hall", "rooms/r000_entrance"):
        p = os.path.join(proj_assets, stale)
        if os.path.isdir(p):
            shutil.rmtree(p)

    print(f"=== Extraindo 100% assets REAIS do DMC1 (PS2) de: {dmc_data} ===")
    hud_prev = os.path.join(preview_root, "hud")
    mari_prev = os.path.join(preview_root, "marionette")

    extract_tm2_to_dmct(ci_path(dmc_data, "Etc/tle_u.tm2"), os.path.join(proj_assets, "ui/title_bg.dmct"),
                        os.path.join(hud_prev, "title_bg.png"))
    extract_tm2_to_dmct(ci_path(dmc_data, "Etc/capcom.tm2"), os.path.join(proj_assets, "ui/capcom.dmct"),
                        os.path.join(hud_prev, "capcom.png"))
    extract_tm2_to_dmct(ci_path(dmc_data, "Etc/dead.tm2"), os.path.join(proj_assets, "ui/dead.dmct"),
                        os.path.join(hud_prev, "dead.png"))
    extract_itm_slot_to_dmct(ci_path(dmc_data, "Status/result.itm"), 0,
                             os.path.join(proj_assets, "ui/mission_clear.dmct"),
                             os.path.join(hud_prev, "mission_clear.png"))
    extract_first_red_orb_card(dmc_data, os.path.join(proj_assets, "ui/first_red_orb.dmct"),
                               os.path.join(hud_prev, "first_red_orb.png"))
    extract_hud_atlas(dmc_data, os.path.join(proj_assets, "ui/hud_dmc1.dmct"), hud_prev)

    ingame_audio_prev = os.path.join(preview_root, "ingame_audio")
    extract_all_audio(dmc_data, os.path.join(proj_assets, "audio"), ingame_audio_prev)
    extract_xag_bgm(ci_path(dmc_data, "Ads/event.xag"), 0xBDB300, 36.0,
                    os.path.join(proj_assets, "bgm/bgm_hall.wav"),
                    os.path.join(proj_assets, "bgm/bgm_hall.ogg"),
                    os.path.join(ingame_audio_prev, "bgm_hall.wav"))
    extract_xag_bgm(ci_path(dmc_data, "Ads/battle.xag"), 0x000080, 36.0,
                    os.path.join(proj_assets, "bgm/bgm_battle.wav"),
                    os.path.join(proj_assets, "bgm/bgm_battle.ogg"),
                    os.path.join(ingame_audio_prev, "bgm_battle.wav"))

    extract_dante_and_weapons(dmc_data, os.path.join(proj_assets, "dante"), dante_prev)
    extract_marionette(dmc_data, os.path.join(proj_assets, "enemies"), mari_prev)

    for spec in MISSION1_ROOMS:
        extract_fsd_room(dmc_data, spec, proj_assets, preview_root, max_tex_dim=128)
    extract_office_cutscene_assets(dmc_data, proj_assets, preview_root)
    print(f"=== Extracao real concluida! Prova visual em: {preview_root} ===")


if __name__ == "__main__":
    main()
