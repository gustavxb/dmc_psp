#!/usr/bin/env python3
"""
Extrator ISO9660 direto da ISO original de PS2 do Devil May Cry 1 (SLUS-20216).
Lista todos os arquivos do disco e extrai os containers originais da Capcom para iso_raw/.

Uso:
  python3 tools/extract_iso.py
  python3 tools/extract_iso.py --iso /mnt/c/dmc1/dmc1.iso --out iso_raw
"""

import argparse
import os
import struct
import sys

DEFAULT_ISO_CANDIDATES = (
    "/mnt/c/dmc1/dmc1.iso",
    "/mnt/c/Users/Gustavo Bispo/Downloads/Devil May Cry (USA)/Devil May Cry (USA).iso",
)


def read_iso_directory(f, lba: int, length: int):
    f.seek(lba * 2048)
    data = f.read(length)
    pos = 0
    entries = []
    while pos < len(data):
        rec_len = data[pos]
        if rec_len == 0:
            nxt = ((pos // 2048) + 1) * 2048
            if nxt >= len(data):
                break
            pos = nxt
            continue
        ext_lba = struct.unpack_from("<I", data, pos + 2)[0]
        ext_len = struct.unpack_from("<I", data, pos + 10)[0]
        flags = data[pos + 25]
        name_len = data[pos + 32]
        raw_name = data[pos + 33 : pos + 33 + name_len]
        if not (name_len == 1 and raw_name[0] in (0, 1)):
            name = raw_name.decode("ascii", errors="ignore").split(";")[0]
            entries.append((name, bool(flags & 2), ext_lba, ext_len))
        pos += rec_len
    return entries


def walk_iso(f, lba: int, length: int, prefix: str = ""):
    items = []
    for name, is_dir, elba, elen in read_iso_directory(f, lba, length):
        rel = prefix + name
        if is_dir:
            items.extend(walk_iso(f, elba, elen, rel + "/"))
        else:
            items.append((rel, elba, elen))
    return items


def extract_iso(iso_path: str, out_dir: str, include_movies: bool = False, include_ads: bool = True):
    if not os.path.exists(iso_path):
        raise FileNotFoundError(f"ISO nao encontrada em: {iso_path}")

    with open(iso_path, "rb") as f:
        f.seek(16 * 2048)
        pvd = f.read(2048)
        if pvd[0:7] != b"\x01CD001\x01":
            raise RuntimeError(f"PVD ISO9660 invalido em {iso_path}: header={pvd[:16].hex()}")
        vol_id = pvd[40:72].decode("ascii", errors="ignore").strip()
        root_lba = struct.unpack_from("<I", pvd, 158)[0]
        root_len = struct.unpack_from("<I", pvd, 166)[0]

        files = walk_iso(f, root_lba, root_len)
        print(f"=== ISO: {iso_path} (Volume={vol_id}, {len(files)} arquivos) ===")
        for rel, lba, sz in files:
            print(f"  LBA={lba:7d}  SIZE={sz:10d}  {rel}")

        os.makedirs(out_dir, exist_ok=True)
        extracted = 0
        total_bytes = 0
        chunk_sz = 4 * 1024 * 1024

        for rel, lba, sz in files:
            upper = rel.upper()
            if not include_movies and upper.startswith("DATA/MOVIE/"):
                continue
            if not include_ads and upper.startswith("DATA/ADS/"):
                continue

            dst_path = os.path.join(out_dir, rel)
            os.makedirs(os.path.dirname(dst_path), exist_ok=True)
            if os.path.exists(dst_path) and os.path.getsize(dst_path) == sz:
                extracted += 1
                total_bytes += sz
                continue

            f.seek(lba * 2048)
            rem = sz
            with open(dst_path, "wb") as out_f:
                while rem > 0:
                    buf = f.read(min(chunk_sz, rem))
                    if not buf:
                        break
                    out_f.write(buf)
                    rem -= len(buf)
            extracted += 1
            total_bytes += sz

        print(f"=== Extraidos {extracted} containers reais ({total_bytes / (1024*1024):.1f} MB) em {out_dir} ===")


def resolve_iso_path(cli_iso: str) -> str:
    if cli_iso:
        return cli_iso
    for cand in DEFAULT_ISO_CANDIDATES:
        if os.path.exists(cand):
            return cand
    return DEFAULT_ISO_CANDIDATES[0]


def main() -> int:
    ap = argparse.ArgumentParser(description="Extrai ISO original de PS2 do DMC1 para iso_raw/")
    ap.add_argument("--iso", default="", help="Caminho da ISO do DMC1 (ex: /mnt/c/dmc1/dmc1.iso)")
    ap.add_argument("--out", default="/home/gustavo_bispo/projetos/dmc_psp/iso_raw", help="Diretorio de destino")
    ap.add_argument("--include-movies", action="store_true", help="Extrai tambem videos DATA/MOVIE/*.PSS")
    ap.add_argument("--skip-ads", action="store_true", help="Nao extrai streams pesados DATA/ADS/*.XAG")
    args = ap.parse_args()

    iso_path = resolve_iso_path(args.iso)
    extract_iso(iso_path, args.out, include_movies=args.include_movies, include_ads=not args.skip_ads)
    return 0


if __name__ == "__main__":
    sys.exit(main())
