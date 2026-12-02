#!/usr/bin/env python3
"""
Gera artes oficiais XMB do PSP (assets/xmb/ICON0.PNG 144x80 e PIC1.PNG 480x272)
e monta o pacote standalone pronto para o Memory Stick em dist/DMC1_PSP/.

- Respeita arquivos customizados em assets/xmb/ (so sobrescreve com --force).
- Se nenhuma imagem de entrada for informada, usa automaticamente as artes reais
  extraidas da ISO do DMC1 (extracted_preview/hud/title_bg.png ou iso_raw/DATA/ETC/TLE_U.TM2).
"""

import argparse
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
XMB_DIR = os.path.join(ROOT, "assets", "xmb")
ICON_PATH = os.path.join(XMB_DIR, "ICON0.PNG")
PIC1_PATH = os.path.join(XMB_DIR, "PIC1.PNG")
DIST_DIR = os.path.join(ROOT, "dist", "DMC1_PSP")


def find_ffmpeg() -> str:
    for cand in (shutil.which("ffmpeg"), "/home/gustavo_bispo/.local/bin/ffmpeg"):
        if cand and os.path.exists(cand):
            return cand
    raise SystemExit("Erro: ffmpeg nao encontrado no PATH.")


def default_iso_source() -> str:
    cand = os.path.join(ROOT, "extracted_preview", "hud", "title_bg.png")
    if os.path.exists(cand):
        return cand
    raise SystemExit(
        "Erro: nenhuma fonte de imagem encontrada. Rode tools/extract_dmc1_ps2.py ou passe --icon-src / --pic1-src."
    )


def render_xmb_png(ffmpeg_bin: str, src: str, dst: str, w: int, h: int, cover: bool):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if cover:
        vf = (
            f"scale={w}:{h}:force_original_aspect_ratio=increase:flags=lanczos,"
            f"crop={w}:{h},format=rgba"
        )
    else:
        vf = (
            f"scale={w}:{h}:force_original_aspect_ratio=decrease:flags=lanczos,"
            f"pad={w}:{h}:(ow-iw)/2:(oh-ih)/2:black,format=rgba"
        )
    subprocess.run(
        [ffmpeg_bin, "-y", "-v", "error", "-i", src, "-vf", vf, "-frames:v", "1", dst],
        check=True,
    )
    print(f"[XMB]   {os.path.basename(src)} -> {os.path.relpath(dst, ROOT)} ({w}x{h} PNG RGBA, {os.path.getsize(dst)//1024} KB)")


def ensure_xmb_assets(icon_src: str = "", pic1_src: str = "", force: bool = False):
    ffmpeg_bin = find_ffmpeg()
    os.makedirs(XMB_DIR, exist_ok=True)

    if force or not os.path.exists(ICON_PATH):
        src = icon_src or default_iso_source()
        render_xmb_png(ffmpeg_bin, src, ICON_PATH, 144, 80, cover=True)
    else:
        print(f"[XMB]   Mantendo customizado existente: {os.path.relpath(ICON_PATH, ROOT)}")

    if force or not os.path.exists(PIC1_PATH):
        src = pic1_src or default_iso_source()
        render_xmb_png(ffmpeg_bin, src, PIC1_PATH, 480, 272, cover=False)
    else:
        print(f"[XMB]   Mantendo customizado existente: {os.path.relpath(PIC1_PATH, ROOT)}")


def build_standalone_dist():
    eboot_src = os.path.join(ROOT, "build", "EBOOT.PBP")
    assets_src = os.path.join(ROOT, "assets")
    if not os.path.exists(eboot_src):
        raise SystemExit(f"Erro: {eboot_src} nao encontrado. Compile o projeto em build/ primeiro.")

    if os.path.exists(DIST_DIR):
        shutil.rmtree(DIST_DIR)
    os.makedirs(DIST_DIR, exist_ok=True)
    shutil.copy2(eboot_src, os.path.join(DIST_DIR, "EBOOT.PBP"))

    dst_assets = os.path.join(DIST_DIR, "assets")
    skip_dirs = {"xmb", "weapons", "animations"}
    copied_files = 0
    total_bytes = os.path.getsize(os.path.join(DIST_DIR, "EBOOT.PBP"))

    for cur_root, dirs, files in os.walk(assets_src):
        rel_root = os.path.relpath(cur_root, assets_src)
        # Ignora diretorios nao usados em runtime (xmb ja esta embutido no EBOOT.PBP)
        dirs[:] = [d for d in dirs if not (rel_root == "." and d in skip_dirs)]
        for fn in sorted(files):
            if fn.startswith(".") or fn in ("README_ASSETS.md", ".gitkeep"):
                continue
            # Em assets/bgm/, se existir .wav (pre-carregado em RAM), omite .ogg duplicado para enxugar o Memory Stick
            if rel_root == "bgm" and fn.lower().endswith(".ogg"):
                wav_peer = os.path.join(cur_root, os.path.splitext(fn)[0] + ".wav")
                if os.path.exists(wav_peer):
                    continue
            src_f = os.path.join(cur_root, fn)
            dst_dir = dst_assets if rel_root == "." else os.path.join(dst_assets, rel_root)
            os.makedirs(dst_dir, exist_ok=True)
            dst_f = os.path.join(dst_dir, fn)
            shutil.copy2(src_f, dst_f)
            total_bytes += os.path.getsize(dst_f)
            copied_files += 1

    mb = total_bytes / (1024.0 * 1024.0)
    print(f"[DIST]  {DIST_DIR} montado com sucesso: EBOOT.PBP + {copied_files} assets ({mb:.2f} MB)")


def main() -> int:
    p = argparse.ArgumentParser(description="Prepara artes XMB (ICON0/PIC1) e pacote standalone dist/DMC1_PSP/")
    p.add_argument("--icon-src", default="", help="Imagem fonte para ICON0.PNG (144x80)")
    p.add_argument("--pic1-src", default="", help="Imagem fonte para PIC1.PNG (480x272)")
    p.add_argument("--force", action="store_true", help="Sobrescreve ICON0.PNG / PIC1.PNG mesmo se ja existirem")
    p.add_argument("--dist", action="store_true", help="Monta dist/DMC1_PSP/ pronto para copiar para ms0:/PSP/GAME/")
    args = p.parse_args()

    ensure_xmb_assets(args.icon_src, args.pic1_src, args.force)
    if args.dist:
        build_standalone_dist()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
