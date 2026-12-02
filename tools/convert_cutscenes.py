#!/usr/bin/env python3
"""
Conversor de cutscenes do Devil May Cry 1 (.PSS / .MP4 / .MKV / .AVI) para o
formato nativo leve do PSP-3001 (.dmv MJPEG baseline 480x272 + .ogg sincronizado).

Pipeline usando ffmpeg:
- Video (.dmv): redimensiona com letterbox para 480x272, 29.97 fps (30000/1001),
  frames JPEG baseline yuvj420p (decodificaveis em hardware pelo Media Engine
  via sceJpegDecodeMJpeg ou fallback via libjpeg), indexados em tabela de offsets.
- Audio (.wav): faixa de audio sincronizada em 44.1 kHz estereo PCM 16-bit signed LE
  (pcm_s16le) reproduzida por thread dedicada com ring/double buffer em src/audio/cutscene_audio.cpp,
  com copia de conferencia em extracted_preview/cutscenes_audio/.

Exemplos de uso:
  # Converter um arquivo .PSS / .MP4 especifico:
  python3 tools/convert_cutscenes.py "demo0.pss" --name intro

  # Converter em lote as principais cutscenes da pasta data/movie da ISO do DMC1:
  python3 tools/convert_cutscenes.py --from-ps2-dir "/caminho/para/Devil May Cry (USA)/data/movie"
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys

# Mapeamento padrao dos videos iniciais da ISO USA do DMC1 (SLUS-20216) -> nomes em assets/cutscenes/
# Cada tupla: (arquivo_pss, nome_saida, start, duration)
PS2_CUTSCENE_MAP = [
    ("title.pss",   "title_intro",     "",      ""),
    ("s01_1.pss",   "sparda_prologue", "0",     "37.95"),
    ("s01_1.pss",   "trish_office",    "37.95", ""),
    ("s0101_3.pss", "mallet_arrival",  "",      ""),
    ("demo0.pss",   "demo_attract_0",  "",      ""),
    ("demo1u.pss",  "demo_attract_1",  "",      ""),
]


def demux_pss_audio_wav(pss_path: str, out_wav: str) -> bool:
    """Demux deterministico do audio PCM16 (SShd/SSbd, 48 kHz estereo, interleave 512 B) de .PSS PS2."""
    from array import array
    import wave

    with open(pss_path, "rb") as f:
        d = f.read()

    pos, raw = 0, bytearray()
    n = len(d)
    while pos < n - 6:
        if d[pos:pos + 3] != b"\x00\x00\x01":
            idx = d.find(b"\x00\x00\x01", pos)
            if idx < 0:
                break
            pos = idx
        sid = d[pos + 3]
        if sid == 0xBA:
            pos += 14 + (d[pos + 13] & 7)
        elif sid == 0xB9:
            break
        elif sid < 0xBB:
            pos += 3
        else:
            plen = struct.unpack_from(">H", d, pos + 4)[0]
            if plen == 0:
                pos += 6
                continue
            pend = min(n, pos + 6 + plen)
            if sid == 0xBD and plen > 8:
                pstart = pos + 9 + d[pos + 8]
                if pstart + 4 <= pend and d[pstart] == 0xFF and (d[pstart + 1] & 0xF0) == 0xA0:
                    raw.extend(d[pstart + 4:pend])
                elif pstart + 4 <= pend and (d[pstart] & 0xF0) == 0xA0:
                    raw.extend(d[pstart + 4:pend])
            pos = pend

    sp = raw.find(b"SShd")
    if sp < 0:
        return False
    _, _, rate, ch, ilv = struct.unpack_from("<5I", raw, sp + 4)
    bp = raw.find(b"SSbd", sp)
    if bp < 0 or ch <= 0 or ilv <= 0 or (ilv % 2) != 0:
        return False
    size = struct.unpack_from("<I", raw, bp + 4)[0]
    blk = ilv * ch
    usable = (min(size, len(raw) - (bp + 8)) // blk) * blk
    pcm = bytes(raw[bp + 8:bp + 8 + usable])

    src_arr = array("h")
    src_arr.frombytes(pcm)
    if sys.byteorder != "little":
        src_arr.byteswap()
    out_arr = array("h", [0]) * len(src_arr)
    hb = ilv // 2
    stride = ch * hb
    for c in range(ch):
        c_off = c * hb
        for k in range(hb):
            out_arr[c + k * ch::stride] = src_arr[c_off + k::stride]

    if sys.byteorder != "little":
        out_arr.byteswap()
    os.makedirs(os.path.dirname(os.path.abspath(out_wav)), exist_ok=True)
    with wave.open(out_wav, "wb") as w:
        w.setnchannels(ch)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(out_arr.tobytes())
    return True


def find_ffmpeg() -> str:
    for cand in ("ffmpeg", "ffmpeg.exe"):
        path = shutil.which(cand)
        if path:
            return path
    raise SystemExit(
        "Erro: ffmpeg nao encontrado no PATH. Instale com 'sudo apt update && sudo apt install -y ffmpeg' no WSL2."
    )


def split_jpeg_frames(mjpeg_bytes: bytes) -> list[bytes]:
    """Separa fluxo MJPEG continuo pelos marcadores SOI (0xFFD8) e EOI (0xFFD9)."""
    frames: list[bytes] = []
    pos = 0
    n = len(mjpeg_bytes)
    while pos < n:
        soi = mjpeg_bytes.find(b"\xff\xd8", pos)
        if soi < 0:
            break
        eoi = mjpeg_bytes.find(b"\xff\xd9", soi + 2)
        if eoi < 0:
            break
        end = eoi + 2
        frames.append(mjpeg_bytes[soi:end])
        pos = end
    return frames


def write_dmv_from_frames(
    frames: list[bytes],
    out_dmv: str,
    width: int = 480,
    height: int = 272,
    fps_num: int = 30000,
    fps_den: int = 1001,
) -> dict:
    if not frames:
        raise RuntimeError("Nenhum frame JPEG encontrado para empacotar em .dmv.")

    max_frame_bytes = max(len(fr) for fr in frames)
    header_size = 32
    index_bytes = len(frames) * 8
    # Garante offset inicial dos dados de frame alinhado em 16 bytes
    data_start = (header_size + index_bytes + 15) & ~15
    pad_bytes = data_start - (header_size + index_bytes)

    os.makedirs(os.path.dirname(os.path.abspath(out_dmv)), exist_ok=True)

    cur_off = data_start
    index_buf = bytearray()
    for fr in frames:
        index_buf += struct.pack("<II", cur_off, len(fr))
        cur_off += len(fr)

    hdr = struct.pack(
        "<4sHHHHIIIII",
        b"DMCV",
        1,
        width,
        height,
        0,
        len(frames),
        fps_num,
        fps_den,
        max_frame_bytes,
        header_size,
    )
    assert len(hdr) == header_size

    with open(out_dmv, "wb") as f:
        f.write(hdr)
        f.write(index_buf)
        if pad_bytes > 0:
            f.write(b"\x00" * pad_bytes)
        for fr in frames:
            f.write(fr)

    return {
        "path": out_dmv,
        "frames": len(frames),
        "max_frame_bytes": max_frame_bytes,
        "file_bytes": cur_off,
    }


def convert_cutscene(
    ffmpeg_bin: str,
    input_path: str,
    out_dir: str,
    name: str,
    fps: str = "30/1",
    quality: int = 6,
    start: str = "",
    duration: str = "",
    preview_audio_dir: str = "./extracted_preview/cutscenes_audio",
) -> tuple[dict, str]:
    os.makedirs(out_dir, exist_ok=True)
    tmp_mjpeg = os.path.join(out_dir, f".{name}.tmp.mjpeg")
    out_dmv = os.path.join(out_dir, f"{name}.dmv")
    out_wav = os.path.join(out_dir, f"{name}.wav")

    if "/" in fps:
        num_s, den_s = fps.split("/", 1)
        fps_num, fps_den = int(num_s), int(den_s)
    else:
        fps_num, fps_den = int(round(float(fps) * 1000)), 1000

    # Seek APOS -i garante corte exato por frame no video e amostra no audio (A/V sync em 0.000s)
    trim_args = []
    if start:
        trim_args += ["-ss", start]
    if duration:
        trim_args += ["-t", duration]

    # Fonte PS2 512x448 tem DAR 4:3 (640x448) com letterbox 40px em cima/baixo:
    # corrige PAR 4:3 antes de recortar letterbox e encaixar em 480x272 sem distorcer/esticar!
    vf_chain = (
        "scale=640:448:flags=lanczos,"
        "crop=640:368:0:40,"
        "scale=480:272:force_original_aspect_ratio=decrease:flags=lanczos,"
        "pad=480:272:(ow-iw)/2:(oh-ih)/2:black,"
        "setsar=1,format=yuvj420p"
    )

    # 1) Extrai frames JPEG baseline 480x272
    cmd_vid = [
        ffmpeg_bin, "-y", "-v", "error", "-i", input_path, *trim_args,
        "-an", "-vf", vf_chain, "-r", fps,
        "-c:v", "mjpeg", "-q:v", str(quality), "-huffman", "default",
        "-f", "mjpeg", tmp_mjpeg,
    ]
    subprocess.run(cmd_vid, check=True)

    with open(tmp_mjpeg, "rb") as f:
        raw_mjpeg = f.read()
    os.remove(tmp_mjpeg)

    frames = split_jpeg_frames(raw_mjpeg)
    dmv_info = write_dmv_from_frames(frames, out_dmv, 480, 272, fps_num, fps_den)

    # 2) Extrai trilha de audio limpa em 44100 Hz estereo PCM 16-bit LE sem clipping
    aud_src = input_path
    tmp_wav = os.path.join(out_dir, f".{name}.tmp.wav")
    if input_path.lower().endswith(".pss") and demux_pss_audio_wav(input_path, tmp_wav):
        aud_src = tmp_wav
    cmd_aud = [
        ffmpeg_bin, "-y", "-v", "error", "-i", aud_src, *trim_args,
        "-vn", "-ac", "2", "-ar", "44100",
        "-af", "aresample=44100,volume=0.88",
        "-c:a", "pcm_s16le", "-bitexact", "-f", "wav",
        out_wav,
    ]
    proc = subprocess.run(cmd_aud)
    if os.path.exists(tmp_wav):
        os.remove(tmp_wav)
    has_audio = (proc.returncode == 0 and os.path.exists(out_wav) and os.path.getsize(out_wav) > 44)
    if not has_audio and os.path.exists(out_wav):
        os.remove(out_wav)
    elif has_audio and preview_audio_dir:
        os.makedirs(preview_audio_dir, exist_ok=True)
        shutil.copy2(out_wav, os.path.join(preview_audio_dir, f"{name}.wav"))

    print(
        f"[CUTSCENE] {os.path.basename(input_path)} -> {out_dmv} "
        f"({dmv_info['frames']} frames @ {fps_num}/{fps_den} fps, "
        f"{dmv_info['file_bytes'] / (1024 * 1024):.2f} MB) | "
        f"Audio: {out_wav if has_audio else 'sem trilha de audio'}"
    )
    return dmv_info, (out_wav if has_audio else "")


def main() -> int:
    p = argparse.ArgumentParser(
        description="Converte cutscenes .PSS (DMC1 PS2) ou .MP4/.MKV para .dmv (480x272) + .wav (44.1kHz pcm_s16le) no PSP-3001"
    )
    p.add_argument("input", nargs="?", default="", help="Arquivo de video de entrada (.pss, .mp4, .mkv, .avi)")
    p.add_argument("--name", default="", help="Nome base de saida em assets/cutscenes/ (ex: sparda_prologue)")
    p.add_argument("--out-dir", default="assets/cutscenes", help="Pasta de destino (padrao: assets/cutscenes)")
    p.add_argument("--preview-audio-dir", default="./extracted_preview/cutscenes_audio",
                   help="Copia .wav de conferencia para PC")
    p.add_argument("--from-ps2-dir", default="", help="Pasta data/movie da ISO do DMC1 para conversao automatica")
    p.add_argument("--fps", default="30/1", help="Taxa de quadros alvo (padrao: 30/1 = 30.00 fps nativo do PS2 PSS)")
    p.add_argument("--start", default="", help="Inicio do trecho (ex: 00:00:00)")
    p.add_argument("--duration", default="", help="Duracao do trecho em segundos")
    p.add_argument("--quality", type=int, default=6, help="Qualidade MJPEG ffmpeg -q:v (2=melhor, 8=menor; padrao: 6)")
    args = p.parse_args()

    ffmpeg_bin = find_ffmpeg()

    if args.from_ps2_dir:
        converted = 0
        done_names = set()
        for src_name, dst_name, seg_start, seg_dur in PS2_CUTSCENE_MAP:
            if dst_name in done_names:
                continue
            src_path = os.path.join(args.from_ps2_dir, src_name)
            if not os.path.exists(src_path):
                src_path = os.path.join(args.from_ps2_dir, src_name.upper())
            if os.path.exists(src_path):
                convert_cutscene(ffmpeg_bin, src_path, args.out_dir, dst_name, args.fps, args.quality,
                                 start=seg_start, duration=seg_dur,
                                 preview_audio_dir=args.preview_audio_dir)
                done_names.add(dst_name)
                converted += 1
        if converted == 0:
            raise SystemExit(f"Nenhum .PSS conhecido encontrado em '{args.from_ps2_dir}'.")
        return 0

    if not args.input:
        p.error("Informe um arquivo de video ou use --from-ps2-dir <pasta data/movie>.")

    stem = args.name or os.path.splitext(os.path.basename(args.input))[0]
    convert_cutscene(ffmpeg_bin, args.input, args.out_dir, stem, args.fps, args.quality,
                     args.start, args.duration, args.preview_audio_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
