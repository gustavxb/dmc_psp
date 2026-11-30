# Assets Reais do Devil May Cry 1 (PS2) para o Port de PSP-3001

Extraia os assets diretamente dos arquivos originais da sua ISO legal de *Devil May Cry (USA — SLUS-20216)* usando:

```bash
python3 tools/extract_dmc1_ps2.py "/caminho/para/Devil May Cry (USA)/data" ./assets
```

Ou converta modelos OBJ/GLTF/GLB e texturas PNG exportados do Noesis/Blender diretamente (Python 3 puro, sem dependencias):

```bash
# Converter textura PNG -> .dmct (pow2 + paleta 4/8-bit + swizzle 16x8)
python3 tools/psp_tex_convert.py dante_diff.png -o assets/dante/dante_t00.dmct --format clut4 --max-size 128

# Converter modelo OBJ/GLTF/GLB + texturas -> .dmcm v3 (16B/vertice alinhados + .dmct)
python3 tools/psp_model_convert.py dante_pl00.glb -o assets/dante/dante.dmcm --vertex-format compact16 --tex-format clut8
```

Ou converta cenas diretamente dentro do Blender via `tools/dmc1_convert_psp.py`.

## Estrutura de Pastas em `assets/`

### 1. `assets/ui/` — Interface e Telas Originais (`Etc/*.tm2`)
- `assets/ui/capcom.dmct` — Splash Capcom (`Etc/capcom.tm2`)
- `assets/ui/title_bg.dmct` — Tela título oficial do DMC1 (`Etc/tle_u.tm2`)

### 2. `assets/dante/` — Dante e Equipamento (`Pld/pl00.pld`, `pw06.pwd`, `pw01.pws`)
- `assets/dante/dante.dmcm` — Malha 3D real do Dante (`Pld/pl00.pld`, 3.039 tris, submeshes de corpo/cabelo)
- `assets/dante/dante_skin.bin` — Pesos de *skinning* de 3 ossos por vértice (`DMCS` v1)
- `assets/dante/dante_anims.bin` — Clipes Hermite reais do PS2 (`DMCA` v1: Idle, Walk, Run, Combo1/2/3, Jump, Dodge)
- `assets/dante/dante_t00.dmct` .. `dante_t02.dmct` — Texturas `GU_PSM_T8` CLUT8 swizzled
- `assets/dante/sword.dmcm`, `gun.dmcm` e respectivas `.dmct` — Force Edge (`Pld/pw06.pwd`) e Ebony & Ivory (`Pld/pw01.pws`)

### 3. `assets/enemies/` — Inimigos (`Emd/em*.emd`)
- `assets/enemies/marionette.dmcm` + `mari_t00..06.dmct` — Marionette real (`Emd/em02.emd`, 1.117 tris, 7 submeshes)

### 4. `assets/rooms/` — Salas do Castelo e Câmeras (`Fsd/r*.fsd`)
- `assets/rooms/r000_hall/` — Hall Principal (`Fsd/r100.fsd`): `room.dmcm`, `r100_mallet_t*.dmct`, `room.cfg`
- `assets/rooms/r101_hall/` — Corredor / Sala seguinte (`Fsd/r101.fsd`): `room.dmcm`, `r101_hall_t*.dmct`, `room.cfg`

### 5. `assets/audio/` — Voz e Efeitos Sonoros (`Etc/first.dat`, `Etc/majin.se`)
WAV **PCM 16-bit, 44100 Hz estéreo** decodificados do SPU2 ADPCM:
- `dmc_title.wav` — Voz original `"Devil May Cry!"`
- `menu_move.wav`, `menu_ok.wav` — Cursor e confirmação de menu
- `sword.wav`, `gun.wav`, `hit.wav`, `dt.wav` — Efeitos de combate e Devil Trigger

### 6. Pastas Reservadas para Expansão da ISO PS2
- `assets/weapons/` — Armas extras (`Alastor`, `Ifrit`, `Sparda`, `Shotgun`, `Grenadegun`, `Nightmare-B` de `Pld/pw*.pw*`)
- `assets/animations/` — Animações extras de armas, cutscenes e inimigos (`pl*.bin`, `em*.bin`)
- `assets/bgm/` — Músicas em streaming extraídas de `data/ads/` (`BATTLE.XAG`, `EVENT.XAG`)
