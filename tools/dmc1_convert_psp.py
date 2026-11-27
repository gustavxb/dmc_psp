#!/usr/bin/env python3
"""
Conversor oficial DMC1 (PS2) -> PSP-3001 (.dmcm v2 multi-material + .dmct CLUT8/5650 swizzled).

Uso via Blender (recomendado para FBX/OBJ/GLTF/DAE extraidos do DMC1 pelo Noesis):
  blender -b --python tools/dmc1_convert_psp.py -- \
      --input "dante_pl00.fbx" \
      --out "assets/dante/dante.dmcm" \
      --scale 0.01 \
      --tex-size 128 \
      --tex-format clut8

O que este conversor faz automaticamente para respeitar os 2 MB de VRAM / 64 MB RAM do PSP:
1. Importa o modelo extraido do DMC1 (FBX, OBJ, GLTF/GLB ou DAE) e junta todas as malhas da cena.
2. Opcionalmente aplica --decimate (ex: 0.6) se a malha da sala/personagem exceder o orcamento de triangulos do PSP.
3. Agrupa triangulos por material (ate 32 submeshes por arquivo .dmcm v2).
4. Converte coordenadas Blender (X, Y, Z-up) -> PSP (X, Z, -Y) e inverte winding para GU_CW.
5. Para cada textura associada ao material, redimensiona para potencia de 2 (64/128/256),
   converte para GU_PSM_T8 (CLUT8 256 cores, 1 byte/px - ideal para VRAM de 2 MB!) ou GU_PSM_5650,
   aplica swizzle nativo 16x8 bytes do GE do PSP e salva .dmct na mesma pasta do .dmcm.
"""

import argparse
import os
import struct
import sys

GU_PSM_5650 = 0
GU_PSM_4444 = 2
GU_PSM_T8 = 5

SUBMESH_HAS_TEXTURE = 1 << 0
SUBMESH_ALPHA_CUTOUT = 1 << 1


def pack_abgr8888(r: int, g: int, b: int, a: int = 255) -> int:
    return ((a & 0xFF) << 24) | ((b & 0xFF) << 16) | ((g & 0xFF) << 8) | (r & 0xFF)


def swizzle_16x8(src_bytes: bytes, width_bytes: int, height: int) -> bytes:
    """Reorganiza textura linear em blocos 16x8 bytes nativos do GE do PSP."""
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


def next_pow2_clamped(val: int, max_size: int) -> int:
    p = 16
    while p < val and p < max_size:
        p *= 2
    return min(p, max_size)


def save_dmct_from_blender_image(img, out_path: str, max_size: int, tex_format: str) -> bool:
    """Exporta bpy.types.Image para .dmct (CLUT8 GU_PSM_T8 ou GU_PSM_5650) com swizzle 16x8."""
    w = next_pow2_clamped(img.size[0], max_size)
    h = next_pow2_clamped(img.size[1], max_size)

    # Faz copia temporaria para redimensionar sem alterar o arquivo original
    tmp = img.copy()
    if tmp.size[0] != w or tmp.size[1] != h:
        tmp.scale(w, h)

    # Blender armazena pixels de baixo para cima (RGBA float 0..1); inverte Y para UV padrao do PSP
    pix = list(tmp.pixels[:])
    import bpy
    bpy.data.images.remove(tmp)

    rgba_bytes = bytearray(w * h * 4)
    for y in range(h):
        src_y = (h - 1 - y) * w * 4
        dst_y = y * w * 4
        for x in range(w):
            si = src_y + x * 4
            di = dst_y + x * 4
            rgba_bytes[di + 0] = max(0, min(255, int(pix[si + 0] * 255.0)))
            rgba_bytes[di + 1] = max(0, min(255, int(pix[si + 1] * 255.0)))
            rgba_bytes[di + 2] = max(0, min(255, int(pix[si + 2] * 255.0)))
            rgba_bytes[di + 3] = max(0, min(255, int(pix[si + 3] * 255.0)))

    if tex_format == "clut8":
        # Quantizacao 3-3-2 rapida / paleta 256 cores (ou Pillow median-cut se disponivel)
        clut_bytes = bytearray(256 * 4)
        indices = bytearray(w * h)
        try:
            from PIL import Image as PilImage
            pil_img = PilImage.frombytes("RGBA", (w, h), bytes(rgba_bytes))
            q = pil_img.quantize(colors=256, method=PilImage.Quantize.FASTOCTREE)
            pal = q.getpalette() or [0] * 768
            for i in range(256):
                r, g, b = pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]
                struct.pack_into("<I", clut_bytes, i * 4, pack_abgr8888(r, g, b, 255))
            indices[:] = q.tobytes()
        except Exception:
            # Fallback puro Python: paleta uniforme RGB332 (256 cores)
            for i in range(256):
                r = ((i >> 5) & 7) * 255 // 7
                g = ((i >> 2) & 7) * 255 // 7
                b = (i & 3) * 255 // 3
                struct.pack_into("<I", clut_bytes, i * 4, pack_abgr8888(r, g, b, 255))
            for i in range(w * h):
                r = rgba_bytes[i * 4 + 0]
                g = rgba_bytes[i * 4 + 1]
                b = rgba_bytes[i * 4 + 2]
                indices[i] = ((r >> 5) << 5) | ((g >> 5) << 2) | (b >> 6)

        swiz = swizzle_16x8(bytes(indices), w, h)
        flags = (1 if (w >= 16 and h >= 8) else 0) | 2  # swizzled + has_clut
        hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, GU_PSM_T8, w, h, flags, 256, len(swiz))
        with open(out_path, "wb") as f:
            f.write(hdr)
            f.write(clut_bytes)
            f.write(swiz)
        return True

    # GU_PSM_5650 (2 bytes/px)
    raw_5650 = bytearray(w * h * 2)
    for i in range(w * h):
        r = rgba_bytes[i * 4 + 0] >> 3
        g = rgba_bytes[i * 4 + 1] >> 2
        b = rgba_bytes[i * 4 + 2] >> 3
        val = (b << 11) | (g << 5) | r  # PSP GU_PSM_5650 e BGR565 em little-endian
        struct.pack_into("<H", raw_5650, i * 2, val)

    swiz = swizzle_16x8(bytes(raw_5650), w * 2, h)
    flags = 1 if (w * 2 >= 16 and h >= 8) else 0
    hdr = struct.pack("<4sHHHHHHI", b"DMCT", 1, GU_PSM_5650, w, h, flags, 0, len(swiz))
    with open(out_path, "wb") as f:
        f.write(hdr)
        f.write(swiz)
    return True


def find_material_image(mat):
    if mat is None or not mat.use_nodes or mat.node_tree is None:
        return None
    for node in mat.node_tree.nodes:
        if node.type == "TEX_IMAGE" and node.image is not None:
            return node.image
    return None


def convert_in_blender(args):
    import bpy
    import bmesh

    # Limpa cena padrao se um arquivo externo --input foi fornecido
    if args.input:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        ext = os.path.splitext(args.input)[1].lower()
        if ext == ".fbx":
            bpy.ops.import_scene.fbx(filepath=args.input)
        elif ext == ".obj":
            bpy.ops.wm.obj_import(filepath=args.input)
        elif ext in (".gltf", ".glb"):
            bpy.ops.import_scene.gltf(filepath=args.input)
        elif ext == ".dae":
            bpy.ops.wm.collada_import(filepath=args.input)
        elif ext == ".blend":
            bpy.ops.wm.open_mainfile(filepath=args.input)
        else:
            raise RuntimeError(f"Formato nao suportado: {ext}")

    mesh_objs = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    if not mesh_objs:
        raise RuntimeError("Nenhum objeto MESH encontrado na cena.")

    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)
    stem = os.path.splitext(os.path.basename(args.out))[0]

    # Agrupa triangulos por nome de textura .dmct
    buckets = {}  # tex_filename -> list of packed vertex bytes
    exported_textures = {}  # bpy.Image.name -> tex_filename
    tex_counter = 0

    min_v = [1e9, 1e9, 1e9]
    max_v = [-1e9, -1e9, -1e9]

    depsgraph = bpy.context.evaluated_depsgraph_get()
    scale = float(args.scale)

    for obj in mesh_objs:
        if args.decimate < 0.999:
            mod = obj.modifiers.new(name="PSP_Decimate", type="DECIMATE")
            mod.ratio = args.decimate

        eval_obj = obj.evaluated_get(depsgraph)
        mesh = eval_obj.to_mesh()
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bm.to_mesh(mesh)
        bm.free()

        world_mat = obj.matrix_world
        norm_mat = world_mat.to_3x3().inverted_safe().transposed()
        uv_layer = mesh.uv_layers.active.data if mesh.uv_layers.active else None

        for poly in mesh.polygons:
            if len(poly.loop_indices) != 3:
                continue

            mat = obj.data.materials[poly.material_index] if poly.material_index < len(obj.data.materials) else None
            img = find_material_image(mat)
            tex_name = ""
            if img is not None:
                if img.name not in exported_textures:
                    tex_file = f"{stem}_t{tex_counter:02d}.dmct"
                    tex_counter += 1
                    save_dmct_from_blender_image(img, os.path.join(out_dir, tex_file),
                                                 args.tex_size, args.tex_format)
                    exported_textures[img.name] = tex_file
                tex_name = exported_textures[img.name]

            if tex_name not in buckets:
                buckets[tex_name] = bytearray()
            buf = buckets[tex_name]

            # Winding GU_CW: inverte ordem (0, 2, 1)
            for li in (poly.loop_indices[0], poly.loop_indices[2], poly.loop_indices[1]):
                loop = mesh.loops[li]
                v_world = world_mat @ mesh.vertices[loop.vertex_index].co
                n_world = (norm_mat @ mesh.vertices[loop.vertex_index].normal).normalized()

                # Blender (X, Y, Z-up) -> PSP (X, Z, -Y)
                px = float(v_world.x) * scale
                py = float(v_world.z) * scale
                pz = float(-v_world.y) * scale
                nx = float(n_world.x)
                ny = float(n_world.z)
                nz = float(-n_world.y)

                for axis, val in enumerate((px, py, pz)):
                    if val < min_v[axis]:
                        min_v[axis] = val
                    if val > max_v[axis]:
                        max_v[axis] = val

                u, tv = (0.0, 0.0)
                if uv_layer is not None:
                    uv = uv_layer[li].uv
                    u, tv = float(uv.x), float(1.0 - uv.y)

                col = pack_abgr8888(255, 255, 255, 255)
                buf += struct.pack("<ffIffffff", u, tv, col, nx, ny, nz, px, py, pz)

        eval_obj.to_mesh_clear()

    # Empacota cabecalho DMCM v2 + descritores de submesh + vertices
    submeshes = []
    all_verts = bytearray()
    vert_offset = 0
    for tex_name, vbuf in buckets.items():
        if len(submeshes) >= 32:
            print("[AVISO] Limite de 32 submeshes atingido; junte materiais no Blender.")
            break
        vcount = len(vbuf) // 36  # sizeof(TexturedVertex) == 36 bytes
        if vcount == 0:
            continue
        flags = SUBMESH_HAS_TEXTURE if tex_name else 0
        submeshes.append((tex_name, vert_offset, vcount, flags))
        all_verts += vbuf
        vert_offset += vcount

    if vert_offset == 0:
        raise RuntimeError("Nenhum triangulo exportado.")

    hdr = struct.pack(
        "<4sHHIffffff",
        b"DMCM",
        2,
        len(submeshes),
        vert_offset,
        min_v[0], min_v[1], min_v[2],
        max_v[0], max_v[1], max_v[2],
    )

    with open(args.out, "wb") as f:
        f.write(hdr)
        for tex_name, off, cnt, flags in submeshes:
            tbytes = tex_name.encode("ascii", errors="ignore")[:31].ljust(32, b"\x00")
            f.write(struct.pack("<32sIII", tbytes, off, cnt, flags))
        f.write(all_verts)

    print(
        f"[DMC1 -> PSP] Exportado '{args.out}': "
        f"{vert_offset // 3} tris, {len(submeshes)} submeshes, {len(exported_textures)} texturas ({args.tex_format})."
    )


def parse_args():
    argv = sys.argv
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]
    else:
        argv = []
    p = argparse.ArgumentParser(description="Converte modelos/texturas do DMC1 (PS2) para PSP (.dmcm/.dmct)")
    p.add_argument("--input", default="", help="Arquivo FBX/OBJ/GLTF/DAE/BLEND extraido do DMC1 via Noesis")
    p.add_argument("--out", required=True, help="Caminho de saida .dmcm (ex: assets/dante/dante.dmcm)")
    p.add_argument("--scale", type=float, default=1.0, help="Fator de escala (ex: 0.01 se o FBX vier em centimetros)")
    p.add_argument("--decimate", type=float, default=1.0, help="Ratio de decimacao (ex: 0.65 para reduzir poligonos)")
    p.add_argument("--tex-size", type=int, default=128, choices=[32, 64, 128, 256],
                   help="Resolucao maxima de textura no PSP (recomendado: 128)")
    p.add_argument("--tex-format", choices=["clut8", "5650"], default="clut8",
                   help="clut8 (GU_PSM_T8, 1 byte/px, metade da VRAM) ou 5650 (2 bytes/px)")
    return p.parse_args(argv)


if __name__ == "__main__":
    convert_in_blender(parse_args())
