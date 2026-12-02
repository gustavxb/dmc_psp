#!/usr/bin/env python3
"""
Empacotador UMD ISO-9660 (+ compressor CSO v1) 100% em Python puro para Devil May Cry 1 PSP.

Gera uma imagem pronta para copiar diretamente em:
  ms0:/ISO/DMC1_PSP.iso   (ou ms0:/ISO/DMC1_PSP.cso)
Compativel com PSP-2000/3000 (ARK-4 / PRO-C, 64 MB RAM via MEMSIZE=1) e PPSSPP.

Uso:
  python3 tools/build_iso.py
  python3 tools/build_iso.py --cso
  python3 tools/build_iso.py --prx build/dmc_psp.prx --assets assets --out dist/DMC1_PSP.iso --cso
"""

import argparse
import datetime
import os
import struct
import sys
import zlib

SECTOR_SIZE = 2048


def both16(v: int) -> bytes:
    return struct.pack("<H", v) + struct.pack(">H", v)


def both32(v: int) -> bytes:
    return struct.pack("<I", v) + struct.pack(">I", v)


def build_param_sfo(
    title: str = "Devil May Cry PSP",
    disc_id: str = "ULUS99901",
    disc_version: str = "0.20",
    psp_ver: str = "6.60",
) -> bytes:
    """Gera PARAM.SFO oficial de UMD Game (CATEGORY=UG, MEMSIZE=1 para 64 MB RAM)."""
    # (key, fmt, max_len_or_4, value)
    # fmt: 0x0204 = UTF-8 null-terminated, 0x0404 = uint32 LE
    entries = [
        ("BOOTABLE",       0x0404, 4,   1),
        ("CATEGORY",       0x0204, 4,   "UG"),
        ("DISC_ID",        0x0204, 16,  disc_id),
        ("DISC_NUMBER",    0x0404, 4,   1),
        ("DISC_TOTAL",     0x0404, 4,   1),
        ("DISC_VERSION",   0x0204, 8,   disc_version),
        ("MEMSIZE",        0x0404, 4,   1),
        ("PARENTAL_LEVEL", 0x0404, 4,   1),
        ("PSP_SYSTEM_VER", 0x0204, 8,   psp_ver),
        ("REGION",         0x0404, 4,   32768),
        ("TITLE",          0x0204, 128, title),
    ]
    entries.sort(key=lambda e: e[0])

    key_table = bytearray()
    data_table = bytearray()
    index_table = bytearray()

    for key, fmt, max_len, val in entries:
        key_off = len(key_table)
        key_table += key.encode("ascii") + b"\x00"

        data_off = len(data_table)
        if fmt == 0x0404:
            raw = struct.pack("<I", int(val))
            data_len = 4
            padded = raw
        else:
            raw = val.encode("utf-8") + b"\x00"
            if len(raw) > max_len:
                raw = raw[: max_len - 1] + b"\x00"
            data_len = len(raw)
            padded = raw + b"\x00" * (max_len - len(raw))
        data_table += padded

        index_table += struct.pack("<HHIII", key_off, fmt, data_len, max_len, data_off)

    # Alinha key_table em 4 bytes
    while len(key_table) % 4 != 0:
        key_table += b"\x00"

    header_size = 20
    key_table_start = header_size + len(index_table)
    data_table_start = key_table_start + len(key_table)

    header = struct.pack(
        "<4sIIII",
        b"\x00PSF",
        0x00000101,
        key_table_start,
        data_table_start,
        len(entries),
    )
    return bytes(header + index_table + key_table + data_table)


def build_umd_data_bin(disc_id: str = "ULUS-99901") -> bytes:
    text = f"{disc_id}|0000000000000001|0001|G".encode("ascii")
    return text.ljust(96, b"\x00")


class IsoNode:
    def __init__(self, name: str, is_dir: bool, data: bytes | None = None, src_path: str | None = None):
        self.name = name
        self.is_dir = is_dir
        self.data = data          # conteudo em memoria (PARAM.SFO, UMD_DATA.BIN)
        self.src_path = src_path  # arquivo em disco (streaming sem carregar tudo na RAM)
        self.children: dict[str, IsoNode] = {}
        self.parent: IsoNode | None = None
        self.lba = 0
        self.size = 0
        self.dir_index = 0

    def add_dir(self, name: str) -> "IsoNode":
        if name not in self.children:
            node = IsoNode(name, True)
            node.parent = self
            self.children[name] = node
        return self.children[name]

    def add_file(self, name: str, data: bytes | None = None, src_path: str | None = None) -> "IsoNode":
        node = IsoNode(name, False, data=data, src_path=src_path)
        node.parent = self
        node.size = len(data) if data is not None else os.path.getsize(src_path)
        self.children[name] = node
        return node


def _iso_date_7(dt: datetime.datetime) -> bytes:
    return struct.pack(
        "<BBBBBBb",
        max(0, dt.year - 1900),
        dt.month,
        dt.day,
        dt.hour,
        dt.minute,
        dt.second,
        0,
    )


def _iso_date_17(dt: datetime.datetime) -> bytes:
    s = f"{dt.year:04d}{dt.month:02d}{dt.day:02d}{dt.hour:02d}{dt.minute:02d}{dt.second:02d}00"
    return s.encode("ascii") + b"\x00"


def _make_dir_record(ident: bytes, lba: int, size: int, is_dir: bool, dt7: bytes) -> bytes:
    flags = 0x02 if is_dir else 0x00
    rec_len = 33 + len(ident)
    pad = 1 if (rec_len % 2) != 0 else 0
    rec_len += pad
    rec = (
        struct.pack("<BB", rec_len, 0)
        + both32(lba)
        + both32(size)
        + dt7
        + struct.pack("<BBB", flags, 0, 0)
        + both16(1)
        + struct.pack("<B", len(ident))
        + ident
        + (b"\x00" * pad)
    )
    assert len(rec) == rec_len
    return rec


def _build_dir_extent(node: IsoNode, dt7: bytes) -> bytes:
    parent = node.parent if node.parent is not None else node
    entries: list[bytes] = [
        _make_dir_record(b"\x00", node.lba, node.size, True, dt7),
        _make_dir_record(b"\x01", parent.lba, parent.size, True, dt7),
    ]
    # Ordena filhos lexicograficamente pelo identificador ISO
    sorted_children = sorted(
        node.children.values(),
        key=lambda c: (c.name if c.is_dir else (c.name + ";1")).encode("ascii"),
    )
    for ch in sorted_children:
        ident = (ch.name if ch.is_dir else (ch.name + ";1")).encode("ascii")
        entries.append(_make_dir_record(ident, ch.lba, ch.size, ch.is_dir, dt7))

    out = bytearray()
    for rec in entries:
        rem = SECTOR_SIZE - (len(out) % SECTOR_SIZE)
        if len(rec) > rem:
            out += b"\x00" * rem
        out += rec
    rem = len(out) % SECTOR_SIZE
    if rem != 0:
        out += b"\x00" * (SECTOR_SIZE - rem)
    if not out:
        out = bytearray(SECTOR_SIZE)
    return bytes(out)


def _build_path_table(dirs_bfs: list[IsoNode], big_endian: bool) -> bytes:
    endian = ">" if big_endian else "<"
    out = bytearray()
    for d in dirs_bfs:
        ident = b"\x00" if d.parent is None else d.name.encode("ascii")
        parent_idx = 1 if d.parent is None else d.parent.dir_index
        out += struct.pack(f"{endian}BBIH", len(ident), 0, d.lba, parent_idx)
        out += ident
        if len(ident) % 2 != 0:
            out += b"\x00"
    return bytes(out)


def write_iso9660(root: IsoNode, out_iso: str, volume_id: str = "DMC1_PSP") -> int:
    now = datetime.datetime.now(datetime.timezone.utc)
    dt7 = _iso_date_7(now)
    dt17 = _iso_date_17(now)

    # 1) BFS de diretorios (ordem exigida pela Path Table ISO-9660)
    dirs_bfs: list[IsoNode] = []
    queue: list[IsoNode] = [root]
    while queue:
        cur = queue.pop(0)
        cur.dir_index = len(dirs_bfs) + 1
        dirs_bfs.append(cur)
        for ch in sorted(cur.children.values(), key=lambda c: c.name.encode("ascii")):
            if ch.is_dir:
                queue.append(ch)

    # 2) Calcula tamanho de cada extent de diretorio
    for d in dirs_bfs:
        d.size = len(_build_dir_extent(d, dt7))

    # 3) Coleta arquivos na ordem de diretorios
    files: list[IsoNode] = []
    for d in dirs_bfs:
        for ch in sorted(d.children.values(), key=lambda c: c.name.encode("ascii")):
            if not ch.is_dir:
                files.append(ch)

    # 4) Layout de setores:
    #    0..15 : area de sistema (zeros)
    #    16    : Primary Volume Descriptor (PVD)
    #    17    : Volume Descriptor Set Terminator
    #    18..  : Path Table L, Path Table M, Directory Extents, File Data
    pt_l_dummy = _build_path_table(dirs_bfs, big_endian=False)
    pt_size = len(pt_l_dummy)
    pt_sectors = (pt_size + SECTOR_SIZE - 1) // SECTOR_SIZE

    cur_lba = 18
    pt_l_lba = cur_lba
    cur_lba += pt_sectors
    pt_m_lba = cur_lba
    cur_lba += pt_sectors

    for d in dirs_bfs:
        d.lba = cur_lba
        cur_lba += (d.size + SECTOR_SIZE - 1) // SECTOR_SIZE

    for fnode in files:
        fnode.lba = cur_lba
        cur_lba += (fnode.size + SECTOR_SIZE - 1) // SECTOR_SIZE

    total_sectors = cur_lba

    # Reconstroi Path Tables e Directory Extents com LBAs definitivos
    pt_l = _build_path_table(dirs_bfs, big_endian=False)
    pt_m = _build_path_table(dirs_bfs, big_endian=True)
    dir_extents = [_build_dir_extent(d, dt7) for d in dirs_bfs]

    # Primary Volume Descriptor (LBA 16)
    pvd = bytearray(SECTOR_SIZE)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[8:40] = b"PSP GAME".ljust(32, b" ")
    pvd[40:72] = volume_id.encode("ascii")[:32].ljust(32, b" ")
    pvd[80:88] = both32(total_sectors)
    pvd[120:124] = both16(1)
    pvd[124:128] = both16(1)
    pvd[128:132] = both16(SECTOR_SIZE)
    pvd[132:140] = both32(pt_size)
    pvd[140:144] = struct.pack("<I", pt_l_lba)
    pvd[148:152] = struct.pack(">I", pt_m_lba)
    root_rec = _make_dir_record(b"\x00", root.lba, root.size, True, dt7)
    pvd[156 : 156 + len(root_rec)] = root_rec
    pvd[190:318] = volume_id.encode("ascii")[:128].ljust(128, b" ")
    pvd[318:446] = b"DMC1 PSP ENGINE".ljust(128, b" ")
    pvd[446:574] = b"DMC1 PSP BUILDER".ljust(128, b" ")
    pvd[574:702] = b"DMC1_PSP".ljust(128, b" ")
    pvd[813:830] = dt17
    pvd[830:847] = dt17
    pvd[847:864] = b"0000000000000000\x00"
    pvd[864:881] = b"0000000000000000\x00"
    pvd[881] = 1

    # Terminator (LBA 17)
    term = bytearray(SECTOR_SIZE)
    term[0] = 255
    term[1:6] = b"CD001"
    term[6] = 1

    os.makedirs(os.path.dirname(os.path.abspath(out_iso)), exist_ok=True)
    with open(out_iso, "wb") as f:
        # 0..15
        f.write(b"\x00" * (16 * SECTOR_SIZE))
        # 16, 17
        f.write(pvd)
        f.write(term)
        # Path tables
        f.write(pt_l + b"\x00" * (pt_sectors * SECTOR_SIZE - len(pt_l)))
        f.write(pt_m + b"\x00" * (pt_sectors * SECTOR_SIZE - len(pt_m)))
        # Directories
        for ext in dir_extents:
            f.write(ext)
        # Files
        for fnode in files:
            if fnode.data is not None:
                f.write(fnode.data)
                written = len(fnode.data)
            else:
                written = 0
                with open(fnode.src_path, "rb") as sf:
                    while True:
                        chunk = sf.read(1024 * 1024)
                        if not chunk:
                            break
                        f.write(chunk)
                        written += len(chunk)
            rem = written % SECTOR_SIZE
            if rem != 0:
                f.write(b"\x00" * (SECTOR_SIZE - rem))

    return total_sectors * SECTOR_SIZE


def compress_iso_to_cso(iso_path: str, cso_path: str, level: int = 6) -> tuple[int, int]:
    """Comprime ISO PSP para CSO v1 (CISO, blocos 2048 B raw deflate, compativel com ARK-4 e PPSSPP)."""
    total_bytes = os.path.getsize(iso_path)
    num_blocks = (total_bytes + SECTOR_SIZE - 1) // SECTOR_SIZE
    index = [0] * (num_blocks + 1)

    os.makedirs(os.path.dirname(os.path.abspath(cso_path)), exist_ok=True)
    header_size = 24
    index_bytes = (num_blocks + 1) * 4

    with open(iso_path, "rb") as fin, open(cso_path, "wb") as fout:
        fout.write(b"\x00" * (header_size + index_bytes))
        cur_pos = header_size + index_bytes

        for b in range(num_blocks):
            raw = fin.read(SECTOR_SIZE)
            if len(raw) < SECTOR_SIZE:
                raw += b"\x00" * (SECTOR_SIZE - len(raw))

            co = zlib.compressobj(level, zlib.DEFLATED, -15)
            comp = co.compress(raw) + co.flush()
            if len(comp) < SECTOR_SIZE:
                index[b] = cur_pos
                fout.write(comp)
                cur_pos += len(comp)
            else:
                index[b] = cur_pos | 0x80000000
                fout.write(raw)
                cur_pos += SECTOR_SIZE

        index[num_blocks] = cur_pos

        fout.seek(0)
        fout.write(
            struct.pack(
                "<4sIQIBBH",
                b"CISO",
                header_size,
                total_bytes,
                SECTOR_SIZE,
                1,  # version 1
                0,  # align 0
                0,
            )
        )
        fout.write(struct.pack(f"<{num_blocks + 1}I", *index))

    return total_bytes, os.path.getsize(cso_path)


def add_assets_tree(parent_node: IsoNode, assets_dir: str) -> int:
    count = 0
    for entry in sorted(os.listdir(assets_dir)):
        if entry in (".gitkeep", "xmb", "README_ASSETS.md"):
            continue
        full = os.path.join(assets_dir, entry)
        if os.path.isdir(full):
            sub = parent_node.add_dir(entry)
            count += add_assets_tree(sub, full)
        elif os.path.isfile(full):
            parent_node.add_file(entry, src_path=full)
            count += 1
    return count


def main() -> int:
    root_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = argparse.ArgumentParser(description="Gera imagem PSP UMD .ISO (e opcionalmente .CSO) de Devil May Cry 1 PSP.")
    p.add_argument("--prx", default=os.path.join(root_dir, "build", "dmc_psp.prx"), help="Caminho do dmc_psp.prx")
    p.add_argument("--assets", default=os.path.join(root_dir, "assets"), help="Pasta assets/ extraida da ISO do PS2")
    p.add_argument("--xmb", default=os.path.join(root_dir, "assets", "xmb"), help="Pasta com ICON0.PNG, PIC1.PNG, SND0.AT3")
    p.add_argument("--out", default=os.path.join(root_dir, "dist", "DMC1_PSP.iso"), help="Arquivo .iso de saida")
    p.add_argument("--cso", action="store_true", help="Tambem gera versao comprimida .cso ao lado da .iso")
    p.add_argument("--cso-level", type=int, default=6, help="Nivel de compressao zlib CSO (1..9, padrao 6)")
    p.add_argument("--version", default="0.20", help="DISC_VERSION no PARAM.SFO (padrao: 0.20)")
    args = p.parse_args()

    if not os.path.isfile(args.prx):
        raise SystemExit(f"Erro: PRX nao encontrado em '{args.prx}'. Compile antes com psp-cmake + make.")
    if not os.path.isdir(args.assets):
        raise SystemExit(f"Erro: pasta assets nao encontrada em '{args.assets}'.")

    iso_root = IsoNode("", True)
    iso_root.add_file("UMD_DATA.BIN", data=build_umd_data_bin("ULUS-99901"))

    psp_game = iso_root.add_dir("PSP_GAME")
    psp_game.add_file(
        "PARAM.SFO",
        data=build_param_sfo(title="Devil May Cry PSP", disc_id="ULUS99901", disc_version=args.version),
    )

    for xmb_file in ("ICON0.PNG", "PIC1.PNG", "SND0.AT3"):
        xp = os.path.join(args.xmb, xmb_file)
        if os.path.isfile(xp):
            psp_game.add_file(xmb_file, src_path=xp)

    sysdir = psp_game.add_dir("SYSDIR")
    sysdir.add_file("BOOT.BIN", src_path=args.prx)
    sysdir.add_file("EBOOT.BIN", src_path=args.prx)

    usrdir = psp_game.add_dir("USRDIR")
    assets_node = usrdir.add_dir("assets")
    n_assets = add_assets_tree(assets_node, args.assets)

    iso_bytes = write_iso9660(iso_root, args.out, volume_id="DMC1_PSP")
    print(f"[ISO] Gerada {args.out} ({iso_bytes / (1024 * 1024):.2f} MB, {n_assets} arquivos de assets)")

    if args.cso:
        cso_out = os.path.splitext(args.out)[0] + ".cso"
        raw_sz, comp_sz = compress_iso_to_cso(args.out, cso_out, level=args.cso_level)
        ratio = (1.0 - comp_sz / float(raw_sz)) * 100.0 if raw_sz > 0 else 0.0
        print(f"[CSO] Gerada {cso_out} ({comp_sz / (1024 * 1024):.2f} MB, reducao de {ratio:.1f}%)")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
