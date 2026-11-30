#!/usr/bin/env python3
"""
Conversor standalone (Python 3 puro, sem dependencias externas) de PNG -> .dmct para PSP-3001.

Recursos otimizados para os 2 MB de VRAM (eDRAM) e GE do PSP:
- Decoder PNG puro em Python (zlib + struct): color types 0, 2, 3, 4, 6 e 1/2/4/8/16 bits + Adam7.
- Redimensionamento bilinear automatico para potencias de 2 (16..512, padrao max 128px).
- Quantizacao Median-Cut para paleta indexada de 4-bit (GU_PSM_T4, 16 cores, 0.5 byte/px)
  ou 8-bit (GU_PSM_T8, 256 cores, 1 byte/px), preservando alpha cutout no indice 0.
- Suporte tambem a formatos diretos 16-bit GU_PSM_5650 e GU_PSM_4444.
- Swizzle nativo de blocos 16x8 bytes do GE do PSP.

Uso CLI:
  python3 tools/psp_tex_convert.py tex.png -o assets/dante/tex.dmct --format clut4 --max-size 128
  python3 tools/psp_tex_convert.py --batch ./raw_pngs --out-dir ./assets/textures --format auto
"""

import argparse
import glob
import os
import struct
import zlib

GU_PSM_5650 = 0
GU_PSM_5551 = 1
GU_PSM_4444 = 2
GU_PSM_8888 = 3
GU_PSM_T4 = 4
GU_PSM_T8 = 5

TEX_FLAG_SWIZZLED = 1 << 0
TEX_FLAG_HAS_CLUT = 1 << 1

PNG_SIG = b"\x89PNG\r\n\x1a\n"

# Tabelas Adam7 para PNG interlaced (x0, y0, dx, dy)
_ADAM7 = (
    (0, 0, 8, 8),
    (4, 0, 8, 8),
    (0, 4, 4, 8),
    (2, 0, 4, 4),
    (0, 2, 2, 4),
    (1, 0, 2, 2),
    (0, 1, 1, 2),
)


def pack_abgr8888(r: int, g: int, b: int, a: int = 255) -> int:
    return ((a & 0xFF) << 24) | ((b & 0xFF) << 16) | ((g & 0xFF) << 8) | (r & 0xFF)


def swizzle_16x8(src_bytes: bytes, width_bytes: int, height: int) -> bytes:
    """Reorganiza buffer linear em blocos 16x8 bytes nativos do GE do PSP."""
    if width_bytes < 16 or height < 8 or (width_bytes % 16) != 0 or (height % 8) != 0:
        return src_bytes
    dst = bytearray(len(src_bytes))
    row_blocks = width_bytes // 16
    for y in range(height):
        by = y // 8
        ly = y - by * 8
        row_off = y * width_bytes
        for x in range(width_bytes):
            bx = x // 16
            lx = x - bx * 16
            baddr = (bx + by * row_blocks) * 128
            dst[baddr + lx + ly * 16] = src_bytes[row_off + x]
    return bytes(dst)


def unswizzle_16x8(src_bytes: bytes, width_bytes: int, height: int) -> bytes:
    """Inverso de swizzle_16x8 para validacao e testes."""
    if width_bytes < 16 or height < 8 or (width_bytes % 16) != 0 or (height % 8) != 0:
        return src_bytes
    dst = bytearray(len(src_bytes))
    row_blocks = width_bytes // 16
    for y in range(height):
        by = y // 8
        ly = y - by * 8
        row_off = y * width_bytes
        for x in range(width_bytes):
            bx = x // 16
            lx = x - bx * 16
            baddr = (bx + by * row_blocks) * 128
            dst[row_off + x] = src_bytes[baddr + lx + ly * 16]
    return bytes(dst)


def _paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def _unfilter_scanlines(raw: bytes, width: int, height: int, bpp_bytes: int,
                        stride: int, offset: int) -> tuple[list[bytearray], int]:
    rows: list[bytearray] = []
    prev = bytearray(stride)
    pos = offset
    for _ in range(height):
        ftype = raw[pos]
        pos += 1
        cur = bytearray(raw[pos:pos + stride])
        pos += stride
        if ftype == 1:  # Sub
            for i in range(bpp_bytes, stride):
                cur[i] = (cur[i] + cur[i - bpp_bytes]) & 0xFF
        elif ftype == 2:  # Up
            for i in range(stride):
                cur[i] = (cur[i] + prev[i]) & 0xFF
        elif ftype == 3:  # Average
            for i in range(stride):
                left = cur[i - bpp_bytes] if i >= bpp_bytes else 0
                cur[i] = (cur[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:  # Paeth
            for i in range(stride):
                a = cur[i - bpp_bytes] if i >= bpp_bytes else 0
                b = prev[i]
                c = prev[i - bpp_bytes] if i >= bpp_bytes else 0
                cur[i] = (cur[i] + _paeth(a, b, c)) & 0xFF
        elif ftype != 0:
            raise ValueError(f"Filtro PNG desconhecido: {ftype}")
        rows.append(cur)
        prev = cur
    return rows, pos


def _decode_row_to_rgba(row: bytearray, pw: int, bit_depth: int, color_type: int,
                        plte: bytes, trns: bytes, out_rgba: bytearray,
                        dst_y: int, dst_x0: int, dst_dx: int, full_w: int) -> None:
    def unpack_samples(n_samples: int) -> list[int]:
        if bit_depth == 8:
            return list(row[:n_samples])
        if bit_depth == 16:
            return [row[i * 2] for i in range(n_samples)]
        res = []
        mask = (1 << bit_depth) - 1
        per_byte = 8 // bit_depth
        for idx in range(n_samples):
            b = row[idx // per_byte]
            shift = 8 - bit_depth * ((idx % per_byte) + 1)
            res.append((b >> shift) & mask)
        return res

    scale_gray = 255 // ((1 << min(bit_depth, 8)) - 1) if color_type == 0 and bit_depth < 8 else 1

    if color_type == 6:  # RGBA
        s = unpack_samples(pw * 4)
        for ix in range(pw):
            di = (dst_y * full_w + (dst_x0 + ix * dst_dx)) * 4
            out_rgba[di:di + 4] = bytes(s[ix * 4:ix * 4 + 4])
    elif color_type == 2:  # RGB
        s = unpack_samples(pw * 3)
        tr = tg = tb = -1
        if len(trns) >= 6:
            tr, tg, tb = struct.unpack(">HHH", trns[:6])
            if bit_depth == 8:
                tr, tg, tb = tr & 0xFF, tg & 0xFF, tb & 0xFF
        for ix in range(pw):
            r, g, b = s[ix * 3], s[ix * 3 + 1], s[ix * 3 + 2]
            a = 0 if (tr >= 0 and r == tr and g == tg and b == tb) else 255
            di = (dst_y * full_w + (dst_x0 + ix * dst_dx)) * 4
            out_rgba[di], out_rgba[di + 1], out_rgba[di + 2], out_rgba[di + 3] = r, g, b, a
    elif color_type == 3:  # Indexed
        s = unpack_samples(pw)
        n_pal = len(plte) // 3
        for ix, pidx in enumerate(s):
            if pidx < n_pal:
                r = plte[pidx * 3]
                g = plte[pidx * 3 + 1]
                b = plte[pidx * 3 + 2]
            else:
                r = g = b = 0
            a = trns[pidx] if pidx < len(trns) else 255
            di = (dst_y * full_w + (dst_x0 + ix * dst_dx)) * 4
            out_rgba[di], out_rgba[di + 1], out_rgba[di + 2], out_rgba[di + 3] = r, g, b, a
    elif color_type == 4:  # Gray + Alpha
        s = unpack_samples(pw * 2)
        for ix in range(pw):
            v, a = s[ix * 2], s[ix * 2 + 1]
            di = (dst_y * full_w + (dst_x0 + ix * dst_dx)) * 4
            out_rgba[di], out_rgba[di + 1], out_rgba[di + 2], out_rgba[di + 3] = v, v, v, a
    elif color_type == 0:  # Grayscale
        s = unpack_samples(pw)
        tg = struct.unpack(">H", trns[:2])[0] if len(trns) >= 2 else -1
        for ix, raw_v in enumerate(s):
            v = raw_v * scale_gray
            a = 0 if (tg >= 0 and raw_v == (tg & 0xFF)) else 255
            di = (dst_y * full_w + (dst_x0 + ix * dst_dx)) * 4
            out_rgba[di], out_rgba[di + 1], out_rgba[di + 2], out_rgba[di + 3] = v, v, v, a
    else:
        raise ValueError(f"PNG color_type nao suportado: {color_type}")


def decode_png_bytes(data: bytes) -> tuple[int, int, bytes]:
    """Decodifica PNG em memoria para (width, height, rgba8888_bytes)."""
    if len(data) < 24 or data[:8] != PNG_SIG:
        raise ValueError("Arquivo nao possui assinatura PNG valida.")

    pos = 8
    width = height = 0
    bit_depth = color_type = interlace = 0
    plte = b""
    trns = b""
    idat_chunks: list[bytes] = []

    while pos + 8 <= len(data):
        clen, ctype = struct.unpack(">I4s", data[pos:pos + 8])
        pos += 8
        cdata = data[pos:pos + clen]
        pos += clen + 4  # pula dados + CRC

        if ctype == b"IHDR":
            width, height, bit_depth, color_type, _, _, interlace = struct.unpack(">IIBBBBB", cdata)
        elif ctype == b"PLTE":
            plte = cdata
        elif ctype == b"tRNS":
            trns = cdata
        elif ctype == b"IDAT":
            idat_chunks.append(cdata)
        elif ctype == b"IEND":
            break

    if width <= 0 or height <= 0:
        raise ValueError("IHDR invalido no PNG.")

    channels_map = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
    if color_type not in channels_map:
        raise ValueError(f"color_type PNG invalido: {color_type}")
    channels = channels_map[color_type]
    bits_per_pixel = channels * bit_depth
    bpp_bytes = max(1, (bits_per_pixel + 7) // 8)

    raw = zlib.decompress(b"".join(idat_chunks))
    out_rgba = bytearray(width * height * 4)

    if interlace == 0:
        stride = (width * bits_per_pixel + 7) // 8
        rows, _ = _unfilter_scanlines(raw, width, height, bpp_bytes, stride, 0)
        for y, row in enumerate(rows):
            _decode_row_to_rgba(row, width, bit_depth, color_type, plte, trns,
                                out_rgba, y, 0, 1, width)
    elif interlace == 1:
        raw_pos = 0
        for x0, y0, dx, dy in _ADAM7:
            pw = (width - x0 + dx - 1) // dx
            ph = (height - y0 + dy - 1) // dy
            if pw <= 0 or ph <= 0:
                continue
            stride = (pw * bits_per_pixel + 7) // 8
            rows, raw_pos = _unfilter_scanlines(raw, pw, ph, bpp_bytes, stride, raw_pos)
            for iy, row in enumerate(rows):
                _decode_row_to_rgba(row, pw, bit_depth, color_type, plte, trns,
                                    out_rgba, y0 + iy * dy, x0, dx, width)
    else:
        raise ValueError(f"Metodo de interlace PNG desconhecido: {interlace}")

    return width, height, bytes(out_rgba)


def nearest_pow2_clamped(val: int, min_size: int = 16, max_size: int = 128) -> int:
    if val <= min_size:
        return min_size
    p = min_size
    best = p
    best_dist = abs(p - val)
    while p < max_size:
        p *= 2
        d = abs(p - val)
        if d <= best_dist:
            best = p
            best_dist = d
    return min(best, max_size)


def resize_rgba_bilinear(rgba: bytes, src_w: int, src_h: int, dst_w: int, dst_h: int) -> bytes:
    if src_w == dst_w and src_h == dst_h:
        return rgba
    out = bytearray(dst_w * dst_h * 4)
    sx_ratio = src_w / float(dst_w)
    sy_ratio = src_h / float(dst_h)
    for dy in range(dst_h):
        fy = (dy + 0.5) * sy_ratio - 0.5
        y0 = max(0, min(src_h - 1, int(fy)))
        y1 = min(src_h - 1, y0 + 1)
        wy = max(0.0, fy - y0)
        wy0 = 1.0 - wy
        for dx in range(dst_w):
            fx = (dx + 0.5) * sx_ratio - 0.5
            x0 = max(0, min(src_w - 1, int(fx)))
            x1 = min(src_w - 1, x0 + 1)
            wx = max(0.0, fx - x0)
            wx0 = 1.0 - wx

            i00 = (y0 * src_w + x0) * 4
            i10 = (y0 * src_w + x1) * 4
            i01 = (y1 * src_w + x0) * 4
            i11 = (y1 * src_w + x1) * 4

            w00 = wx0 * wy0
            w10 = wx * wy0
            w01 = wx0 * wy
            w11 = wx * wy

            di = (dy * dst_w + dx) * 4
            for c in range(4):
                val = (
                    rgba[i00 + c] * w00 +
                    rgba[i10 + c] * w10 +
                    rgba[i01 + c] * w01 +
                    rgba[i11 + c] * w11
                )
                out[di + c] = max(0, min(255, int(val + 0.5)))
    return bytes(out)


def flip_rgba_vertical(rgba: bytes, w: int, h: int) -> bytes:
    stride = w * 4
    out = bytearray(len(rgba))
    for y in range(h):
        sy = (h - 1 - y) * stride
        dy = y * stride
        out[dy:dy + stride] = rgba[sy:sy + stride]
    return bytes(out)


def median_cut_palette(rgba: bytes, max_colors: int) -> tuple[list[tuple[int, int, int, int]], bytearray]:
    """
    Quantiza imagem RGBA8888 em ate `max_colors` (16 ou 256) usando Median-Cut.
    Reserva o indice 0 como transparente (0,0,0,0) se houver pixels com alpha < 128.
    """
    n_pixels = len(rgba) // 4
    has_cutout = False
    buckets: dict[int, list[int]] = {}  # rgb555 -> [count, sum_r, sum_g, sum_b, sum_a]

    for i in range(n_pixels):
        base = i * 4
        r, g, b, a = rgba[base], rgba[base + 1], rgba[base + 2], rgba[base + 3]
        if a < 128:
            has_cutout = True
            continue
        key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
        entry = buckets.get(key)
        if entry is None:
            buckets[key] = [1, r, g, b, a]
        else:
            entry[0] += 1
            entry[1] += r
            entry[2] += g
            entry[3] += b
            entry[4] += a

    palette: list[tuple[int, int, int, int]] = []
    target_opaque = max_colors - (1 if has_cutout else 0)
    if has_cutout:
        palette.append((0, 0, 0, 0))

    items: list[tuple[int, int, int, int, int]] = []
    for cnt, sr, sg, sb, sa in buckets.values():
        items.append((sr // cnt, sg // cnt, sb // cnt, sa // cnt, cnt))

    if len(items) <= target_opaque:
        for r, g, b, a, _ in items:
            palette.append((r, g, b, a))
    elif items:
        boxes = [items]
        while len(boxes) < target_opaque:
            # Escolhe caixa com maior amplitude ponderada (splitable > 1)
            best_idx = -1
            best_range = -1
            best_axis = 0
            for bi, box in enumerate(boxes):
                if len(box) <= 1:
                    continue
                for axis in range(3):
                    lo = min(c[axis] for c in box)
                    hi = max(c[axis] for c in box)
                    rng = hi - lo
                    if rng > best_range:
                        best_range = rng
                        best_idx = bi
                        best_axis = axis
            if best_idx < 0 or best_range == 0:
                break
            box = boxes.pop(best_idx)
            box.sort(key=lambda c: c[best_axis])
            total_w = sum(c[4] for c in box)
            half_w = total_w * 0.5
            acc = 0
            split = 1
            for idx in range(len(box) - 1):
                acc += box[idx][4]
                if acc >= half_w:
                    split = idx + 1
                    break
            boxes.append(box[:split])
            boxes.append(box[split:])

        for box in boxes:
            tw = sum(c[4] for c in box)
            r = sum(c[0] * c[4] for c in box) // tw
            g = sum(c[1] * c[4] for c in box) // tw
            b = sum(c[2] * c[4] for c in box) // tw
            a = sum(c[3] * c[4] for c in box) // tw
            palette.append((r, g, b, a))

    while len(palette) < max_colors:
        palette.append((0, 0, 0, 255))

    start_opaque = 1 if has_cutout else 0
    indices = bytearray(n_pixels)
    nearest_cache: dict[int, int] = {}

    for i in range(n_pixels):
        base = i * 4
        r, g, b, a = rgba[base], rgba[base + 1], rgba[base + 2], rgba[base + 3]
        if has_cutout and a < 128:
            indices[i] = 0
            continue
        key = (r << 16) | (g << 8) | b
        cached = nearest_cache.get(key)
        if cached is not None:
            indices[i] = cached
            continue
        best_p = start_opaque
        best_dist = 1 << 30
        for pi in range(start_opaque, len(palette)):
            pr, pg, pb, _ = palette[pi]
            dr = r - pr
            dg = g - pg
            db = b - pb
            d = dr * dr + dg * dg + db * db
            if d < best_dist:
                best_dist = d
                best_p = pi
                if d == 0:
                    break
        nearest_cache[key] = best_p
        indices[i] = best_p

    return palette[:max_colors], indices


def convert_rgba_to_dmct(
    rgba: bytes,
    src_w: int,
    src_h: int,
    out_path: str,
    tex_format: str = "auto",
    max_size: int = 128,
    dst_w: int = 0,
    dst_h: int = 0,
    flip_y: bool = False,
) -> dict:
    """Converte buffer RGBA8888 para arquivo binario .dmct (pow2 + paleta 4/8-bit + swizzle 16x8)."""
    if dst_w <= 0:
        min_w = 32 if tex_format == "clut4" else 16
        dst_w = nearest_pow2_clamped(src_w, min_w, max_size)
    if dst_h <= 0:
        dst_h = nearest_pow2_clamped(src_h, 16, max_size)

    resized = resize_rgba_bilinear(rgba, src_w, src_h, dst_w, dst_h)
    if flip_y:
        resized = flip_rgba_vertical(resized, dst_w, dst_h)

    chosen = tex_format
    if chosen == "auto":
        # Se couber em <= 16 cores exatas, usa CLUT4 (0.5 byte/px); senao CLUT8
        uniq = set()
        for i in range(0, len(resized), 4):
            if resized[i + 3] < 128:
                uniq.add((-1, -1, -1))
            else:
                uniq.add((resized[i], resized[i + 1], resized[i + 2]))
            if len(uniq) > 16:
                break
        chosen = "clut4" if len(uniq) <= 16 else "clut8"

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)

    if chosen in ("clut4", "clut8"):
        max_colors = 16 if chosen == "clut4" else 256
        psm = GU_PSM_T4 if chosen == "clut4" else GU_PSM_T8
        palette, indices = median_cut_palette(resized, max_colors)

        clut_bytes = bytearray(max_colors * 4)
        for i, (r, g, b, a) in enumerate(palette):
            struct.pack_into("<I", clut_bytes, i * 4, pack_abgr8888(r, g, b, a))

        if chosen == "clut4":
            width_bytes = dst_w // 2
            packed = bytearray(width_bytes * dst_h)
            for y in range(dst_h):
                src_row = y * dst_w
                dst_row = y * width_bytes
                for bx in range(width_bytes):
                    lo = indices[src_row + bx * 2] & 0x0F
                    hi = indices[src_row + bx * 2 + 1] & 0x0F
                    packed[dst_row + bx] = (hi << 4) | lo
            linear = bytes(packed)
        else:
            width_bytes = dst_w
            linear = bytes(indices)

        can_swizzle = width_bytes >= 16 and (width_bytes % 16) == 0 and dst_h >= 8 and (dst_h % 8) == 0
        pix_out = swizzle_16x8(linear, width_bytes, dst_h) if can_swizzle else linear
        flags = (TEX_FLAG_SWIZZLED if can_swizzle else 0) | TEX_FLAG_HAS_CLUT
        hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, psm, dst_w, dst_h, flags, max_colors, len(pix_out))
        with open(out_path, "wb") as f:
            f.write(hdr)
            f.write(clut_bytes)
            f.write(pix_out)
        return {
            "path": out_path,
            "format": chosen,
            "psm": psm,
            "width": dst_w,
            "height": dst_h,
            "swizzled": can_swizzle,
            "clut_entries": max_colors,
            "vram_bytes": len(pix_out),
            "file_bytes": len(hdr) + len(clut_bytes) + len(pix_out),
        }

    # Formatos diretos 16-bit (GU_PSM_5650 / GU_PSM_4444)
    psm = GU_PSM_4444 if chosen == "4444" else GU_PSM_5650
    raw16 = bytearray(dst_w * dst_h * 2)
    n_px = dst_w * dst_h
    if psm == GU_PSM_4444:
        for i in range(n_px):
            b = i * 4
            r = resized[b] >> 4
            g = resized[b + 1] >> 4
            bl = resized[b + 2] >> 4
            a = resized[b + 3] >> 4
            struct.pack_into("<H", raw16, i * 2, (a << 12) | (bl << 8) | (g << 4) | r)
    else:
        for i in range(n_px):
            b = i * 4
            r = resized[b] >> 3
            g = resized[b + 1] >> 2
            bl = resized[b + 2] >> 3
            struct.pack_into("<H", raw16, i * 2, (bl << 11) | (g << 5) | r)

    width_bytes = dst_w * 2
    can_swizzle = width_bytes >= 16 and (width_bytes % 16) == 0 and dst_h >= 8 and (dst_h % 8) == 0
    pix_out = swizzle_16x8(bytes(raw16), width_bytes, dst_h) if can_swizzle else bytes(raw16)
    flags = TEX_FLAG_SWIZZLED if can_swizzle else 0
    hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, psm, dst_w, dst_h, flags, 0, len(pix_out))
    with open(out_path, "wb") as f:
        f.write(hdr)
        f.write(pix_out)
    return {
        "path": out_path,
        "format": chosen,
        "psm": psm,
        "width": dst_w,
        "height": dst_h,
        "swizzled": can_swizzle,
        "clut_entries": 0,
        "vram_bytes": len(pix_out),
        "file_bytes": len(hdr) + len(pix_out),
    }


def convert_png_bytes_to_dmct(
    png_bytes: bytes,
    out_path: str,
    tex_format: str = "auto",
    max_size: int = 128,
    dst_w: int = 0,
    dst_h: int = 0,
    flip_y: bool = False,
) -> dict:
    w, h, rgba = decode_png_bytes(png_bytes)
    return convert_rgba_to_dmct(
        rgba, w, h, out_path,
        tex_format=tex_format, max_size=max_size,
        dst_w=dst_w, dst_h=dst_h, flip_y=flip_y,
    )


def convert_png_file_to_dmct(
    in_path: str,
    out_path: str,
    tex_format: str = "auto",
    max_size: int = 128,
    dst_w: int = 0,
    dst_h: int = 0,
    flip_y: bool = False,
) -> dict:
    with open(in_path, "rb") as f:
        data = f.read()
    return convert_png_bytes_to_dmct(
        data, out_path,
        tex_format=tex_format, max_size=max_size,
        dst_w=dst_w, dst_h=dst_h, flip_y=flip_y,
    )


def main() -> int:
    p = argparse.ArgumentParser(
        description="Converte PNGs (DMC1/Noesis/Blender) para .dmct do PSP-3001 (pow2 + T4/T8 + swizzle 16x8)"
    )
    p.add_argument("input", nargs="?", help="Arquivo PNG de entrada")
    p.add_argument("-o", "--out", default="", help="Arquivo .dmct de saida")
    p.add_argument("--batch", default="", help="Diretorio com arquivos .png para converter em lote")
    p.add_argument("--out-dir", default="", help="Diretorio de saida para --batch")
    p.add_argument("--format", choices=["auto", "clut4", "clut8", "5650", "4444"], default="clut8",
                   help="Formato PSP: clut4 (0.5 B/px), clut8 (1 B/px), auto, 5650 ou 4444")
    p.add_argument("--max-size", type=int, default=128, choices=[16, 32, 64, 128, 256, 512],
                   help="Resolucao maxima em potencia de 2 (padrao: 128)")
    p.add_argument("--width", type=int, default=0, help="Forca largura exata em potencia de 2")
    p.add_argument("--height", type=int, default=0, help="Forca altura exata em potencia de 2")
    p.add_argument("--flip-y", action="store_true", help="Inverte imagem verticalmente")
    args = p.parse_args()

    if args.batch:
        pngs = sorted(glob.glob(os.path.join(args.batch, "*.png")))
        if not pngs:
            raise SystemExit(f"Nenhum PNG encontrado em {args.batch}")
        out_dir = args.out_dir or args.batch
        os.makedirs(out_dir, exist_ok=True)
        total_vram = 0
        for src in pngs:
            stem = os.path.splitext(os.path.basename(src))[0]
            dst = os.path.join(out_dir, f"{stem}.dmct")
            info = convert_png_file_to_dmct(
                src, dst, tex_format=args.format, max_size=args.max_size,
                dst_w=args.width, dst_h=args.height, flip_y=args.flip_y,
            )
            total_vram += info["vram_bytes"]
            print(
                f"[DMCT] {os.path.basename(src)} -> {os.path.basename(dst)} "
                f"({info['width']}x{info['height']} {info['format']}, swiz={info['swizzled']}, "
                f"VRAM={info['vram_bytes'] / 1024.0:.1f} KB)"
            )
        print(f"[RESUMO] {len(pngs)} texturas convertidas | Total VRAM: {total_vram / 1024.0:.1f} KB / 1232.0 KB livres")
        return 0

    if not args.input:
        p.error("Informe um arquivo PNG ou use --batch <diretorio>.")

    out_path = args.out or (os.path.splitext(args.input)[0] + ".dmct")
    info = convert_png_file_to_dmct(
        args.input, out_path, tex_format=args.format, max_size=args.max_size,
        dst_w=args.width, dst_h=args.height, flip_y=args.flip_y,
    )
    print(
        f"[DMCT] {args.input} -> {info['path']} "
        f"({info['width']}x{info['height']} {info['format']}, swiz={info['swizzled']}, "
        f"CLUT={info['clut_entries']}, VRAM={info['vram_bytes'] / 1024.0:.1f} KB)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
