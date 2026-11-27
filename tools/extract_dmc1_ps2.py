#!/usr/bin/env python3
"""
Extrator nativo direto dos arquivos reais do Devil May Cry 1 (USA - SLUS-20216)
para o motor PSP-3001 (dmc_psp):
  - Etc/tle_u.tm2   -> assets/ui/title_bg.dmct   (Tela titulo real do PS2 "DEVIL MAY CRY")
  - Etc/capcom.tm2  -> assets/ui/capcom.dmct     (Logo Capcom real do PS2)
  - Etc/first.dat   -> assets/audio/dmc_title.wav, menu_move.wav, menu_ok.wav (SPU2 ADPCM)
  - Pld/pl00.pld    -> assets/dante/dante.dmcm + dante_t00..t02.dmct (Dante 3D real + texturas PS2)
  - Fsd/r002.fsd    -> assets/rooms/r000_hall/room.dmcm + room_tXX.dmct + room.cfg (Sala real do Castelo)
"""

import math
import os
import struct
import sys
import wave

GU_PSM_5650 = 0
GU_PSM_T8 = 5
SUBMESH_HAS_TEXTURE = 1 << 0
SUBMESH_DOUBLE_SIDED = 1 << 2
SUBMESH_UNLIT = 1 << 3

# Filtros padrao Sony PS2 SPU2 ADPCM (VAG)
VAG_F = (
    (0.0, 0.0),
    (60.0 / 64.0, 0.0),
    (115.0 / 64.0, -52.0 / 64.0),
    (98.0 / 64.0, -55.0 / 64.0),
    (122.0 / 64.0, -60.0 / 64.0),
)


def decode_vag(data: bytes) -> list:
    """Decodifica stream Sony PS2 SPU2 ADPCM (blocos de 16 bytes -> 28 samples PCM16)."""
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
                sample = float(nib << 12)
                if shift <= 12:
                    sample = float((nib << 12) >> shift)
                else:
                    sample = 0.0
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


def unswizzle_ps2_psmt8(src: bytes, w: int, h: int) -> bytes:
    """Unswizzle exato do GS do PS2 (paginas PSMT8 128x64 Row-Major enviadas via PSMCT32 DBW=1)."""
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


def ensure_cw_winding(v0, v1, v2):
    """Garante winding horario (GU_CW) usando a normal real do PS2: cross(v1-v0, v2-v0) . N < 0."""
    e1x, e1y, e1z = v1[6] - v0[6], v1[7] - v0[7], v1[8] - v0[8]
    e2x, e2y, e2z = v2[6] - v0[6], v2[7] - v0[7], v2[8] - v0[8]
    cx = e1y * e2z - e1z * e2y
    cy = e1z * e2x - e1x * e2z
    cz = e1x * e2y - e1y * e2x
    nx = v0[3] + v1[3] + v2[3]
    ny = v0[4] + v1[4] + v2[4]
    nz = v0[5] + v1[5] + v2[5]
    if (cx * nx + cy * ny + cz * nz) > 0.0:
        return (v0, v2, v1)
    return (v0, v1, v2)


def unswizzle_ps2_clut256(clut_raw: bytes) -> bytes:
    """Converte CLUT 256 cores PS2 (CSM1 + alpha 0..128) para PSP ABGR8888 (alpha 0..255)."""
    out = bytearray(256 * 4)
    for i in range(256):
        if (i & 0x18) == 0x08:
            si = i + 8
        elif (i & 0x18) == 0x10:
            si = i - 8
        else:
            si = i
        r, g, b, a = clut_raw[si * 4 : si * 4 + 4]
        a_psp = min(255, a * 2)
        out[i * 4 + 0] = r
        out[i * 4 + 1] = g
        out[i * 4 + 2] = b
        out[i * 4 + 3] = a_psp
    return bytes(out)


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
    """Redimensiona imagem RGBA do PS2 para caber na tela 480x272 dentro de textura 512x512 5650 swizzled."""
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
            val = (b << 11) | (g << 5) | r  # PSP GU_PSM_5650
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
    if img_t == 3:  # 32-bit RGBA linear
        rgba = d[pix_off : pix_off + w * h * 4]
    elif img_t == 5:  # 8-bit CLUT linear
        indices = d[pix_off : pix_off + w * h]
        clut_raw = d[pix_off + img_sz : pix_off + img_sz + 1024]
        clut = unswizzle_ps2_clut256(clut_raw)
        rgba = bytearray(w * h * 4)
        for i, idx in enumerate(indices):
            rgba[i * 4 : i * 4 + 4] = clut[idx * 4 : idx * 4 + 4]
        rgba = bytes(rgba)
    else:
        raise RuntimeError(f"Unsupported TIM2 img_t={img_t}")

    # Salva como 512x512 GU_PSM_5650 com conteudo util em [0..480, 0..272]
    save_dmct_5650_from_rgba(out_dmct, 512, 512, w, h, rgba, 480, 272)
    print(f"[UI]   {os.path.basename(tm2_path)} ({w}x{h}) -> {out_dmct}")


def extract_first_dat_audio(dmc_data: str, out_audio_dir: str):
    with open(os.path.join(dmc_data, "Etc/first.dat"), "rb") as f:
        fd = f.read()

    # Bank 9 (0x108800 HD, 0x109000 BD): Stereo 44100 Hz ("Devil May Cry!" / Title voice)
    bd9_off = 0x109000
    bd9_sz = 0x28980
    left = decode_vag(fd[bd9_off + 0x00000 : bd9_off + 0x144C0])
    right = decode_vag(fd[bd9_off + 0x144C0 : bd9_off + bd9_sz])
    write_stereo_wav(os.path.join(out_audio_dir, "dmc_title.wav"), left, right, 44100)
    print(f"[SFX]  first.dat Bank9 -> assets/audio/dmc_title.wav ({len(left)/44100:.2f}s stereo 44.1kHz)")

    # Bank 4 (0xe1000 HD, 0xe2800 BD): Menu SFX (cursor move + confirm)
    vagi_off = 0xE1070
    bd4_off = 0xE2800
    bd4_sz = 0x25850
    _, _, max_idx = struct.unpack_from("<8sII", fd, vagi_off)
    entries = []
    for i in range(max_idx + 1):
        eoff = struct.unpack_from("<I", fd, vagi_off + 16 + i * 4)[0]
        if eoff == 0xFFFFFFFF:
            continue
        addr, rate, loop, _ = struct.unpack_from("<IHBB", fd, vagi_off + eoff)
        entries.append((i, addr, rate))

    def dump_bank4(idx_pos: int, fname: str):
        if idx_pos >= len(entries):
            return
        _, addr, rate = entries[idx_pos]
        next_addr = entries[idx_pos + 1][1] if (idx_pos + 1) < len(entries) else bd4_sz
        pcm = decode_vag(fd[bd4_off + addr : bd4_off + next_addr])
        pcm44 = resample_linear(pcm, rate, 44100)
        write_stereo_wav(os.path.join(out_audio_dir, fname), pcm44, pcm44, 44100)
        print(f"[SFX]  first.dat Bank4[{idx_pos}] ({rate}Hz) -> assets/audio/{fname} ({len(pcm44)/44100:.2f}s)")

    dump_bank4(0, "menu_move.wav")
    dump_bank4(1, "menu_ok.wav")


def parse_t32_textures(t32_bytes: bytes, out_dir: str, prefix: str, default_cluts=None):
    """Extrai todas as texturas PSMT8 de um banco .T32 casando CBP da textura com DBP do CLUT."""
    nt = struct.unpack_from("<I", t32_bytes, 0)[0]
    pix_data = bytearray()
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
            if rrw == 16 and rrh == 16:
                clut = unswizzle_ps2_clut256(t32_bytes[data_start : data_start + 1024])
                cluts_by_dbp[dbp] = clut
                clut_list.append(clut)
                off = data_start + 1024
                continue
            else:
                nbytes = rrw * rrh * 4
                pix_data += t32_bytes[data_start : data_start + nbytes]
                off = data_start + nbytes
                continue
        off += 16

    if not clut_list and default_cluts:
        clut_list = default_cluts

    tex_files = []
    for i in range(nt):
        entry_off = 0x1C + i * 24
        if entry_off + 24 > len(t32_bytes):
            break
        u0, tex0_lo, tex0_hi, u3, u4, u5 = struct.unpack_from("<6I", t32_bytes, entry_off)
        tbp0 = tex0_lo & 0x3FFF
        tw = (tex0_lo >> 26) & 0xF
        th = ((tex0_lo >> 30) & 0x3) | ((tex0_hi & 0x3) << 2)
        cbp = (tex0_hi >> 5) & 0x3FFF
        w = 1 << tw if 4 <= tw <= 9 else 128
        h = 1 << th if 4 <= th <= 9 else 128
        byte_off = tbp0 * 256
        chunk = bytes(pix_data[byte_off : byte_off + w * h])
        if len(chunk) < w * h:
            chunk = chunk + b"\x00" * (w * h - len(chunk))
        linear = unswizzle_ps2_psmt8(chunk, w, h)
        if cbp in cluts_by_dbp:
            clut = cluts_by_dbp[cbp]
        elif clut_list:
            clut = clut_list[min(i, len(clut_list) - 1)]
        else:
            clut = bytes([255] * 1024)
        fname = f"{prefix}_t{i:02d}.dmct"
        save_dmct_clut8(os.path.join(out_dir, fname), w, h, linear, clut)
        tex_files.append((fname, w, h))
    return tex_files


def pack_abgr8888(r: int, g: int, b: int, a: int = 255) -> int:
    return ((a & 0xFF) << 24) | ((b & 0xFF) << 16) | ((g & 0xFF) << 8) | (r & 0xFF)


def write_dmcm_v2(out_path: str, submesh_buckets: dict):
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    min_v = [1e9, 1e9, 1e9]
    max_v = [-1e9, -1e9, -1e9]
    submeshes = []
    all_verts = bytearray()
    voff = 0

    for (tex_name, flags), verts in submesh_buckets.items():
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
    return voff // 3, len(submeshes), min_v, max_v


def extract_dante(dmc_data: str, out_dir: str):
    with open(os.path.join(dmc_data, "Pld/pl00.pld"), "rb") as f:
        pl = f.read()

    # Extrai as 3 texturas reais do Dante (pl00.pld[08]) com casamento exato CBP == DBP:
    # tex[0]+CLUT[0] = rosto/cabelo/maos, tex[1]+CLUT[2] = botas/colete, tex[2]+CLUT[4] = sobretudo vermelho!
    t32 = pl[0x144E60:0x176AC0]
    tex_files = parse_t32_textures(t32, out_dir, "dante")
    print(f"[DANTE] Extraidas {len(tex_files)} texturas PS2 (CBP==DBP): {tex_files}")

    m0 = pl[0x30:0x37B60]
    # Inclui todas as partes permanentes (c == 0) incluindo franja/cabelo (parts 3 e 7),
    # excluindo apenas swaps de expressoes faciais (1,2,5) e punhos alternativos (17,18)
    main_parts = [0, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]
    scale = 0.002

    buckets = {}
    bone_buckets = {}
    for p_idx in main_parts:
        a, ptr, c, d = struct.unpack_from("<4I", m0, 8 + p_idx * 16)
        vc, tex_idx = struct.unpack_from("<HH", m0, ptr)
        off_pos, off_nrm, off_uv, off_c4, off_st = struct.unpack_from("<5I", m0, ptr + 4)

        verts = []
        for k in range(vc):
            px, py, pz = struct.unpack_from("<3f", m0, off_pos + k * 12)
            nx, ny, nz = struct.unpack_from("<3f", m0, off_nrm + k * 12)
            u16, v16 = struct.unpack_from("<HH", m0, off_uv + k * 4)
            st_w = struct.unpack_from("<H", m0, off_st + k * 2)[0]
            bone_id = m0[off_c4 + k * 4 + 1] // 4
            if bone_id == 0:
                bone_id = 1
            verts.append((
                u16 / 4096.0, v16 / 4096.0,
                pack_abgr8888(255, 255, 255, 255),
                nx, ny, nz,
                px * scale, py * scale, pz * scale,
                (st_w & 0x8000) != 0,
                bone_id,
            ))

        if tex_idx >= len(tex_files):
            tex_idx = 0
        tname = tex_files[tex_idx][0] if tex_files else ""
        key = (tname, SUBMESH_HAS_TEXTURE if tname else 0)
        if key not in buckets:
            buckets[key] = []
            bone_buckets[key] = bytearray()
        dst = buckets[key]
        bdst = bone_buckets[key]

        for k in range(vc):
            if verts[k][9]:
                continue
            if k >= 2:
                v0, v1, v2 = verts[k - 2][:9], verts[k - 1][:9], verts[k][:9]
                b0, b1, b2 = verts[k - 2][10], verts[k - 1][10], verts[k][10]
                tri = ensure_cw_winding(v0, v1, v2)
                if tri[1] is v2:
                    dst.extend((v0, v2, v1))
                    bdst.extend((b0, b2, b1))
                else:
                    dst.extend((v0, v1, v2))
                    bdst.extend((b0, b1, b2))

    tris, nsub, bmin, bmax = write_dmcm_v2(os.path.join(out_dir, "dante.dmcm"), buckets)

    # Salva mapa de bone_id (1 byte por vertice, na mesma ordem exata de dante.dmcm)
    all_bones = bytearray()
    for key in buckets:
        if buckets[key]:
            all_bones += bone_buckets[key]
    with open(os.path.join(out_dir, "dante_bones.bin"), "wb") as bf:
        bf.write(struct.pack("<4sI", b"DMCB", len(all_bones)))
        bf.write(all_bones)

    print(f"[DANTE] pl00.pld -> dante.dmcm + dante_bones.bin: {tris} tris, {nsub} submeshes, "
          f"bounds Y=[{bmin[1]:.2f}..{bmax[1]:.2f}m]")

    # Extrai Force Edge real de Pld/pw06.pwd!
    pw_path = os.path.join(dmc_data, "Pld/pw06.pwd")
    if os.path.exists(pw_path):
        with open(pw_path, "rb") as f:
            pw = f.read()
        sword_tex = parse_t32_textures(pw[0x06740:0x0ED20], out_dir, "sword")
        wm = pw[0x00020:0x05F70]
        n_parts = wm[0]
        sbuckets = {}
        for i in range(n_parts):
            a, ptr, c, d = struct.unpack_from("<4I", wm, 8 + i * 16)
            vc, tid = struct.unpack_from("<HH", wm, ptr)
            off_pos, off_nrm, off_uv, off_c4, off_st = struct.unpack_from("<5I", wm, ptr + 4)
            sverts = []
            for k in range(vc):
                px, py, pz = struct.unpack_from("<3f", wm, off_pos + k * 12)
                nx, ny, nz = struct.unpack_from("<3f", wm, off_nrm + k * 12)
                u16, v16 = struct.unpack_from("<HH", wm, off_uv + k * 4)
                st_w = struct.unpack_from("<H", wm, off_st + k * 2)[0]
                sverts.append((
                    u16 / 4096.0, v16 / 4096.0,
                    pack_abgr8888(255, 255, 255, 255),
                    nx, ny, nz,
                    px * scale, py * scale, pz * scale,
                    (st_w & 0x8000) != 0,
                ))
            tname = sword_tex[0][0] if sword_tex else ""
            key = (tname, SUBMESH_HAS_TEXTURE if tname else 0)
            sbuckets.setdefault(key, [])
            for k in range(vc):
                if sverts[k][9]:
                    continue
                if k >= 2:
                    sbuckets[key].extend(ensure_cw_winding(sverts[k - 2][:9], sverts[k - 1][:9], sverts[k][:9]))
        stris, snsub, _, _ = write_dmcm_v2(os.path.join(out_dir, "sword.dmcm"), sbuckets)
        print(f"[SWORD] pw06.pwd (Force Edge) -> assets/dante/sword.dmcm: {stris} tris, {snsub} submeshes")


def extract_room_r002(dmc_data: str, out_dir: str):
    with open(os.path.join(dmc_data, "Fsd/r002.fsd"), "rb") as f:
        fsd = f.read()

    # Extrai texturas reais da sala r002 (subfile 27 @ 0x3de700)
    rt32 = fsd[0x3DE700:]
    tex_files = parse_t32_textures(rt32, out_dir, "r002")
    print(f"[ROOM]  Extraidas {len(tex_files)} texturas PS2 da sala r002")

    # Extrai geometria real da sala r002 (subfile 14 @ 0xfa80)
    rm = fsd[0xFA80:0x175E70]
    w0 = struct.unpack_from("<I", rm, 0)[0]
    n_parts = w0 & 0xFFFF
    scale = 0.002

    buckets = {}
    for i in range(n_parts):
        a, ptr, c, d = struct.unpack_from("<4I", rm, 8 + i * 32)
        vc_hdr = a >> 16
        if ptr == 0 or ptr + 32 >= len(rm) or vc_hdr == 0:
            continue
        vc, tid = struct.unpack_from("<HH", rm, ptr)
        if vc < 3 or vc > 4096:
            continue

        pos_off = ptr + 0x20
        pos_sz = ((vc * 12 + 15) // 16) * 16
        nrm_off = pos_off + pos_sz
        nrm_sz = pos_sz
        uv_off = nrm_off + nrm_sz
        uv_sz = ((vc * 4 + 15) // 16) * 16
        col_off = uv_off + uv_sz
        if col_off + vc * 4 > len(rm):
            continue

        tname = tex_files[tid][0] if tid < len(tex_files) else (tex_files[0][0] if tex_files else "")
        key = (tname, (SUBMESH_HAS_TEXTURE if tname else 0) | SUBMESH_UNLIT)
        if key not in buckets:
            buckets[key] = []
        dst = buckets[key]

        verts = []
        for k in range(vc):
            px, py, pz = struct.unpack_from("<3f", rm, pos_off + k * 12)
            nx, ny, nz = struct.unpack_from("<3f", rm, nrm_off + k * 12)
            u16, v16 = struct.unpack_from("<HH", rm, uv_off + k * 4)
            r, g, b, flg = rm[col_off + k * 4 : col_off + k * 4 + 4]
            # PS2 vertex lighting 0..128 -> PSP 0..255 com ganho fiel ao GS
            col = pack_abgr8888(min(255, int(r * 2.4)), min(255, int(g * 2.4)), min(255, int(b * 2.4)), 255)
            verts.append((
                u16 / 4096.0, v16 / 4096.0, col,
                nx, ny, nz,
                px * scale, py * scale, pz * scale,
                flg,
            ))

        for k in range(2, vc):
            flg = verts[k][9]
            if flg == 6:  # ADC no-kick (inicio de nova strip)
                continue
            v0, v1, v2 = verts[k - 2][:9], verts[k - 1][:9], verts[k][:9]
            # Verificado: flg==4 ja e CW (cross.dot(N) < 0), flg==5 precisa trocar v1/v2
            if flg == 4:
                dst.extend((v0, v1, v2))
            else:
                dst.extend((v0, v2, v1))

    tris, nsub, bmin, bmax = write_dmcm_v2(os.path.join(out_dir, "room.dmcm"), buckets)
    print(f"[ROOM]  r002.fsd -> assets/rooms/r000_hall/room.dmcm: {tris} tris, {nsub} submeshes")
    print(f"        Bounds: X=[{bmin[0]:.2f}..{bmax[0]:.2f}] Y=[{bmin[1]:.2f}..{bmax[1]:.2f}] Z=[{bmin[2]:.2f}..{bmax[2]:.2f}]")

    # Calibra room.cfg no piso real (Y = 0.0) com cameras internas limpas de r002.fsd
    cfg_path = os.path.join(out_dir, "room.cfg")
    with open(cfg_path, "w", encoding="utf-8") as f:
        f.write("""# Sala real extraida de Devil May Cry 1 (USA) - Fsd/r002.fsd
room_name r002_mallet
model assets/rooms/r000_hall/room.dmcm
spawn 0.00 0.00 1.00 3.14159
bounds -5.50 0.00 -4.10 5.50 4.50 4.10

fog 12 10 16 10.0 46.0
ambient 160 154 168
light0 0.00 3.80 0.50 255 232 205
light1 -0.40 0.85 0.35 160 170 215

# Cameras fixas calibradas no piso real (Y = 0.0) de r002.fsd
cam -6.00 -1.20  6.00  4.60   0.00  2.20  3.60   0.00  1.00  0.00  56.0
cam -6.00 -4.60  6.00 -1.20  -3.60  2.20 -3.20   0.00  1.00 -1.00  58.0
cam  2.00 -1.20  6.00  4.60   3.80  2.10  2.40   0.00  1.00  0.00  58.0
""")
    print(f"[ROOM]  Gerado {cfg_path} calibrado no piso Y=0.00")


def main():
    dmc_data = sys.argv[1] if len(sys.argv) > 1 else "/mnt/c/Users/Gustavo Bispo/Downloads/Devil May Cry (USA)/data"
    proj_assets = sys.argv[2] if len(sys.argv) > 2 else "/home/gustavo_bispo/projetos/dmc_psp/assets"

    print(f"=== Extraindo assets reais do DMC1 (PS2) de: {dmc_data} ===")
    extract_tm2_to_dmct(os.path.join(dmc_data, "Etc/tle_u.tm2"), os.path.join(proj_assets, "ui/title_bg.dmct"))
    extract_tm2_to_dmct(os.path.join(dmc_data, "Etc/capcom.tm2"), os.path.join(proj_assets, "ui/capcom.dmct"))
    extract_first_dat_audio(dmc_data, os.path.join(proj_assets, "audio"))
    extract_dante(dmc_data, os.path.join(proj_assets, "dante"))
    extract_room_r002(dmc_data, os.path.join(proj_assets, "rooms/r000_hall"))
    print("=== Extracao concluida com sucesso! ===")


if __name__ == "__main__":
    main()
