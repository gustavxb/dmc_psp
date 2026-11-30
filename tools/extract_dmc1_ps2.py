#!/usr/bin/env python3
"""
Extrator nativo completo de Devil May Cry 1 (USA - SLUS-20216) para PSP-3001:
  - Etc/tle_u.tm2, capcom.tm2 -> assets/ui/title_bg.dmct, capcom.dmct
  - Etc/first.dat + Etc/majin.se -> assets/audio/*.wav (SPU2 ADPCM 44.1kHz stereo)
  - Pld/pl00.pld -> assets/dante/dante.dmcm + dante_skin.bin (3-bone smooth weights!)
                    + dante_anims.bin (animacoes reais do PS2 com curvas Hermite!)
                    + dante_t00..02.dmct (CBP==DBP exato)
  - Pld/pw06.pwd -> assets/dante/sword.dmcm + sword_t00.dmct (Force Edge)
  - Pld/pw01.pws -> assets/dante/gun.dmcm + gun_t00.dmct (Ebony & Ivory)
  - Emd/em02.emd -> assets/enemies/marionette.dmcm + mari_tXX.dmct (Marionette real!)
  - Fsd/r100.fsd + Fsd/r101.fsd -> assets/rooms/r000_hall/ e assets/rooms/r101_hall/
                    (suporte completo a PSMT8 8-bit E PSMT4 4-bit unswizzled do GS do PS2!)
"""

import math
import os
import struct
import sys
import wave
from collections import Counter

GU_PSM_5650 = 0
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


def write_stereo_wav(path: str, left: list, right: list, rate: int = 44100):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    n = min(len(left), len(right))
    raw = bytearray(n * 4)
    for i in range(n):
        struct.pack_into("<hh", raw, i * 4, left[i], right[i])
    with wave.open(path, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(bytes(raw))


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


def _build_psmt4_lut():
    block_t4 = (
         0,  2,  8, 10,  1,  3,  9, 11,  4,  6, 12, 14,  5,  7, 13, 15,
        16, 18, 24, 26, 17, 19, 25, 27, 20, 22, 28, 30, 21, 23, 29, 31,
    )
    block_32 = (
         0,  1,  4,  5, 16, 17, 20, 21,  2,  3,  6,  7, 18, 19, 22, 23,
         8,  9, 12, 13, 24, 25, 28, 29, 10, 11, 14, 15, 26, 27, 30, 31,
    )
    col_32 = (0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15)
    vram_to_ct32 = {}
    for cy in range(32):
        for cx in range(64):
            blk = block_32[(cy // 8) * 8 + (cx // 8)]
            col = (cy % 8) // 2
            cw = col_32[(cy % 2) * 8 + (cx % 8)]
            vram_to_ct32[blk * 64 + col * 16 + cw] = (cy * 64 + cx) * 4
    lut = []
    for y in range(128):
        for x in range(128):
            blk = block_t4[(y // 16) * 4 + (x // 32)]
            col = (y % 16) // 4
            ly = y % 4
            lx = x % 32
            sx = (lx + 16) % 32 if (col & 1) else lx
            cw = col_32[(ly % 2) * 8 + (sx % 8)]
            nib = (sx // 8) + (ly // 2) * 4
            boff = vram_to_ct32[blk * 64 + col * 16 + cw]
            lut.append((boff + (nib >> 1), (nib & 1) * 4))
    return lut


PSMT4_LUT = _build_psmt4_lut()


def unswizzle_ps2_psmt8(src: bytes, w: int, h: int) -> bytes:
    """Unswizzle exato do GS do PS2 (paginas PSMT8 128x64 Row-Major enviadas via PSMCT32)."""
    dst = bytearray(w * h)
    src_len = len(src)
    pages_x = max(1, w // 128)
    page_w = min(128, w)
    for y in range(h):
        py_page = y // 64
        ly = y % 64
        y_block = (ly & ~0xF) * page_w
        swap_sel = (((ly + 2) >> 2) & 0x1) * 4
        pos_y = (((ly & ~3) >> 1) + (ly & 1)) & 0x7
        col_base = pos_y * page_w * 2
        byte_y = (ly >> 1) & 1
        row_dst = y * w
        for x in range(w):
            px_page = x // 128
            lx = x % 128
            page_off = (py_page * pages_x + px_page) * (page_w * 64)
            block_loc = y_block + (lx & ~0xF) * 2
            col_loc = col_base + ((lx + swap_sel) & 0x7) * 4
            byte_num = byte_y + ((lx >> 2) & 2)
            idx = page_off + block_loc + col_loc + byte_num
            dst[row_dst + x] = src[idx] if idx < src_len else 0
    return bytes(dst)


def unswizzle_ps2_psmt4(src: bytes, w: int, h: int) -> bytes:
    """Unswizzle exato do GS do PS2 (PSMT4 4-bit -> indices 0..15 para PSP GU_PSM_T8)."""
    dst = bytearray(w * h)
    src_len = len(src)
    pages_x = max(1, w // 128)
    for y in range(h):
        py_p, ly = y // 128, y % 128
        row_dst = y * w
        lut_row = ly * 128
        for x in range(w):
            px_p, lx = x // 128, x % 128
            page_off = (py_p * px_n_val(pages_x) + px_p) * 8192 if False else (py_p * pages_x + px_p) * 8192
            bo, sh = PSMT4_LUT[lut_row + lx]
            idx = page_off + bo
            b = src[idx] if idx < src_len else 0
            dst[row_dst + x] = (b >> sh) & 0x0F
    return bytes(dst)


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
    """Extrai paleta de 16 cores de um bloco CLUT 16x16 do PS2 para formato 256-entry do PSP."""
    full = unswizzle_ps2_clut256(clut_raw)
    out = bytearray(256 * 4)
    base = (csa & 0x0F) * 16
    for i in range(16):
        src_i = (base + i) & 0xFF
        out[i * 4 : i * 4 + 4] = full[src_i * 4 : src_i * 4 + 4]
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


def save_dmct_clut8(path: str, w: int, h: int, indices: bytes, clut_rgba: bytes):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    swiz = swizzle_psp_16x8(indices, w, h)
    flags = (1 if (w >= 16 and h >= 8) else 0) | 2
    hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, GU_PSM_T8, w, h, flags, 256, len(swiz))
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(clut_rgba)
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


def extract_tm2_to_dmct(tm2_path: str, out_dmct: str):
    with open(tm2_path, "rb") as f:
        d = f.read()
    tot, clut_sz, img_sz, hdr_sz, clut_c, img_fmt, mips, clut_t, img_t, w, h = struct.unpack_from("<IIIHHBBBBHH", d, 16)
    pix_off = 16 + hdr_sz
    if img_t == 3:
        rgba = d[pix_off : pix_off + w * h * 4]
    elif img_t == 5:
        indices = d[pix_off : pix_off + w * h]
        clut_raw = d[pix_off + img_sz : pix_off + img_sz + 1024]
        clut = unswizzle_ps2_clut256(clut_raw)
        rgba = bytearray(w * h * 4)
        for i, idx in enumerate(indices):
            rgba[i * 4 : i * 4 + 4] = clut[idx * 4 : idx * 4 + 4]
        rgba = bytes(rgba)
    else:
        raise RuntimeError(f"Unsupported TIM2 img_t={img_t}")
    save_dmct_5650_from_rgba(out_dmct, 512, 512, w, h, rgba, 480, 272)
    print(f"[UI]    {os.path.basename(tm2_path)} ({w}x{h}) -> {out_dmct}")


def extract_all_audio(dmc_data: str, out_audio_dir: str):
    with open(os.path.join(dmc_data, "Etc/first.dat"), "rb") as f:
        fd = f.read()

    bd9_off = 0x109000
    left = decode_vag(fd[bd9_off : bd9_off + 0x144C0])
    right = decode_vag(fd[bd9_off + 0x144C0 : bd9_off + 0x28980])
    write_stereo_wav(os.path.join(out_audio_dir, "dmc_title.wav"), left, right, 44100)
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
                write_stereo_wav(os.path.join(out_audio_dir, fname), pcm44, pcm44, 44100)
                print(f"[SFX]   bank[{idx}] ({rate}Hz) -> {fname} ({len(pcm44)/44100:.2f}s)")

    dump_vagi_bank(fd, 0xE1070, 0xE2800, 0x25850, {
        0: "menu_move.wav",
        1: "menu_ok.wav",
        4: "sword.wav",
        8: "gun.wav",
        5: "hit.wav",
    })

    majin_path = os.path.join(dmc_data, "Etc/majin.se")
    if os.path.exists(majin_path):
        with open(majin_path, "rb") as f:
            ms = f.read()
        bd_off = 0x1000
        if len(ms) > bd_off:
            dump_vagi_bank(ms, 0x870, bd_off, len(ms) - bd_off, {0: "dt.wav"})


def parse_t32_textures(t32_bytes: bytes, out_dir: str, prefix: str, max_tex_dim: int = 256):
    """Extrai texturas PSMT8 (0x13) e PSMT4 (0x14) de um banco .T32 casando CBP == DBP."""
    nt = struct.unpack_from("<I", t32_bytes, 0)[0]
    pix_blocks = []
    cluts_by_dbp = {}
    clut_list = []
    off = 0
    while off + 16 <= len(t32_bytes):
        w0, w1, w2, w3 = struct.unpack_from("<4I", t32_bytes, off)
        if w1 == 0x10000000 and w2 == 0x0000000E:
            q = struct.unpack_from("<16I", t32_bytes, off + 16)
            dbp = q[1] & 0x3FFF
            rrw, rrh = q[8] & 0xFFF, q[9] & 0xFFF
            data_start = off + 0x60
            if rrw <= 16 and rrh <= 16:
                raw_clut = t32_bytes[data_start : data_start + 1024]
                if len(raw_clut) < 1024:
                    raw_clut = raw_clut + b"\x00" * (1024 - len(raw_clut))
                cluts_by_dbp[dbp] = raw_clut
                clut_list.append(raw_clut)
                off = data_start + rrw * rrh * 4
                continue
            else:
                nbytes = rrw * rrh * 4
                pix_blocks.append((dbp * 256, t32_bytes[data_start : data_start + nbytes]))
                off = data_start + nbytes
                continue
        off += 16

    max_end = max((start + len(b) for start, b in pix_blocks), default=0)
    vram_buf = bytearray(max_end)
    for start, b in pix_blocks:
        vram_buf[start : start + len(b)] = b

    tex_files = []
    for i in range(nt):
        entry_off = 0x1C + i * 24
        if entry_off + 24 > len(t32_bytes):
            break
        u0, tex0_lo, tex0_hi, u3, u4, u5 = struct.unpack_from("<6I", t32_bytes, entry_off)
        tbp0 = tex0_lo & 0x3FFF
        psm = (tex0_lo >> 20) & 0x3F
        tw = (tex0_lo >> 26) & 0xF
        th = ((tex0_lo >> 30) & 0x3) | ((tex0_hi & 0x3) << 2)
        cbp = (tex0_hi >> 5) & 0x3FFF
        csa = (tex0_hi >> 24) & 0x1F
        w = 1 << tw if 4 <= tw <= 9 else 128
        h = 1 << th if 4 <= th <= 9 else 128
        byte_off = tbp0 * 256

        raw_clut = cluts_by_dbp.get(cbp)
        if raw_clut is None and clut_list:
            raw_clut = clut_list[min(i, len(clut_list) - 1)]
        if raw_clut is None:
            raw_clut = bytes([255] * 1024)

        if psm == 0x14:
            need = (w * h) // 2
            chunk = bytes(vram_buf[byte_off : byte_off + need])
            if len(chunk) < need:
                chunk += b"\x00" * (need - len(chunk))
            linear = unswizzle_ps2_psmt4(chunk, w, h)
            clut = unpack_ps2_clut16(raw_clut, csa)
        else:
            need = w * h
            chunk = bytes(vram_buf[byte_off : byte_off + need])
            if len(chunk) < need:
                chunk += b"\x00" * (need - len(chunk))
            linear = unswizzle_ps2_psmt8(chunk, w, h)
            clut = unswizzle_ps2_clut256(raw_clut)

        while w > max_tex_dim or h > max_tex_dim:
            linear, w, h = downsample_indices_2x(linear, w, h)

        fname = f"{prefix}_t{i:02d}.dmct"
        save_dmct_clut8(os.path.join(out_dir, fname), w, h, linear, clut)
        tex_files.append((fname, w, h, psm))
    return tex_files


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


def write_dmcm_v2(out_path: str, submesh_buckets: dict):
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    min_v = [1e9, 1e9, 1e9]
    max_v = [-1e9, -1e9, -1e9]
    submeshes = []
    all_verts = bytearray()
    voff = 0
    written_keys = []

    for key, verts in submesh_buckets.items():
        tex_name, flags = key
        if not verts or len(submeshes) >= 32:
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


def eval_hermite_track(frames, keys, frame_f: float) -> float:
    if not frames or not keys:
        return 0.0
    if frame_f <= frames[0] or len(frames) == 1:
        return keys[0][0]
    if frame_f >= frames[-1]:
        return keys[-1][0]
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
            return h00 * p0 + h10 * (m0 * dt) + h01 * p1 + h11 * (m1 * dt)
    return keys[-1][0]


def decode_ps2_anim_clip(pl: bytes, anim_idx: int, sample_step: int = 2):
    """Decodifica um clipe real de pl00.pld[06] para frames de 28 ossos (Euler XYZ em radianos)."""
    s6 = 0x042C20
    n_anim = struct.unpack_from("<I", pl, s6)[0]
    if anim_idx >= n_anim:
        return None
    off = struct.unpack_from("<I", pl, s6 + 4 + anim_idx * 4)[0]
    if off == 0:
        return None
    a = pl[s6 + off:]
    nframes, fl = struct.unpack_from("<HH", a, 0)
    if (fl >> 8) != 0xFF or nframes == 0:
        return None
    n_ch = fl & 0xFF
    cids = list(a[4 : 4 + n_ch])
    ptr_base = (4 + n_ch + 3) & ~3
    ptrs = struct.unpack_from(f"<{n_ch}I", a, ptr_base)

    parsed_bones = {}
    for ci in range(n_ch):
        bid_raw = cids[ci]
        # Canais ci=3..20 -> bone_id = ci - 2 (1..18); ci=21 -> bone_id = 19
        if 3 <= ci <= 20:
            bone_id = ci - 2
        elif ci == 21:
            bone_id = 19
        else:
            continue
        if (bid_raw & 0x80) and ci != 20:
            continue

        p = ptrs[ci]
        if p == 0 or p + 12 > len(a):
            continue
        pos = p
        axes = []
        ok = True
        for _ in range(3):
            if pos + 4 > len(a):
                ok = False
                break
            nk = struct.unpack_from("<H", a, pos)[0]
            pos += 2
            if nk == 0 or nk > 300 or pos + nk * 2 > len(a):
                ok = False
                break
            fr = struct.unpack_from(f"<{nk}H", a, pos)
            pos = (pos + nk * 2 + 3) & ~3
            if pos + nk * 12 > len(a):
                ok = False
                break
            ks = [struct.unpack_from("<3f", a, pos + k * 12) for k in range(nk)]
            pos += nk * 12
            axes.append((fr, ks))
        if ok:
            parsed_bones[bone_id] = axes

    if not parsed_bones:
        return None

    out_frames = []
    f = 0
    while f < nframes:
        pose = [(0.0, 0.0, 0.0)] * 28
        for bid, axes in parsed_bones.items():
            rx = eval_hermite_track(axes[0][0], axes[0][1], float(f))
            ry = eval_hermite_track(axes[1][0], axes[1][1], float(f))
            rz = eval_hermite_track(axes[2][0], axes[2][1], float(f))
            if (math.isfinite(rx) and math.isfinite(ry) and math.isfinite(rz) and
                    abs(rx) < 12.0 and abs(ry) < 12.0 and abs(rz) < 12.0):
                pose[bid] = (rx, ry, rz)
        out_frames.append(pose)
        f += sample_step
    return out_frames


def extract_dante_and_weapons(dmc_data: str, out_dir: str):
    with open(os.path.join(dmc_data, "Pld/pl00.pld"), "rb") as f:
        pl = f.read()

    t32 = pl[0x144E60:0x176AC0]
    tex_files = parse_t32_textures(t32, out_dir, "dante", max_tex_dim=256)
    print(f"[DANTE] Extraidas {len(tex_files)} texturas PS2 (CBP==DBP)")

    m0 = pl[0x30:0x37B60]
    main_parts = [0, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]
    scale = 0.002

    buckets = {}
    skin_buckets = {}
    for p_idx in main_parts:
        a, ptr, c, d = struct.unpack_from("<4I", m0, 8 + p_idx * 16)
        vc, tex_idx = struct.unpack_from("<HH", m0, ptr)
        off_pos, off_nrm, off_uv, off_c4, off_st = struct.unpack_from("<5I", m0, ptr + 4)

        verts = []
        skins = []
        for k in range(vc):
            px, py, pz = struct.unpack_from("<3f", m0, off_pos + k * 12)
            nx, ny, nz = struct.unpack_from("<3f", m0, off_nrm + k * 12)
            u16, v16 = struct.unpack_from("<HH", m0, off_uv + k * 4)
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
        key = (tname, SUBMESH_HAS_TEXTURE if tname else 0)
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

    tris, nsub, bmin, bmax, wkeys = write_dmcm_v2(os.path.join(out_dir, "dante.dmcm"), buckets)
    all_skin = bytearray()
    for key in wkeys:
        all_skin += skin_buckets[key]
    with open(os.path.join(out_dir, "dante_skin.bin"), "wb") as sf:
        sf.write(struct.pack("<4sII", b"DMCS", 1, len(all_skin) // 6))
        sf.write(all_skin)
    print(f"[DANTE] pl00.pld -> dante.dmcm + dante_skin.bin (3-bone smooth!): {tris} tris, {nsub} submeshes")

    clip_map = [1, 3, 5, 7, 57, 61, 27, 155]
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

    def extract_weapon(rel_path: str, base_off: int, md_idx: int, t32_idx: int, out_stem: str):
        p = os.path.join(dmc_data, rel_path)
        if not os.path.exists(p):
            return
        with open(p, "rb") as f:
            wd = f.read()
        cnt = struct.unpack_from("<I", wd, base_off)[0]
        offs = list(struct.unpack_from(f"<{cnt}I", wd, base_off + 4)) + [len(wd) - base_off]
        md_s = base_off + offs[md_idx]
        md_e = base_off + next((x for x in offs[md_idx + 1:] if x > offs[md_idx]), len(wd) - base_off)
        t32_s = base_off + offs[t32_idx]
        t32_e = base_off + next((x for x in offs[t32_idx + 1:] if x > offs[t32_idx]), len(wd) - base_off)
        wtex = parse_t32_textures(wd[t32_s:t32_e], out_dir, out_stem, max_tex_dim=128)
        wm = wd[md_s:md_e]
        np_w = wm[0]
        wbuckets = {}
        for i in range(np_w):
            a, ptr, c, d = struct.unpack_from("<4I", wm, 8 + i * 16)
            vc, tid = struct.unpack_from("<HH", wm, ptr)
            op, on, ou, oc, os_ = struct.unpack_from("<5I", wm, ptr + 4)
            sv = []
            for k in range(vc):
                px, py, pz = struct.unpack_from("<3f", wm, op + k * 12)
                nx, ny, nz = struct.unpack_from("<3f", wm, on + k * 12)
                u16, v16 = struct.unpack_from("<HH", wm, ou + k * 4)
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
        print(f"[WEAP]  {rel_path} -> {out_stem}.dmcm ({wtris} tris, {wsub} submeshes)")

    extract_weapon("Pld/pw06.pwd", 0x0, 0, 3, "sword")
    extract_weapon("Pld/pw01.pws", 0x800, 0, 3, "gun")


def extract_marionette(dmc_data: str, out_dir: str):
    p = os.path.join(dmc_data, "Emd/em02.emd")
    if not os.path.exists(p):
        return
    with open(p, "rb") as f:
        em = f.read()
    cnt = struct.unpack_from("<I", em, 0x800)[0]
    offs = list(struct.unpack_from(f"<{cnt}I", em, 0x804))
    md_s = 0x800 + offs[0]
    md_e = 0x800 + next((x for x in offs[1:] if x > offs[0]), len(em) - 0x800)
    t32_s = 0x800 + offs[14]
    etex = parse_t32_textures(em[t32_s:], out_dir, "mari", max_tex_dim=128)
    md = em[md_s:md_e]
    np_ = md[0]
    scale = 0.002

    min_y = 1e9
    for i in range(np_):
        a, ptr, c, d = struct.unpack_from("<4I", md, 8 + i * 16)
        vc, _ = struct.unpack_from("<HH", md, ptr)
        op = struct.unpack_from("<I", md, ptr + 4)[0]
        for k in range(vc):
            _, py, _ = struct.unpack_from("<3f", md, op + k * 12)
            if py * scale < min_y:
                min_y = py * scale
    y_shift = -min_y if min_y < 1e8 else 0.0

    buckets = {}
    for i in range(np_):
        a, ptr, c, d = struct.unpack_from("<4I", md, 8 + i * 16)
        vc, tid = struct.unpack_from("<HH", md, ptr)
        op, on, ou, oc, os_ = struct.unpack_from("<5I", md, ptr + 4)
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

    tris, nsub, bmin, bmax, _ = write_dmcm_v2(os.path.join(out_dir, "marionette.dmcm"), buckets)
    print(f"[ENEMY] Emd/em02.emd -> marionette.dmcm: {tris} tris, {nsub} submeshes, Y=[{bmin[1]:.2f}..{bmax[1]:.2f}m]")


def extract_fsd_room(dmc_data: str, fsd_name: str, out_dir: str, room_id: str, target_room_idx: int, max_tex_dim: int = 128):
    with open(os.path.join(dmc_data, "Fsd", fsd_name), "rb") as f:
        fsd = f.read()
    cnt = struct.unpack_from("<I", fsd, 0x800)[0]
    offs = list(struct.unpack_from(f"<{cnt}I", fsd, 0x804))
    rm_s = 0x800 + offs[14]
    rm_e = 0x800 + next((x for x in offs[15:] if x > offs[14]), len(fsd) - 0x800)
    t32_s = 0x800 + offs[27]

    tex_files = parse_t32_textures(fsd[t32_s:], out_dir, room_id, max_tex_dim=max_tex_dim)
    rm = fsd[rm_s:rm_e]
    w0 = struct.unpack_from("<I", rm, 0)[0]
    n_parts = w0 & 0xFFFF
    scale = 0.002

    buckets = {}
    up_y = Counter()
    for i in range(n_parts):
        a, ptr, c, d = struct.unpack_from("<4I", rm, 8 + i * 32)
        if ptr == 0 or ptr + 32 >= len(rm) or (a >> 16) == 0:
            continue
        vc, tid = struct.unpack_from("<HH", rm, ptr)
        if vc < 3 or vc > 4096:
            continue
        pos_off = ptr + 0x20
        pos_sz = ((vc * 12 + 15) // 16) * 16
        nrm_off = pos_off + pos_sz
        uv_off = nrm_off + pos_sz
        col_off = uv_off + ((vc * 4 + 15) // 16) * 16
        if col_off + vc * 4 > len(rm):
            continue

        tname = tex_files[tid][0] if tid < len(tex_files) else (tex_files[0][0] if tex_files else "")
        key = (tname, (SUBMESH_HAS_TEXTURE if tname else 0) | SUBMESH_UNLIT)
        buckets.setdefault(key, [])
        dst = buckets[key]

        verts = []
        for k in range(vc):
            px, py, pz = struct.unpack_from("<3f", rm, pos_off + k * 12)
            nx, ny, nz = struct.unpack_from("<3f", rm, nrm_off + k * 12)
            u16, v16 = struct.unpack_from("<HH", rm, uv_off + k * 4)
            r, g, b, flg = rm[col_off + k * 4 : col_off + k * 4 + 4]
            col = pack_abgr8888(
                min(255, max(58, int(r * 2.4))),
                min(255, max(54, int(g * 2.4))),
                min(255, max(62, int(b * 2.4))),
                255,
            )
            sy = py * scale
            if ny > 0.7:
                up_y[round(sy, 1)] += 1
            verts.append((
                u16 / 4096.0, v16 / 4096.0, col,
                nx, ny, nz,
                px * scale, sy, pz * scale,
                flg,
            ))

        for k in range(2, vc):
            flg = verts[k][9]
            if flg == 6:
                continue
            v0, v1, v2 = verts[k - 2][:9], verts[k - 1][:9], verts[k][:9]
            if flg == 4:
                dst.extend((v0, v1, v2))
            else:
                dst.extend((v0, v2, v1))

    tris, nsub, bmin, bmax, _ = write_dmcm_v2(os.path.join(out_dir, "room.dmcm"), buckets)
    floor_y = up_y.most_common(1)[0][0] if up_y else 0.0
    cx = (bmin[0] + bmax[0]) * 0.5
    cz = (bmin[2] + bmax[2]) * 0.5
    rx = min(6.5, (bmax[0] - bmin[0]) * 0.35)
    rz = min(6.5, (bmax[2] - bmin[2]) * 0.35)

    rel_model = f"assets/rooms/{os.path.basename(out_dir)}/room.dmcm"
    cfg_path = os.path.join(out_dir, "room.cfg")
    with open(cfg_path, "w", encoding="utf-8") as f:
        f.write(f"""# Sala real extraida de Devil May Cry 1 (USA) - Fsd/{fsd_name}
room_name {room_id}
model {rel_model}
spawn {cx:.2f} {floor_y:.2f} {cz + 1.2:.2f} 3.14159
bounds {cx - rx:.2f} {floor_y:.2f} {cz - rz:.2f} {cx + rx:.2f} {floor_y + 5.0:.2f} {cz + rz:.2f}
door {cx:.2f} {floor_y:.2f} {cz - rz + 0.55:.2f} 1.35 {target_room_idx}

fog 12 10 18 9.0 48.0
ambient 165 160 175
light0 {cx:.2f} {floor_y + 3.6:.2f} {cz + 0.5:.2f} 255 235 210
light1 -0.40 0.85 0.35 165 175 220

cam {cx - rx:.2f} {cz - 1.2:.2f} {cx + rx:.2f} {cz + rz:.2f}   {cx:.2f} {floor_y + 2.3:.2f} {cz + 3.8:.2f}   {cx:.2f} {floor_y + 1.0:.2f} {cz:.2f}  55.0
cam {cx - rx:.2f} {cz - rz:.2f} {cx + rx:.2f} {cz - 1.2:.2f}   {cx - 3.0:.2f} {floor_y + 2.3:.2f} {cz - 3.4:.2f}   {cx:.2f} {floor_y + 1.0:.2f} {cz - 1.0:.2f}  57.0
cam {cx + 1.4:.2f} {cz - 1.2:.2f} {cx + rx:.2f} {cz + rz:.2f}   {cx + 3.4:.2f} {floor_y + 2.1:.2f} {cz + 2.5:.2f}   {cx:.2f} {floor_y + 1.0:.2f} {cz:.2f}  58.0
""")
    print(f"[ROOM]  Fsd/{fsd_name} -> {rel_model}: {tris} tris, {nsub} submeshes, {len(tex_files)} tex (PSMT4+8), floorY={floor_y:.2f}")


def main():
    dmc_data = sys.argv[1] if len(sys.argv) > 1 else "/mnt/c/Users/Gustavo Bispo/Downloads/Devil May Cry (USA)/data"
    proj_assets = sys.argv[2] if len(sys.argv) > 2 else "/home/gustavo_bispo/projetos/dmc_psp/assets"

    print(f"=== Extraindo TODOS os assets reais do DMC1 (PS2) de: {dmc_data} ===")
    extract_tm2_to_dmct(os.path.join(dmc_data, "Etc/tle_u.tm2"), os.path.join(proj_assets, "ui/title_bg.dmct"))
    extract_tm2_to_dmct(os.path.join(dmc_data, "Etc/capcom.tm2"), os.path.join(proj_assets, "ui/capcom.dmct"))
    extract_all_audio(dmc_data, os.path.join(proj_assets, "audio"))
    extract_dante_and_weapons(dmc_data, os.path.join(proj_assets, "dante"))
    extract_marionette(dmc_data, os.path.join(proj_assets, "enemies"))
    extract_fsd_room(dmc_data, "r100.fsd", os.path.join(proj_assets, "rooms/r000_hall"), "r100_mallet", 1, max_tex_dim=128)
    extract_fsd_room(dmc_data, "r101.fsd", os.path.join(proj_assets, "rooms/r101_hall"), "r101_hall", 0, max_tex_dim=128)
    print("=== Extracao completa concluida! ===")


if __name__ == "__main__":
    main()
