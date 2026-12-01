#!/usr/bin/env python3
"""
Renderizador 3D por software fiel ao PSP (libgu/libgum) para inspeção visual do Dante:
- Carrega literalmente assets/dante/dante.dmcm, dante_skin.bin, dante_anims.bin, sword.dmcm e *.dmct (swizzled)
- Aplica a cinemática direta (FK) exata de kDanteBones (PL00.PLD 0x378e0) + LBS 3 ossos + M_sheath na bone 2
- Renderiza sombra circular suave no chão + Frente / Lado / Costas em extracted_preview/dante_check.png
"""

import math
import os
import struct
import zlib

ASSETS_DANTE = "/home/gustavo_bispo/projetos/dmc_psp/assets/dante"
OUT_PNG = "/home/gustavo_bispo/projetos/dmc_psp/extracted_preview/dante_check.png"

GU_PSM_T4 = 4
GU_PSM_T8 = 5
SUBMESH_HAS_TEXTURE = 1 << 0
SUBMESH_ALPHA_CUTOUT = 1 << 1
SUBMESH_DOUBLE_SIDED = 1 << 2
SUBMESH_UNLIT = 1 << 3

DANTE_BONES = [
    (-1, ( 0.0000, 1.1000, -0.0060)), # 0 Root
    ( 0, ( 0.0000, 1.1000, -0.0060)), # 1 Waist (parent=0 per PL00.PLD)
    ( 1, ( 0.0000, 1.3400, -0.0500)), # 2 Chest
    ( 2, ( 0.0000, 1.5500, -0.0600)), # 3 Neck
    ( 3, ( 0.0000, 1.6200, -0.0400)), # 4 Head
    ( 2, (-0.0300, 1.5000, -0.0500)), # 5 R Clavicle
    ( 5, (-0.1850, 1.5350, -0.0500)), # 6 R Upper Arm
    ( 6, (-0.4600, 1.5350, -0.0500)), # 7 R Forearm
    ( 7, (-0.7350, 1.5350, -0.0250)), # 8 R Hand
    ( 8, (-0.7750, 1.5150,  0.0170)), # 9 R Thumb
    ( 8, (-0.8200, 1.5500, -0.0110)), # 10 R Fingers A
    ( 8, (-0.8210, 1.5501, -0.0410)), # 11 R Fingers B
    ( 2, ( 0.0300, 1.5000, -0.0500)), # 12 L Clavicle
    (12, ( 0.1850, 1.5350, -0.0500)), # 13 L Upper Arm
    (13, ( 0.4600, 1.5350, -0.0500)), # 14 L Forearm
    (14, ( 0.7350, 1.5350, -0.0250)), # 15 L Hand
    (15, ( 0.7750, 1.5150,  0.0170)), # 16 L Thumb
    (15, ( 0.8200, 1.5500, -0.0110)), # 17 L Fingers A
    (15, ( 0.8210, 1.5501, -0.0410)), # 18 L Fingers B
    ( 0, ( 0.0000, 1.1000, -0.0060)), # 19 Pelvis
    (19, (-0.1100, 1.0300,  0.0200)), # 20 R Thigh
    (20, (-0.1100, 0.5597,  0.0202)), # 21 R Shin
    (21, (-0.1110, 0.1338,  0.0200)), # 22 R Foot
    (22, (-0.1157, 0.0137,  0.1099)), # 23 R Toe
    (19, ( 0.1100, 1.0300,  0.0200)), # 24 L Thigh
    (24, ( 0.1100, 0.5597,  0.0202)), # 25 L Shin
    (25, ( 0.1100, 0.1338,  0.0200)), # 26 L Foot
    (26, ( 0.1147, 0.0137,  0.1099)), # 27 L Toe
]

BONE_ORDER = [
    0, 19, 1, 2, 3, 4,
    5, 6, 7, 8, 9, 10, 11,
    12, 13, 14, 15, 16, 17, 18,
    20, 21, 22, 23,
    24, 25, 26, 27,
]


def unswizzle_psp_16x8(src: bytes, width_bytes: int, height: int) -> bytes:
    dst = bytearray(width_bytes * height)
    row_blocks = width_bytes // 16
    for y in range(height):
        by = y // 8
        ly = y % 8
        for x in range(width_bytes):
            bx = x // 16
            lx = x % 16
            baddr = (bx + by * row_blocks) * 128
            dst[x + y * width_bytes] = src[baddr + lx + ly * 16]
    return bytes(dst)


def load_dmct(path: str):
    data = open(path, "rb").read()
    magic, ver, psm, w, h, flags, cc, dsz = struct.unpack_from("<4sHHHHHHI", data, 0)
    assert magic == b"DMCT" and ver == 1
    off = 20
    clut = data[off : off + cc * 4]
    off += cc * 4
    pix = data[off : off + dsz]
    wb = (w // 2) if psm == GU_PSM_T4 else w
    if flags & 1:
        pix = unswizzle_psp_16x8(pix, wb, h)
    rgba = bytearray(w * h * 4)
    if psm == GU_PSM_T8:
        for i in range(w * h):
            idx = pix[i]
            rgba[i * 4 : i * 4 + 4] = clut[idx * 4 : idx * 4 + 4]
    elif psm == GU_PSM_T4:
        for y in range(h):
            for bx in range(wb):
                b = pix[y * wb + bx]
                lo = b & 0x0F
                hi = (b >> 4) & 0x0F
                i0 = (y * w + bx * 2) * 4
                i1 = i0 + 4
                rgba[i0 : i0 + 4] = clut[lo * 4 : lo * 4 + 4]
                rgba[i1 : i1 + 4] = clut[hi * 4 : hi * 4 + 4]
    return w, h, bytes(rgba)


def load_dmcm(path: str):
    data = open(path, "rb").read()
    magic, ver, nsub, nvert = struct.unpack_from("<4sHHI", data, 0)
    assert magic == b"DMCM" and ver == 2
    submeshes = []
    off = 36
    for _ in range(nsub):
        tbytes, voff, vcnt, flags = struct.unpack_from("<32sIII", data, off)
        tname = tbytes.split(b"\x00", 1)[0].decode("ascii", errors="ignore")
        submeshes.append((tname, voff, vcnt, flags))
        off += 44
    verts = []
    for i in range(nvert):
        verts.append(struct.unpack_from("<ffIffffff", data, off + i * 36))
    return submeshes, verts


def load_skin(path: str):
    data = open(path, "rb").read()
    magic, ver, cnt = struct.unpack_from("<4sII", data, 0)
    assert magic == b"DMCS" and ver == 1
    return [struct.unpack_from("<6B", data, 12 + i * 6) for i in range(cnt)]


def load_anim_clip0_frame0(path: str):
    data = open(path, "rb").read()
    magic, ver, nclip = struct.unpack_from("<4sHH", data, 0)
    assert magic == b"DMCA" and ver == 1
    nf, fps = struct.unpack_from("<HH", data, 8)
    return [struct.unpack_from("<3f", data, 12 + b * 12) for b in range(28)]


def mat_mul(a, b):
    r = [[0.0] * 4 for _ in range(3)]
    for row in range(3):
        for col in range(3):
            r[row][col] = (a[row][0] * b[0][col] +
                           a[row][1] * b[1][col] +
                           a[row][2] * b[2][col])
        r[row][3] = (a[row][0] * b[0][3] +
                     a[row][1] * b[1][3] +
                     a[row][2] * b[2][3] + a[row][3])
    return r


def mat_trs(t, rot):
    sx, cx = math.sin(rot[0]), math.cos(rot[0])
    sy, cy = math.sin(rot[1]), math.cos(rot[1])
    sz, cz = math.sin(rot[2]), math.cos(rot[2])
    return [
        [cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx, t[0]],
        [sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx, t[1]],
        [-sy,     cy * sx,                cy * cx,                t[2]],
    ]


def mat_pt(m, p):
    return (
        m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3],
        m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3],
        m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3],
    )


def mat_nrm(m, n):
    return (
        m[0][0] * n[0] + m[0][1] * n[1] + m[0][2] * n[2],
        m[1][0] * n[0] + m[1][1] * n[1] + m[1][2] * n[2],
        m[2][0] * n[0] + m[2][1] * n[1] + m[2][2] * n[2],
    )


def v_norm(v):
    l = math.sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2])
    return (v[0]/l, v[1]/l, v[2]/l) if l > 1e-6 else (0.0, 0.0, 0.0)


def v_cross(a, b):
    return (a[1]*b[2] - a[2]*b[1], a[2]*b[0] - a[0]*b[2], a[0]*b[1] - a[1]*b[0])


def mat_basis_z_up(dir_z, hint_y, t):
    bz = v_norm(dir_z)
    bx = v_norm(v_cross(hint_y, bz))
    by = v_cross(bz, bx)
    return [
        [bx[0], by[0], bz[0], t[0]],
        [bx[1], by[1], bz[1], t[1]],
        [bx[2], by[2], bz[2], t[2]],
    ]


def render_panel(tris_data, textures, cam_eye, cam_tgt, pw, ph, fov_deg=34.0):
    # Camera basis (Right-handed)
    fwd = v_norm((cam_tgt[0] - cam_eye[0], cam_tgt[1] - cam_eye[1], cam_tgt[2] - cam_eye[2]))
    right = v_norm(v_cross(fwd, (0.0, 1.0, 0.0)))
    up = v_cross(right, fwd)

    f_tan = 1.0 / math.tan(math.radians(fov_deg) * 0.5)
    aspect = pw / float(ph)
    sx_proj = (f_tan / aspect) * (pw * 0.5)
    sy_proj = f_tan * (ph * 0.5)

    # Background gothic gradient
    col_buf = bytearray(pw * ph * 3)
    z_buf = [1e9] * (pw * ph)
    for y in range(ph):
        t = y / float(ph - 1)
        br = int(28 + 18 * (1.0 - t))
        bg = int(31 + 20 * (1.0 - t))
        bb = int(38 + 24 * (1.0 - t))
        row_px = bytes((br, bg, bb)) * pw
        col_buf[y * pw * 3 : (y + 1) * pw * 3] = row_px

    # Draw soft circular floor shadow under Dante (Y = 0)
    sh_in_r, sh_out_r = 0.21, 0.46
    sh_tris = []
    segs = 28
    for i in range(segs):
        a0 = 2.0 * math.pi * i / segs
        a1 = 2.0 * math.pi * (i + 1) / segs
        c0, s0, c1, s1 = math.cos(a0), math.sin(a0), math.cos(a1), math.sin(a1)
        sh_tris.append(((0.0, 0.005, 0.0, 0.65), (c1*sh_in_r, 0.005, s1*sh_in_r, 0.45), (c0*sh_in_r, 0.005, s0*sh_in_r, 0.45)))
        sh_tris.append(((c0*sh_in_r, 0.005, s0*sh_in_r, 0.45), (c1*sh_in_r, 0.005, s1*sh_in_r, 0.45), (c1*sh_out_r, 0.005, s1*sh_out_r, 0.0)))
        sh_tris.append(((c0*sh_in_r, 0.005, s0*sh_in_r, 0.45), (c1*sh_out_r, 0.005, s1*sh_out_r, 0.0), (c0*sh_out_r, 0.005, s0*sh_out_r, 0.0)))

    def proj_pt(p):
        vx = p[0] - cam_eye[0]
        vy = p[1] - cam_eye[1]
        vz = p[2] - cam_eye[2]
        cx = vx * right[0] + vy * right[1] + vz * right[2]
        cy = vx * up[0] + vy * up[1] + vz * up[2]
        cz = vx * fwd[0] + vy * fwd[1] + vz * fwd[2]
        if cz < 0.1:
            return None
        invz = 1.0 / cz
        sx = pw * 0.5 + cx * sx_proj * invz
        sy = ph * 0.5 - cy * sy_proj * invz
        return (sx, sy, invz)

    # Subtle stone floor plane under Dante so the circular shadow depth/radius is clearly verifiable
    fl_pts = [(-1.2, 0.0, -1.2), (1.2, 0.0, -1.2), (1.2, 0.0, 1.2), (-1.2, 0.0, 1.2)]
    fq = [proj_pt(p) for p in fl_pts]
    if all(fq):
        for t_idx in ((0, 1, 2), (0, 2, 3)):
            q0, q1, q2 = fq[t_idx[0]], fq[t_idx[1]], fq[t_idx[2]]
            minx = max(0, int(math.floor(min(q0[0], q1[0], q2[0]))))
            maxx = min(pw - 1, int(math.ceil(max(q0[0], q1[0], q2[0]))))
            miny = max(0, int(math.floor(min(q0[1], q1[1], q2[1]))))
            maxy = min(ph - 1, int(math.ceil(max(q0[1], q1[1], q2[1]))))
            area = (q1[0] - q0[0]) * (q2[1] - q0[1]) - (q2[0] - q0[0]) * (q1[1] - q0[1])
            if abs(area) > 1e-5:
                inva = 1.0 / area
                for py in range(miny, maxy + 1):
                    for px in range(minx, maxx + 1):
                        x, y = px + 0.5, py + 0.5
                        w0 = ((q1[0] - x) * (q2[1] - y) - (q2[0] - x) * (q1[1] - y)) * inva
                        w1 = ((q2[0] - x) * (q0[1] - y) - (q0[0] - x) * (q2[1] - y)) * inva
                        w2 = 1.0 - w0 - w1
                        if (w0 >= 0 and w1 >= 0 and w2 >= 0) or (w0 <= 0 and w1 <= 0 and w2 <= 0):
                            idx = (py * pw + px) * 3
                            col_buf[idx] = 66; col_buf[idx + 1] = 69; col_buf[idx + 2] = 78

    # Render floor grid subtle reference + circular shadow
    for p0, p1, p2 in sh_tris:
        q0, q1, q2 = proj_pt(p0), proj_pt(p1), proj_pt(p2)
        if not q0 or not q1 or not q2:
            continue
        minx = max(0, int(math.floor(min(q0[0], q1[0], q2[0]))))
        maxx = min(pw - 1, int(math.ceil(max(q0[0], q1[0], q2[0]))))
        miny = max(0, int(math.floor(min(q0[1], q1[1], q2[1]))))
        maxy = min(ph - 1, int(math.ceil(max(q0[1], q1[1], q2[1]))))
        area = (q1[0] - q0[0]) * (q2[1] - q0[1]) - (q2[0] - q0[0]) * (q1[1] - q0[1])
        if abs(area) < 1e-5:
            continue
        inva = 1.0 / area
        for py in range(miny, maxy + 1):
            for px in range(minx, maxx + 1):
                x, y = px + 0.5, py + 0.5
                w0 = ((q1[0] - x) * (q2[1] - y) - (q2[0] - x) * (q1[1] - y)) * inva
                w1 = ((q2[0] - x) * (q0[1] - y) - (q0[0] - x) * (q2[1] - y)) * inva
                w2 = 1.0 - w0 - w1
                if (w0 >= 0 and w1 >= 0 and w2 >= 0) or (w0 <= 0 and w1 <= 0 and w2 <= 0):
                    a = max(0.0, min(1.0, abs(w0) * p0[3] + abs(w1) * p1[3] + abs(w2) * p2[3]))
                    idx = (py * pw + px) * 3
                    col_buf[idx] = int(col_buf[idx] * (1.0 - a) + 6 * a)
                    col_buf[idx + 1] = int(col_buf[idx + 1] * (1.0 - a) + 6 * a)
                    col_buf[idx + 2] = int(col_buf[idx + 2] * (1.0 - a) + 10 * a)

    # Key directional lighting matching gothic hall + warm front key so details show crisply
    l_key = v_norm((0.35, 0.72, 0.60))
    l_rim = v_norm((-0.55, 0.40, -0.73))

    for tname, flags, verts in tris_data:
        tex = textures.get(tname)
        double_sided = (flags & SUBMESH_DOUBLE_SIDED) != 0
        alpha_cutout = (flags & SUBMESH_ALPHA_CUTOUT) != 0
        tw, th, trgba = tex if tex else (1, 1, b"\xff\xff\xff\xff")

        for i in range(0, len(verts) - 2, 3):
            v0, v1, v2 = verts[i], verts[i + 1], verts[i + 2]
            q0 = proj_pt(v0[6:9])
            q1 = proj_pt(v1[6:9])
            q2 = proj_pt(v2[6:9])
            if not q0 or not q1 or not q2:
                continue

            # Compute world face normal to verify front-facing winding consistently
            e1 = (v1[6] - v0[6], v1[7] - v0[7], v1[8] - v0[8])
            e2 = (v2[6] - v0[6], v2[7] - v0[7], v2[8] - v0[8])
            fn = v_cross(e1, e2)
            # Flip because GU_CW has inward/outward opposite to CCW; check camera view vector
            to_cam = (cam_eye[0] - v0[6], cam_eye[1] - v0[7], cam_eye[2] - v0[8])
            if not double_sided:
                # GU_CW in ensure_cw_winding ensures cross(e1, e2) . n <= 0 (so -fn points outward)
                if (fn[0] * to_cam[0] + fn[1] * to_cam[1] + fn[2] * to_cam[2]) > 0.0:
                    continue

            area = (q1[0] - q0[0]) * (q2[1] - q0[1]) - (q2[0] - q0[0]) * (q1[1] - q0[1])
            if abs(area) < 1e-4:
                continue
            inva = 1.0 / area
            minx = max(0, int(math.floor(min(q0[0], q1[0], q2[0]))))
            maxx = min(pw - 1, int(math.ceil(max(q0[0], q1[0], q2[0]))))
            miny = max(0, int(math.floor(min(q0[1], q1[1], q2[1]))))
            maxy = min(ph - 1, int(math.ceil(max(q0[1], q1[1], q2[1]))))

            # Perspective-correct attributes
            u0, w0_p = v0[0] * q0[2], v0[1] * q0[2]
            u1, w1_p = v1[0] * q1[2], v1[1] * q1[2]
            u2, w2_p = v2[0] * q2[2], v2[1] * q2[2]

            # Vertex lighting
            lit = []
            for v in (v0, v1, v2):
                nx, ny, nz = v[3], v[4], v[5]
                d1 = max(0.0, nx * l_key[0] + ny * l_key[1] + nz * l_key[2])
                d2 = max(0.0, nx * l_rim[0] + ny * l_rim[1] + nz * l_rim[2])
                lr = min(1.35, 0.42 + 0.78 * d1 + 0.25 * d2)
                lg = min(1.35, 0.42 + 0.72 * d1 + 0.22 * d2)
                lb = min(1.35, 0.44 + 0.68 * d1 + 0.26 * d2)
                lit.append((lr, lg, lb))

            for py in range(miny, maxy + 1):
                for px in range(minx, maxx + 1):
                    x, y = px + 0.5, py + 0.5
                    b0 = ((q1[0] - x) * (q2[1] - y) - (q2[0] - x) * (q1[1] - y)) * inva
                    b1 = ((q2[0] - x) * (q0[1] - y) - (q0[0] - x) * (q2[1] - y)) * inva
                    b2 = 1.0 - b0 - b1
                    if b0 < -1e-4 or b1 < -1e-4 or b2 < -1e-4:
                        continue
                    invz = b0 * q0[2] + b1 * q1[2] + b2 * q2[2]
                    if invz <= 0.0:
                        continue
                    depth = 1.0 / invz
                    pidx = py * pw + px
                    if depth >= z_buf[pidx]:
                        continue
                    tu = ((b0 * u0 + b1 * u1 + b2 * u2) * depth) % 1.0
                    tv = ((b0 * w0_p + b1 * w1_p + b2 * w2_p) * depth) % 1.0
                    tx = min(tw - 1, max(0, int(tu * tw)))
                    ty = min(th - 1, max(0, int(tv * th)))
                    ti = (ty * tw + tx) * 4
                    ta = trgba[ti + 3]
                    if alpha_cutout and ta <= 32:
                        continue
                    z_buf[pidx] = depth
                    lr = b0 * lit[0][0] + b1 * lit[1][0] + b2 * lit[2][0]
                    lg = b0 * lit[0][1] + b1 * lit[1][1] + b2 * lit[2][1]
                    lb = b0 * lit[0][2] + b1 * lit[1][2] + b2 * lit[2][2]
                    ci = pidx * 3
                    col_buf[ci]     = min(255, int(trgba[ti]     * lr))
                    col_buf[ci + 1] = min(255, int(trgba[ti + 1] * lg))
                    col_buf[ci + 2] = min(255, int(trgba[ti + 2] * lb))

    return col_buf


def write_png_rgb(path: str, w: int, h: int, rgb: bytes):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    stride = w * 3
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw.extend(rgb[y * stride : (y + 1) * stride])
    def chunk(tag, payload):
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=6)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", idat))
        f.write(chunk(b"IEND", b""))


def main():
    textures = {}
    for fn in os.listdir(ASSETS_DANTE):
        if fn.endswith(".dmct"):
            textures[fn] = load_dmct(os.path.join(ASSETS_DANTE, fn))

    sub_body, v_body = load_dmcm(os.path.join(ASSETS_DANTE, "dante.dmcm"))
    skins = load_skin(os.path.join(ASSETS_DANTE, "dante_skin.bin"))
    pose = list(load_anim_clip0_frame0(os.path.join(ASSETS_DANTE, "dante_anims.bin")))
    # Exact Idle leg stance from dante.cpp
    pose[20] = (-0.05, 0.04, 0.03)
    pose[21] = ( 0.07, 0.00, 0.00)
    pose[24] = ( 0.05, -0.04, -0.03)
    pose[25] = ( 0.07, 0.00, 0.00)

    bone_world = [None] * 28
    bone_skin = [None] * 28
    for b in BONE_ORDER:
        p, bp = DANTE_BONES[b]
        if p >= 0:
            pp = DANTE_BONES[p][1]
            rel = (bp[0] - pp[0], bp[1] - pp[1], bp[2] - pp[2])
        else:
            rel = bp
        loc = mat_trs(rel, pose[b])
        bone_world[b] = mat_mul(bone_world[p], loc) if p >= 0 else loc
        inv_bind = [[1,0,0,-bp[0]], [0,1,0,-bp[1]], [0,0,1,-bp[2]]]
        bone_skin[b] = mat_mul(bone_world[b], inv_bind)

    posed_body = []
    for i, v in enumerate(v_body):
        b0, b1, b2, w0, w1, w2 = skins[i]
        s = w0 + w1 + w2
        inv = (1.0 / s) if s > 0 else 1.0
        px = py = pz = nx = ny = nz = 0.0
        for b, w in ((b0, w0), (b1, w1), (b2, w2)):
            if w <= 0:
                continue
            f = w * inv
            m = bone_skin[b]
            tp = mat_pt(m, v[6:9])
            tn = mat_nrm(m, v[3:6])
            px += f * tp[0]; py += f * tp[1]; pz += f * tp[2]
            nx += f * tn[0]; ny += f * tn[1]; nz += f * tn[2]
        posed_body.append((v[0], v[1], v[2], nx, ny, nz, px, py, pz))

    tris_data = []
    for tname, voff, vcnt, flags in sub_body:
        tris_data.append((tname, flags, posed_body[voff : voff + vcnt]))

    # Add Force Edge sheathed on Chest bone 2 with exact M_sheath
    sub_sw, v_sw = load_dmcm(os.path.join(ASSETS_DANTE, "sword.dmcm"))
    m_sheath = mat_basis_z_up((0.30, -0.952, -0.055), (0.0, 0.0, -1.0), (-0.06, 0.14, -0.135))
    m_sw = mat_mul(bone_world[2], m_sheath)
    posed_sw = []
    for v in v_sw:
        tp = mat_pt(m_sw, v[6:9])
        tn = mat_nrm(m_sw, v[3:6])
        posed_sw.append((v[0], v[1], v[2], tn[0], tn[1], tn[2], tp[0], tp[1], tp[2]))
    for tname, voff, vcnt, flags in sub_sw:
        tris_data.append((tname, flags, posed_sw[voff : voff + vcnt]))

    pw, ph = 360, 560
    p_front = render_panel(tris_data, textures, (0.0, 0.96,  3.15), (0.0, 0.92, 0.0), pw, ph)
    p_side  = render_panel(tris_data, textures, (3.15, 0.96,  0.10), (0.0, 0.92, 0.0), pw, ph)
    p_back  = render_panel(tris_data, textures, (0.0, 0.96, -3.15), (0.0, 0.92, 0.0), pw, ph)

    W = pw * 3
    out = bytearray(W * ph * 3)
    for y in range(ph):
        row = y * pw * 3
        out[y * W * 3 : y * W * 3 + pw * 3] = p_front[row : row + pw * 3]
        out[y * W * 3 + pw * 3 : y * W * 3 + pw * 6] = p_side[row : row + pw * 3]
        out[y * W * 3 + pw * 6 : y * W * 3 + pw * 9] = p_back[row : row + pw * 3]
    write_png_rgb(OUT_PNG, W, ph, bytes(out))
    print(f"[PREVIEW] Renderizado {OUT_PNG} ({W}x{ph}) com sucesso!")


if __name__ == "__main__":
    main()
