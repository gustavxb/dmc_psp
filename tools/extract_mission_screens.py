#!/usr/bin/env python3
"""Extrai os cards reais de missao do DMC1 (STATUS_U/MI_IMG_U.ITM = sequencia de TIM2) para PNG
(extracted_preview/mission_screens/) e gera assets/ui/mission_XX.dmct (480x272, proporcao preservada)."""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from extract_dmc1_ps2 import (ci_path, write_png_rgba, unswizzle_ps2_clut256,
                              swizzle_psp_16x8, save_dmct_clut8)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def parse_tim2_all(d: bytes):
    pos, out = 0, []
    while True:
        pos = d.find(b"TIM2", pos)
        if pos < 0:
            break
        nimg = struct.unpack_from("<H", d, pos + 6)[0]
        p = pos + 16 if (d[pos + 5] == 0 and False) else pos + 16
        # cabecalho de 16 bytes (formato 0) ou 128 (alinhado) -> usa 16 padrao
        total, clut_sz, img_sz, hdr_sz, clut_c, fmt, mips, clut_t, img_t, w, h = struct.unpack_from("<IIIHHBBBBHH", d, p)
        if w == 0 or h == 0 or w > 1024 or h > 1024 or img_t not in (3, 4, 5):
            pos += 4
            continue
        pix = p + hdr_sz
        out.append(dict(off=pos, img_t=img_t, w=w, h=h, pix=pix, img_sz=img_sz, clut_sz=clut_sz, clut_t=clut_t, d=d))
        pos = p + total
    return out


def decode(t):
    d, w, h = t["d"], t["w"], t["h"]
    if t["img_t"] == 3:
        return bytes(d[t["pix"]:t["pix"] + w * h * 4])
    cb = t["pix"] + t["img_sz"]
    if t["img_t"] == 5:
        idx = d[t["pix"]:t["pix"] + w * h]
        clut = unswizzle_ps2_clut256(bytes(d[cb:cb + 1024]))
    else:
        raw = d[t["pix"]:t["pix"] + w * h // 2]
        idx = bytearray(w * h)
        for i, b in enumerate(raw):
            idx[i * 2] = b & 15
            idx[i * 2 + 1] = b >> 4
        c16 = bytes(d[cb:cb + 64])
        clut = bytearray(256 * 4)
        for i in range(16):
            r, g, b, a = c16[i * 4:i * 4 + 4]
            clut[i * 4:i * 4 + 4] = bytes((r, g, b, min(255, a * 2)))
    out = bytearray(w * h * 4)
    for k, p in enumerate(idx):
        out[k * 4:k * 4 + 4] = clut[p * 4:p * 4 + 4]
    return bytes(out)


# Missao N (1..23) -> indice do TIM2 em STATUS_U/MI_IMG_U.ITM (conferido visualmente no contact sheet)
MISSION_TIM_INDEX = [16, 17, 18, 19, 20, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39]


def indices_and_clut(t):
    d, w, h = t["d"], t["w"], t["h"]
    cb = t["pix"] + t["img_sz"]
    idx = bytes(d[t["pix"]:t["pix"] + w * h])
    clut = unswizzle_ps2_clut256(bytes(d[cb:cb + 1024]))
    return idx, clut


def main():
    dmc_data = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "iso_raw/DATA")
    out_dir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "assets/ui")
    prev = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, "extracted_preview/mission_screens")
    src = ci_path(dmc_data, "STATUS_U/MI_IMG_U.ITM")
    d = open(src, "rb").read()
    tims = parse_tim2_all(d)
    os.makedirs(prev, exist_ok=True)
    os.makedirs(out_dir, exist_ok=True)
    print(f"{src}: {len(tims)} TIM2")
    for i, t in enumerate(tims):
        rgba = decode(t)
        write_png_rgba(os.path.join(prev, f"MI_IMG_U_{i:03d}.png"), t["w"], t["h"], rgba)
        print(f"  [{i:03d}] off=0x{t['off']:x} {t['w']}x{t['h']} img_t={t['img_t']}")
    # DMCT T8 512x512 (512x448 original no topo, SEM esticar; UV limitada a 448 linhas)
    for m, ti in enumerate(MISSION_TIM_INDEX, start=1):
        t = tims[ti]
        assert t["img_t"] == 5 and t["w"] == 512 and t["h"] == 448, f"TIM2 {ti} inesperado"
        idx, clut = indices_and_clut(t)
        idx = idx + idx[-512:] * 64  # pad 448 -> 512 repetindo a ultima linha (evita sangramento bilinear)
        save_dmct_clut8(os.path.join(out_dir, f"mission_{m:02d}.dmct"), 512, 512, idx, clut)
        print(f"  Mission {m:02d} <- TIM2[{ti}] -> assets/ui/mission_{m:02d}.dmct")


if __name__ == "__main__":
    main()
