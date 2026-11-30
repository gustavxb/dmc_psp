#!/usr/bin/env python3
"""
Conversor standalone (Python 3 puro, sem Blender/dependencias externas) de
OBJ (.obj/.mtl) e glTF 2.0 (.gltf/.glb) extraidos via Noesis/Blender da ISO do DMC1
para o formato binario leve do PSP-3001 (.dmcm v3 alinhado em 16 bytes + .dmct).

Caracteristicas principais:
- Cabecalho DMCM v3 (80 bytes) + descritores de submesh (48 bytes cada), garantindo
  offset inicial dos vertices alinhado em 16 bytes.
- Dois layouts de vertice suportados pelo loader em src/assets/model.cpp:
  1) compact16 (16 bytes/vertice - padrao): UV 16-bit + ABGR4444 + Normal 8-bit + XYZ 16-bit
     (reduz o consumo de RAM e banda do GE em 2.25x comparado a floats de 36 bytes!).
  2) float36 (36 bytes/vertice): UV float + ABGR8888 + Normal float + XYZ float.
- Converte automaticamente texturas PNG referenciadas (.mtl ou glTF images/data-URI/glb)
  usando tools/psp_tex_convert.py (potencia de 2, paleta 4/8-bit e swizzle 16x8).

Uso:
  python3 tools/psp_model_convert.py dante_pl00.glb -o assets/dante/dante.dmcm --tex-format clut8
  python3 tools/psp_model_convert.py r100_hall.obj -o assets/rooms/r000_hall/room.dmcm --tex-format clut4 --unlit
"""

import argparse
import base64
import json
import math
import os
import struct
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

import psp_tex_convert as texconv

VERTEX_FORMAT_FLOAT36 = 0
VERTEX_FORMAT_COMPACT16 = 1

SUBMESH_HAS_TEXTURE = 1 << 0
SUBMESH_ALPHA_CUTOUT = 1 << 1
SUBMESH_DOUBLE_SIDED = 1 << 2
SUBMESH_UNLIT = 1 << 3


def pack_abgr8888(r: int, g: int, b: int, a: int = 255) -> int:
    return ((a & 0xFF) << 24) | ((b & 0xFF) << 16) | ((g & 0xFF) << 8) | (r & 0xFF)


def pack_abgr4444(r: int, g: int, b: int, a: int = 255) -> int:
    return ((a >> 4) << 12) | ((b >> 4) << 8) | ((g >> 4) << 4) | (r >> 4)


def _norm3(v: tuple[float, float, float]) -> tuple[float, float, float]:
    l = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    if l < 1e-6:
        return (0.0, 1.0, 0.0)
    inv = 1.0 / l
    return (v[0] * inv, v[1] * inv, v[2] * inv)


def _sub3(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _cross3(a, b):
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def _convert_coord(v: tuple[float, float, float], mode: str, scale: float = 1.0) -> tuple[float, float, float]:
    x, y, z = v
    if mode == "zup-to-yup":
        x, y, z = x, z, -y
    return (x * scale, y * scale, z * scale)


# ---------------------------------------------------------------------------
# Parser OBJ + MTL
# ---------------------------------------------------------------------------
def _parse_mtl(mtl_path: str) -> dict[str, dict]:
    mats: dict[str, dict] = {}
    if not os.path.exists(mtl_path):
        return mats
    mtl_dir = os.path.dirname(os.path.abspath(mtl_path))
    cur = None
    with open(mtl_path, "r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split(None, 1)
            cmd = parts[0]
            rest = parts[1].strip() if len(parts) > 1 else ""
            if cmd == "newmtl":
                cur = rest
                mats[cur] = {"tex_path": "", "color": (255, 255, 255, 255), "alpha_cutout": False}
            elif cur is not None:
                if cmd == "map_Kd":
                    # Pega ultimo token caso haja opcoes de escala/offset antes do nome do arquivo
                    tex_rel = rest.split()[-1].replace("\\", "/")
                    mats[cur]["tex_path"] = os.path.normpath(os.path.join(mtl_dir, tex_rel))
                elif cmd == "Kd":
                    vals = [float(x) for x in rest.split()[:3]]
                    if len(vals) == 3:
                        _, _, _, ca = mats[cur]["color"]
                        mats[cur]["color"] = (
                            max(0, min(255, int(vals[0] * 255.0 + 0.5))),
                            max(0, min(255, int(vals[1] * 255.0 + 0.5))),
                            max(0, min(255, int(vals[2] * 255.0 + 0.5))),
                            ca,
                        )
                elif cmd == "d":
                    alpha = float(rest.split()[0])
                    if alpha < 0.99:
                        mats[cur]["alpha_cutout"] = True
    return mats


def load_obj_triangles(obj_path: str, scale: float, coord_mode: str, flip_v: bool):
    """Retorna lista de submeshes brutos: [{'mat_key', 'tex_source', 'flags', 'tris': [(v0,v1,v2), ...]}]."""
    obj_dir = os.path.dirname(os.path.abspath(obj_path))
    positions: list[tuple[float, float, float]] = []
    texcoords: list[tuple[float, float]] = []
    normals: list[tuple[float, float, float]] = []
    materials: dict[str, dict] = {}

    buckets: dict[str, dict] = {}
    cur_mat = "__default__"

    def get_bucket(mat_name: str) -> dict:
        if mat_name not in buckets:
            minfo = materials.get(mat_name, {})
            buckets[mat_name] = {
                "mat_key": mat_name,
                "tex_path": minfo.get("tex_path", ""),
                "tex_bytes": None,
                "alpha_cutout": minfo.get("alpha_cutout", False),
                "double_sided": False,
                "tris": [],
            }
        return buckets[mat_name]

    def resolve_idx(idx_str: str, length: int) -> int:
        v = int(idx_str)
        return (v - 1) if v > 0 else (length + v)

    with open(obj_path, "r", encoding="utf-8", errors="ignore") as f:
        for raw_line in f:
            line = raw_line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            cmd = parts[0]
            if cmd == "v" and len(parts) >= 4:
                pos = (float(parts[1]), float(parts[2]), float(parts[3]))
                positions.append(_convert_coord(pos, coord_mode, scale))
            elif cmd == "vt" and len(parts) >= 3:
                u = float(parts[1])
                v = 1.0 - float(parts[2]) if flip_v else float(parts[2])
                texcoords.append((u, v))
            elif cmd == "vn" and len(parts) >= 4:
                n = (float(parts[1]), float(parts[2]), float(parts[3]))
                normals.append(_norm3(_convert_coord(n, coord_mode, 1.0)))
            elif cmd == "mtllib" and len(parts) >= 2:
                mtl_rel = " ".join(parts[1:])
                materials.update(_parse_mtl(os.path.join(obj_dir, mtl_rel)))
            elif cmd == "usemtl" and len(parts) >= 2:
                cur_mat = " ".join(parts[1:])
            elif cmd == "f" and len(parts) >= 4:
                face_verts = []
                minfo = materials.get(cur_mat, {})
                vcol = minfo.get("color", (255, 255, 255, 255))
                for tok in parts[1:]:
                    comps = tok.split("/")
                    pi = resolve_idx(comps[0], len(positions))
                    ti = resolve_idx(comps[1], len(texcoords)) if len(comps) > 1 and comps[1] else -1
                    ni = resolve_idx(comps[2], len(normals)) if len(comps) > 2 and comps[2] else -1
                    p = positions[pi]
                    uv = texcoords[ti] if 0 <= ti < len(texcoords) else (0.0, 0.0)
                    n = normals[ni] if 0 <= ni < len(normals) else None
                    face_verts.append((p, uv, n, vcol))

                bkt = get_bucket(cur_mat)
                for k in range(1, len(face_verts) - 1):
                    v0, v1, v2 = face_verts[0], face_verts[k], face_verts[k + 1]
                    if v0[2] is None or v1[2] is None or v2[2] is None:
                        fn = _norm3(_cross3(_sub3(v1[0], v0[0]), _sub3(v2[0], v0[0])))
                        v0 = (v0[0], v0[1], fn, v0[3])
                        v1 = (v1[0], v1[1], fn, v1[3])
                        v2 = (v2[0], v2[1], fn, v2[3])
                    bkt["tris"].append((v0, v1, v2))

    return [b for b in buckets.values() if b["tris"]]


# ---------------------------------------------------------------------------
# Parser glTF 2.0 (.gltf / .glb)
# ---------------------------------------------------------------------------
def _mat4_mul(a: list[float], b: list[float]) -> list[float]:
    # Column-major 4x4 (especificacao glTF 2.0)
    out = [0.0] * 16
    for col in range(4):
        for row in range(4):
            out[col * 4 + row] = (
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3]
            )
    return out


def _mat4_from_trs(t, r, s) -> list[float]:
    qx, qy, qz, qw = r
    xx, yy, zz = qx * qx, qy * qy, qz * qz
    xy, xz, yz = qx * qy, qx * qz, qy * qz
    wx, wy, wz = qw * qx, qw * qy, qw * qz

    m00 = (1.0 - 2.0 * (yy + zz)) * s[0]
    m10 = (2.0 * (xy + wz)) * s[0]
    m20 = (2.0 * (xz - wy)) * s[0]

    m01 = (2.0 * (xy - wz)) * s[1]
    m11 = (1.0 - 2.0 * (xx + zz)) * s[1]
    m21 = (2.0 * (yz + wx)) * s[1]

    m02 = (2.0 * (xz + wy)) * s[2]
    m12 = (2.0 * (yz - wx)) * s[2]
    m22 = (1.0 - 2.0 * (xx + yy)) * s[2]

    return [
        m00, m10, m20, 0.0,
        m01, m11, m21, 0.0,
        m02, m12, m22, 0.0,
        t[0], t[1], t[2], 1.0,
    ]


def _mat4_transform_point(m: list[float], v: tuple[float, float, float]) -> tuple[float, float, float]:
    x, y, z = v
    return (
        m[0] * x + m[4] * y + m[8] * z + m[12],
        m[1] * x + m[5] * y + m[9] * z + m[13],
        m[2] * x + m[6] * y + m[10] * z + m[14],
    )


def _mat3_inv_transpose(m: list[float]) -> list[float]:
    a, d, g = m[0], m[4], m[8]
    b, e, h = m[1], m[5], m[9]
    c, f, i = m[2], m[6], m[10]
    det = a * (e * i - f * h) - d * (b * i - c * h) + g * (b * f - c * e)
    if abs(det) < 1e-10:
        return [1, 0, 0, 0, 1, 0, 0, 0, 1]
    inv = 1.0 / det
    # Transpose of inverse of upper-left 3x3
    return [
        (e * i - f * h) * inv, (d * i - g * f) * -inv, (d * h - g * e) * inv,
        (b * i - c * h) * -inv, (a * i - g * c) * inv, (a * h - g * b) * -inv,
        (b * f - c * e) * inv, (a * f - d * c) * -inv, (a * e - d * b) * inv,
    ]


def _mat3_mul_vec(m3: list[float], v: tuple[float, float, float]) -> tuple[float, float, float]:
    return (
        m3[0] * v[0] + m3[1] * v[1] + m3[2] * v[2],
        m3[3] * v[0] + m3[4] * v[1] + m3[5] * v[2],
        m3[6] * v[0] + m3[7] * v[1] + m3[8] * v[2],
    )


def _load_uri_bytes(uri: str, base_dir: str) -> bytes:
    if uri.startswith("data:"):
        _, payload = uri.split(",", 1)
        return base64.b64decode(payload)
    path = os.path.join(base_dir, uri)
    with open(path, "rb") as f:
        return f.read()


_COMP_FMT = {
    5120: ("b", 1, 127.0),    # BYTE
    5121: ("B", 1, 255.0),    # UNSIGNED_BYTE
    5122: ("h", 2, 32767.0),  # SHORT
    5123: ("H", 2, 65535.0),  # UNSIGNED_SHORT
    5125: ("I", 4, 1.0),      # UNSIGNED_INT
    5126: ("f", 4, 1.0),      # FLOAT
}
_TYPE_COUNT = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def _read_accessor(gltf: dict, buffers: list[bytes], acc_idx: int) -> list:
    acc = gltf["accessors"][acc_idx]
    bv = gltf["bufferViews"][acc["bufferView"]]
    buf = buffers[bv["buffer"]]
    comp_code = acc["componentType"]
    fmt_char, comp_size, norm_div = _COMP_FMT[comp_code]
    n_comp = _TYPE_COUNT[acc["type"]]
    count = acc["count"]
    stride = bv.get("byteStride") or (comp_size * n_comp)
    base_off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    normalized = acc.get("normalized", False)
    fmt = "<" + (fmt_char * n_comp)

    out = []
    for i in range(count):
        vals = struct.unpack_from(fmt, buf, base_off + i * stride)
        if normalized and comp_code != 5126:
            vals = tuple(max(-1.0, v / norm_div) for v in vals)
        out.append(vals[0] if n_comp == 1 else vals)
    return out


def load_gltf_triangles(path: str, scale: float, coord_mode: str, flip_v: bool):
    base_dir = os.path.dirname(os.path.abspath(path))
    with open(path, "rb") as f:
        raw = f.read()

    bin_chunk = b""
    if len(raw) >= 12 and raw[:4] == b"glTF":
        magic, ver, _total = struct.unpack_from("<4sII", raw, 0)
        pos = 12
        gltf = None
        while pos + 8 <= len(raw):
            clen, ctype = struct.unpack_from("<II", raw, pos)
            pos += 8
            cdata = raw[pos:pos + clen]
            pos += clen
            if ctype == 0x4E4F534A:  # JSON
                gltf = json.loads(cdata.decode("utf-8"))
            elif ctype == 0x004E4942:  # BIN
                bin_chunk = cdata
        if gltf is None:
            raise RuntimeError("Arquivo GLB sem chunk JSON valido.")
    else:
        gltf = json.loads(raw.decode("utf-8"))

    buffers: list[bytes] = []
    for bi, bdesc in enumerate(gltf.get("buffers", [])):
        if "uri" in bdesc:
            buffers.append(_load_uri_bytes(bdesc["uri"], base_dir))
        elif bi == 0 and bin_chunk:
            buffers.append(bin_chunk)
        else:
            buffers.append(b"")

    buckets: dict[int, dict] = {}

    def get_material_bucket(mat_idx: int) -> dict:
        if mat_idx in buckets:
            return buckets[mat_idx]
        tex_path = ""
        tex_bytes = None
        alpha_cutout = False
        double_sided = False
        base_color = (255, 255, 255, 255)

        mats = gltf.get("materials", [])
        if 0 <= mat_idx < len(mats):
            mat = mats[mat_idx]
            pbr = mat.get("pbrMetallicRoughness", {})
            bcf = pbr.get("baseColorFactor")
            if bcf and len(bcf) == 4:
                base_color = tuple(max(0, min(255, int(c * 255.0 + 0.5))) for c in bcf)
            if mat.get("alphaMode") == "MASK":
                alpha_cutout = True
            if mat.get("doubleSided", False):
                double_sided = True

            bct = pbr.get("baseColorTexture")
            if bct is not None and "textures" in gltf and "images" in gltf:
                tex_obj = gltf["textures"][bct["index"]]
                img_obj = gltf["images"][tex_obj["source"]]
                if "uri" in img_obj:
                    uri = img_obj["uri"]
                    if uri.startswith("data:"):
                        tex_bytes = _load_uri_bytes(uri, base_dir)
                    else:
                        tex_path = os.path.normpath(os.path.join(base_dir, uri))
                elif "bufferView" in img_obj:
                    bv = gltf["bufferViews"][img_obj["bufferView"]]
                    buf = buffers[bv["buffer"]]
                    off = bv.get("byteOffset", 0)
                    tex_bytes = buf[off:off + bv["byteLength"]]

        buckets[mat_idx] = {
            "mat_key": f"mat_{mat_idx}" if mat_idx >= 0 else "__default__",
            "tex_path": tex_path,
            "tex_bytes": tex_bytes,
            "base_color": base_color,
            "alpha_cutout": alpha_cutout,
            "double_sided": double_sided,
            "tris": [],
        }
        return buckets[mat_idx]

    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    nodes = gltf.get("nodes", [])
    meshes = gltf.get("meshes", [])
    scenes = gltf.get("scenes", [])
    if scenes:
        scene_idx = gltf.get("scene", 0)
        root_nodes = scenes[scene_idx].get("nodes", [])
    else:
        root_nodes = list(range(len(nodes)))

    def visit_node(node_idx: int, parent_mat: list[float]):
        node = nodes[node_idx]
        if "matrix" in node:
            local = [float(x) for x in node["matrix"]]
        else:
            t = node.get("translation", [0.0, 0.0, 0.0])
            r = node.get("rotation", [0.0, 0.0, 0.0, 1.0])
            s = node.get("scale", [1.0, 1.0, 1.0])
            local = _mat4_from_trs(t, r, s)
        world = _mat4_mul(parent_mat, local)
        nmat3 = _mat3_inv_transpose(world)

        if "mesh" in node:
            mesh = meshes[node["mesh"]]
            for prim in mesh.get("primitives", []):
                if prim.get("mode", 4) != 4:
                    continue
                attrs = prim["attributes"]
                if "POSITION" not in attrs:
                    continue
                pos_list = _read_accessor(gltf, buffers, attrs["POSITION"])
                norm_list = _read_accessor(gltf, buffers, attrs["NORMAL"]) if "NORMAL" in attrs else None
                uv_list = _read_accessor(gltf, buffers, attrs["TEXCOORD_0"]) if "TEXCOORD_0" in attrs else None
                col_list = _read_accessor(gltf, buffers, attrs["COLOR_0"]) if "COLOR_0" in attrs else None
                if "indices" in prim:
                    indices = _read_accessor(gltf, buffers, prim["indices"])
                else:
                    indices = list(range(len(pos_list)))

                bkt = get_material_bucket(prim.get("material", -1))
                bcol = bkt["base_color"]

                def build_vert(vi: int):
                    wp = _mat4_transform_point(world, pos_list[vi])
                    p = _convert_coord(wp, coord_mode, scale)
                    if uv_list is not None:
                        u, tv = uv_list[vi][0], uv_list[vi][1]
                        if flip_v:
                            tv = 1.0 - tv
                    else:
                        u, tv = (0.0, 0.0)
                    if norm_list is not None:
                        wn = _mat3_mul_vec(nmat3, norm_list[vi])
                        n = _norm3(_convert_coord(wn, coord_mode, 1.0))
                    else:
                        n = None
                    if col_list is not None:
                        c = col_list[vi]
                        cr = max(0, min(255, int(c[0] * bcol[0] + 0.5)))
                        cg = max(0, min(255, int(c[1] * bcol[1] + 0.5)))
                        cb = max(0, min(255, int(c[2] * bcol[2] + 0.5)))
                        ca = max(0, min(255, int((c[3] if len(c) > 3 else 1.0) * bcol[3] + 0.5)))
                        vc = (cr, cg, cb, ca)
                    else:
                        vc = bcol
                    return (p, (float(u), float(tv)), n, vc)

                for i in range(0, len(indices) - 2, 3):
                    v0 = build_vert(int(indices[i]))
                    v1 = build_vert(int(indices[i + 1]))
                    v2 = build_vert(int(indices[i + 2]))
                    if v0[2] is None or v1[2] is None or v2[2] is None:
                        fn = _norm3(_cross3(_sub3(v1[0], v0[0]), _sub3(v2[0], v0[0])))
                        v0 = (v0[0], v0[1], fn, v0[3])
                        v1 = (v1[0], v1[1], fn, v1[3])
                        v2 = (v2[0], v2[1], fn, v2[3])
                    bkt["tris"].append((v0, v1, v2))

        for child in node.get("children", []):
            visit_node(child, world)

    for rn in root_nodes:
        visit_node(rn, ident)

    return [b for b in buckets.values() if b["tris"]]


# ---------------------------------------------------------------------------
# Empacotamento DMCM v3 (16-byte aligned + CompactVertex16 / Float36)
# ---------------------------------------------------------------------------
def convert_model(args) -> int:
    ext = os.path.splitext(args.input)[1].lower()
    if ext == ".obj":
        flip_v = not args.no_flip_v
        raw_buckets = load_obj_triangles(args.input, args.scale, args.coord, flip_v)
    elif ext in (".gltf", ".glb"):
        flip_v = args.flip_v
        raw_buckets = load_gltf_triangles(args.input, args.scale, args.coord, flip_v)
    else:
        raise SystemExit(f"Formato de entrada nao suportado: {ext} (use .obj, .gltf ou .glb)")

    if not raw_buckets:
        raise SystemExit("Nenhum triangulo valido encontrado no modelo de entrada.")

    out_abs = os.path.abspath(args.out)
    out_dir = os.path.dirname(out_abs)
    os.makedirs(out_dir, exist_ok=True)
    stem = os.path.splitext(os.path.basename(out_abs))[0]

    # Agrupa submeshes por textura convertida para economizar binds e respeitar kMaxSubmeshes=32
    exported_tex_by_key: dict[str, tuple[str, int]] = {}
    tex_counter = 0
    total_vram_bytes = 0
    grouped: dict[tuple[str, int], list] = {}

    for bkt in raw_buckets:
        tex_name = ""
        tex_key = ""
        if bkt.get("tex_bytes"):
            tex_key = f"bytes:{bkt['mat_key']}"
        elif bkt.get("tex_path") and os.path.exists(bkt["tex_path"]):
            tex_key = f"path:{os.path.abspath(bkt['tex_path'])}"

        if tex_key:
            if tex_key not in exported_tex_by_key:
                tex_file = f"{stem}_t{tex_counter:02d}.dmct"
                tex_counter += 1
                tex_out = os.path.join(out_dir, tex_file)
                if bkt.get("tex_bytes"):
                    info = texconv.convert_png_bytes_to_dmct(
                        bkt["tex_bytes"], tex_out,
                        tex_format=args.tex_format, max_size=args.tex_size,
                    )
                else:
                    info = texconv.convert_png_file_to_dmct(
                        bkt["tex_path"], tex_out,
                        tex_format=args.tex_format, max_size=args.tex_size,
                    )
                exported_tex_by_key[tex_key] = (tex_file, info["vram_bytes"])
                total_vram_bytes += info["vram_bytes"]
            tex_name = exported_tex_by_key[tex_key][0]

        flags = 0
        if tex_name:
            flags |= SUBMESH_HAS_TEXTURE
        if bkt["alpha_cutout"] or args.alpha_cutout:
            flags |= SUBMESH_ALPHA_CUTOUT
        if bkt["double_sided"] or args.double_sided:
            flags |= SUBMESH_DOUBLE_SIDED
        if args.unlit:
            flags |= SUBMESH_UNLIT

        gk = (tex_name, flags)
        if gk not in grouped:
            grouped[gk] = []
        grouped[gk].extend(bkt["tris"])

    # Calcula bounds e spans de UV em todo o modelo
    min_p = [1e9, 1e9, 1e9]
    max_p = [-1e9, -1e9, -1e9]
    min_uv = [1e9, 1e9]
    max_uv = [-1e9, -1e9]

    for tris in grouped.values():
        for v0, v1, v2 in tris:
            for p, uv, _n, _c in (v0, v1, v2):
                for a in range(3):
                    if p[a] < min_p[a]:
                        min_p[a] = p[a]
                    if p[a] > max_p[a]:
                        max_p[a] = p[a]
                if uv[0] < min_uv[0]:
                    min_uv[0] = uv[0]
                if uv[0] > max_uv[0]:
                    max_uv[0] = uv[0]
                if uv[1] < min_uv[1]:
                    min_uv[1] = uv[1]
                if uv[1] > max_uv[1]:
                    max_uv[1] = uv[1]

    q_center = (
        (min_p[0] + max_p[0]) * 0.5,
        (min_p[1] + max_p[1]) * 0.5,
        (min_p[2] + max_p[2]) * 0.5,
    )
    half_ext = max(
        (max_p[0] - min_p[0]) * 0.5,
        (max_p[1] - min_p[1]) * 0.5,
        (max_p[2] - min_p[2]) * 0.5,
    )
    # Uniform quant_scale >= 1.0: modelos pequenos preservam quant_scale == 1.0 (normais exatas)
    q_scale = max(1.0, half_ext * (32768.0 / 32767.0) * 1.0005)

    u_off = min_uv[0] if min_uv[0] < 1e8 else 0.0
    v_off = min_uv[1] if min_uv[1] < 1e8 else 0.0
    u_span = max(1e-4, (max_uv[0] - u_off))
    v_span = max(1e-4, (max_uv[1] - v_off))
    # Como q_uv esta em [0, 32767] e o GE divide por 32768.0:
    u_scale = u_span * (32768.0 / 32767.0)
    v_scale = v_span * (32768.0 / 32767.0)

    is_compact = (args.vertex_format == "compact16")
    v_fmt = VERTEX_FORMAT_COMPACT16 if is_compact else VERTEX_FORMAT_FLOAT36
    v_stride = 16 if is_compact else 36

    submesh_descs = []
    vertex_bytes = bytearray()
    vert_offset = 0

    for (tex_name, flags), tris in grouped.items():
        if len(submesh_descs) >= 32:
            print("[AVISO] Limite de 32 submeshes atingido; submeshes extras foram ignoradas.")
            break
        start_off = vert_offset
        for v0, v1, v2 in tris:
            order = (v0, v2, v1) if not args.keep_winding else (v0, v1, v2)
            for p, uv, n, col in order:
                if is_compact:
                    uq = max(0, min(32767, int(((uv[0] - u_off) / u_scale) * 32768.0 + 0.5)))
                    vq = max(0, min(32767, int(((uv[1] - v_off) / v_scale) * 32768.0 + 0.5)))
                    c16 = pack_abgr4444(col[0], col[1], col[2], col[3])
                    nx = max(-127, min(127, int(round(n[0] * 127.0))))
                    ny = max(-127, min(127, int(round(n[1] * 127.0))))
                    nz = max(-127, min(127, int(round(n[2] * 127.0))))
                    xq = max(-32768, min(32767, int(round(((p[0] - q_center[0]) / q_scale) * 32768.0))))
                    yq = max(-32768, min(32767, int(round(((p[1] - q_center[1]) / q_scale) * 32768.0))))
                    zq = max(-32768, min(32767, int(round(((p[2] - q_center[2]) / q_scale) * 32768.0))))
                    vertex_bytes += struct.pack("<HHHbbbBhhh", uq, vq, c16, nx, ny, nz, 0, xq, yq, zq)
                else:
                    c32 = pack_abgr8888(col[0], col[1], col[2], col[3])
                    vertex_bytes += struct.pack(
                        "<ffIffffff",
                        uv[0], uv[1], c32, n[0], n[1], n[2], p[0], p[1], p[2]
                    )
                vert_offset += 1
        submesh_descs.append((tex_name, start_off, vert_offset - start_off, flags))

    header_size = 80
    submesh_size = 48
    vertex_data_offset = header_size + submesh_size * len(submesh_descs)
    assert (vertex_data_offset % 16) == 0, "Offset dos vertices deve ser multiplo de 16 bytes"

    hdr = struct.pack(
        "<4sHHIHHII3f3f3ff2f2f",
        b"DMCM",
        3,
        len(submesh_descs),
        vert_offset,
        v_fmt,
        v_stride,
        vertex_data_offset,
        0,
        min_p[0], min_p[1], min_p[2],
        max_p[0], max_p[1], max_p[2],
        q_center[0], q_center[1], q_center[2],
        q_scale,
        u_off, v_off,
        u_scale, v_scale,
    )
    assert len(hdr) == 80

    with open(out_abs, "wb") as f:
        f.write(hdr)
        for tex_name, off, cnt, flags in submesh_descs:
            tbytes = tex_name.encode("ascii", errors="ignore")[:31].ljust(32, b"\x00")
            f.write(struct.pack("<32sIIII", tbytes, off, cnt, flags, 0))
        assert f.tell() == vertex_data_offset
        f.write(vertex_bytes)

    ram_kb = len(vertex_bytes) / 1024.0
    vram_kb = total_vram_bytes / 1024.0
    print(
        f"[DMCM v3] {os.path.basename(args.input)} -> {args.out} | "
        f"{vert_offset // 3} tris, {len(submesh_descs)} submeshes, "
        f"formato={args.vertex_format} ({v_stride}B/vert, align=16B, RAM={ram_kb:.1f} KB) | "
        f"{len(exported_tex_by_key)} texturas (VRAM={vram_kb:.1f} KB)"
    )
    if vram_kb > 1200.0:
        print(
            f"[AVISO VRAM] Texturas somam {vram_kb:.1f} KB (> ~1200 KB livres na eDRAM de 2 MB). "
            f"O loader usara fallback automatico na RAM de 64 MB, ou reduza --tex-size / use --tex-format clut4."
        )
    return 0


def main() -> int:
    p = argparse.ArgumentParser(
        description="Converte OBJ/GLTF/GLB (Noesis/Blender do DMC1) -> .dmcm v3 alinhado em 16B + .dmct para PSP-3001"
    )
    p.add_argument("input", help="Arquivo .obj, .gltf ou .glb de entrada")
    p.add_argument("-o", "--out", required=True, help="Arquivo .dmcm de saida")
    p.add_argument("--vertex-format", choices=["compact16", "float36"], default="compact16",
                   help="compact16 (16B/vertice alinhado, padrao) ou float36 (36B/vertice)")
    p.add_argument("--tex-format", choices=["auto", "clut4", "clut8", "5650", "4444"], default="clut4",
                   help="Formato das texturas .dmct convertidas automaticamente (padrao: clut4)")
    p.add_argument("--tex-size", type=int, default=128, choices=[16, 32, 64, 128, 256, 512],
                   help="Resolucao maxima em potencia de 2 (padrao: 128)")
    p.add_argument("--scale", type=float, default=1.0, help="Fator de escala aplicado as coordenadas")
    p.add_argument("--coord", choices=["keep", "zup-to-yup"], default="keep",
                   help="Conversao de eixo (use zup-to-yup para exports Z-up sem rotacao)")
    p.add_argument("--flip-v", action="store_true", help="Forca inversao da coordenada V em glTF/GLB")
    p.add_argument("--no-flip-v", action="store_true", help="Nao inverte V ao importar OBJ")
    p.add_argument("--keep-winding", action="store_true", help="Mantem winding original em vez de inverter para GU_CW")
    p.add_argument("--unlit", action="store_true", help="Marca submeshes como pre-iluminados (kSubmeshUnlit)")
    p.add_argument("--alpha-cutout", action="store_true", help="Habilita alpha test nas submeshes")
    p.add_argument("--double-sided", action="store_true", help="Desativa backface culling nas submeshes")
    return convert_model(p.parse_args())


if __name__ == "__main__":
    raise SystemExit(main())
