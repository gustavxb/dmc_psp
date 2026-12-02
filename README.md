<p align="center">
  <img src="docs/cover_dmc1.jpg" alt="Devil May Cry 1 PSP-3001 Port Cover" width="640" />
</p>

<h1 align="center">Devil May Cry 1 — PSP-3001 Port / Engine (C++17)</h1>

<p align="center">
  <strong><a href="#português">🇧🇷 Português</a></strong> &nbsp;|&nbsp;
  <strong><a href="#english">🇺🇸 English</a></strong>
</p>

<p align="center">
  Native C++17 / <code>libgu</code> / <code>libgum</code> / <code>pspaudio</code> reimplementation &amp; PS2 asset loader targeting real <strong>PSP-3001 (ARK-4, 333/166 MHz, 64 MB RAM, 2 MB VRAM)</strong>.
</p>

<p align="center">
  <img src="docs/title_screen_psp3001.jpg" alt="DMC1 Title Screen on PSP-3001" width="300" />
  &nbsp;
  <img src="docs/dante_psp3001.jpg" alt="Real PS2 Dante 3D Model running on PSP-3001" width="300" />
</p>

---

<a id="português"></a>
## 🇧🇷 Português

### Visão Geral
Este projeto é uma **recriação / port nativo em C++17 do _Devil May Cry 1_ (PS2, `SLUS-20216`) para o PlayStation Portable (PSP-3001 com ARK-4)**, construído diretamente sobre `pspdev`, `pspsdk`, `libgu`, `libgum` e `pspaudio`.

Em vez de criar um jogo genérico do zero, o foco é **extrair, converter e renderizar os assets reais da cópia original de PS2 do próprio usuário** — modelos 3D (`.PLD`/`.FSD`/`.MD`), texturas `TIM2` e `.T32` (com *unswizzle* do GS do PS2 e *re-swizzle* `16×8` nativo do GE do PSP), câmeras fixas por volume e áudios SPU2 ADPCM (`.VAG` em `first.dat`) — respeitando rigorosamente o hardware real do PSP-3001 (**64 MB de RAM** via `MEMSIZE=1` + `PSP_HEAP_SIZE_KB(-1024)` e **2 MB de eDRAM/VRAM**).

> **Aviso Legal:** Este repositório **não contém nenhum arquivo, modelo, textura ou áudio com direitos autorais da Capcom**. Apenas o código-fonte do motor em C++17 e as ferramentas de extração/conversão estão versionados. Você precisa fornecer a sua própria cópia legal de *Devil May Cry (USA — SLUS-20216)* para extrair os assets localmente.

---

### O que já está funcionando em hardware real (PSP-3001)
- [x] **Build CMake + `pspdev` (WSL2 Ubuntu)** gerando `dmc_psp.prx` (PSPLink USB) e `EBOOT.PBP` (`MEMSIZE=1` para desbloqueio dos 64 MB de RAM no PSP-3001/ARK-4).
- [x] **Pipeline `libgu` / `libgum` otimizado para 2 MB de VRAM**: double buffering em `GU_PSM_5650` (`480×272`, buffer width `512`) + depth buffer 16-bit (`816 KB` totais, restando `~1,20 MB` livres em VRAM para texturas `GU_PSM_T8` CLUT8 swizzled, com *fallback* automático para a RAM de 64 MB).
- [x] **Extrator nativo em Python (`tools/extract_dmc1_ps2.py`)** direto dos arquivos do PS2:
  - Decodifica **`Etc/tle_u.tm2`** e **`Etc/capcom.tm2`** (TIM2 → `.dmct` `GU_PSM_5650` swizzled) exibindo a **tela título original do DMC1** em tela cheia no PSP-3001.
  - Decodifica **áudio Sony PS2 SPU2 ADPCM (`Etc/first.dat`)** para WAV 44.1 kHz estéreo (`dmc_title.wav`, `menu_move.wav`, `menu_ok.wav`) reproduzido via `pspaudio`.
  - Extrai o **modelo 3D real do Dante (`Pld/pl00.pld`, 2.729 tris)** + suas **3 texturas `256×256` CLUT8** com *unswizzle* exato de páginas `PSMT8` (`128×64` *Row-Major*) e CLUT `CSM1`.
  - Extrai a **sala 3D real `Fsd/r002.fsd` (32.650 tris, 30 submeshes)** com *vertex lighting* original do PS2, *winding* `GU_CW` verificado contra normais (com `GU_CULL_FACE` em hardware) e **33 texturas CLUT8**.
- [x] **Motor de salas data-driven (`room.cfg`)** com câmeras fixas por volume (`AABB`), movimentação relativa à câmera (com continuidade de direção ao cruzar cortes de câmera), controle analógico + D-Pad com deadzone radial, tela título, menu principal, pausa (`START`) e painel **`ASSET STATUS`** com recarregamento ao vivo via `host0:/` (`△`).

---

### O que ainda precisa ser feito (Roadmap)
- [ ] **Esqueleto e Animações reais do Dante (`pl00.pld[06]`):** decodificar os keyframes de ossos (andar, correr, esquivar, combos de Force Edge/Alastor, Stinger, High Time, pulo, Air Shoot e Devil Trigger) com *skinning* otimizado na VFPU do PSP.
- [ ] **Armas reais (`Pld/pw01.pws` .. `pw0a.pwd`):** extrair e acoplar Force Edge, Alastor, Ebony & Ivory e Shotgun aos ossos das mãos/costas do Dante.
- [ ] **Câmeras fixas e colisões nativas dos `.FSD`:** ler automaticamente as tabelas oficiais de câmeras (`rXXX.fsd[03]`), volumes de gatilho (`[04]`), malha de colisão de piso/paredes e portais de transição entre salas.
- [ ] **Inimigos reais (`Emd/em00.emd` — Marionettes e chefes):** extrair malhas, texturas, animações e implementar a IA + hitboxes + Lock-On (`R`) + medidor **Stylish (`D → S`)** e Red Orbs.
- [ ] **HUD oficial do PS2 (`Etc/efflife.t32`, `opmoji_u.t32`):** renderizar barra de vida, runas de Devil Trigger, letras de Rank e telas de Missão usando as texturas originais extraídas.
- [ ] **Otimização de geometria das salas para 60 FPS estáveis no PSP-3001:** *frustum culling* por submesh/chunk da sala e otimização de tri-strips no GE para salas acima de 30k triângulos.
- [ ] **Streaming de músicas (`data/ads/BATTLE.XAG` / `EVENT.XAG`):** decodificação em streaming de BGM (ex: *Public Enemy*) sem estourar a RAM.
- [ ] **Fluxo completo da Missão 1:** telas de *Mission Start / Clear*, coleta de Red Orbs, portas interativas e progressão entre salas do Castelo de Mallet.

---

### Estrutura do Projeto
```text
dmc_psp/
├── CMakeLists.txt               # Build PSP (dmc_psp.prx + EBOOT.PBP com MEMSIZE=1)
├── docs/                        # Fotos de teste em hardware real (PSP-3001)
├── tools/
│   ├── extract_dmc1_ps2.py      # Extrator direto dos arquivos do DMC1 (PS2) -> .dmcm/.dmct/.wav
│   ├── psp_model_convert.py     # Conversor standalone OBJ/GLTF/GLB -> .dmcm v3 (16B alinhado) + .dmct
│   ├── psp_tex_convert.py       # Conversor standalone PNG -> .dmct (pow2, CLUT4/CLUT8, swizzle 16x8)
│   └── dmc1_convert_psp.py      # Conversor alternativo via Blender (FBX/OBJ/GLTF -> .dmcm/.dmct)
├── assets/
│   ├── README_ASSETS.md         # Guia dos assets extraidos da ISO do PS2
│   ├── ui/                      # title_bg.dmct, capcom.dmct (extraidos localmente)
│   ├── dante/                   # dante.dmcm, dante_skin.bin, dante_anims.bin, sword/gun, dante_tXX.dmct
│   ├── enemies/                 # marionette.dmcm + mari_tXX.dmct (extraidos localmente)
│   ├── rooms/                   # r000_hall/ (r100.fsd) e r101_hall/ (r101.fsd) + room.cfg
│   ├── audio/                   # dmc_title.wav, menu_*.wav, sword.wav, gun.wav, hit.wav, dt.wav
│   ├── weapons/                 # Pasta para armas adicionais (Pld/pw*.pw*)
│   ├── animations/              # Pasta para animacoes adicionais
│   └── bgm/                     # Pasta para musicas em streaming (data/ads/)
└── src/
    ├── main.cpp                 # Boot PSP-3001 (333/166 MHz), loop principal e hot-reload
    ├── core/                    # types.hpp, input (analogico + D-Pad)
    ├── render/                  # gu_renderer (libgu/libgum), font, hud, title_menu
    ├── assets/                  # model (.dmcm v2), texture (.dmct CLUT8/5650), room (parser room.cfg)
    ├── camera/                  # camera fixa por volume AABB e continuidade de direcao
    ├── player/                  # dante (rig 3 ossos, clipes PS2, Force Edge, Ebony & Ivory)
    ├── combat/                  # combat (Marionettes, Lock-On, tracadores, StyleTracker D->S, Red Orbs)
    └── audio/                   # audio (mixer WAV estereo via pspaudio)
```

---

### Como Compilar e Rodar (WSL2 + PSP-3001 / PPSSPP)

1. **Extrair os assets da sua cópia legal do DMC1 (PS2):**
   Extraia a pasta `data/` da sua ISO (`SLUS-20216`) e execute:
   ```bash
   python3 tools/extract_dmc1_ps2.py "/caminho/para/Devil May Cry (USA)/data" ./assets
   ```

2. **Compilar no WSL2 (Ubuntu) com `pspdev`:**
   ```bash
   export PSPDEV="$HOME/pspdev"
   export PATH="$PATH:$PSPDEV/bin"
   mkdir -p build && cd build
   psp-cmake ..
   make -j4
   ```

3. **Testar no PSP-3001 via PSPLink USB (Windows):**
   - Copie `build/dmc_psp.prx` e a pasta `assets/` para a pasta do `usbhostfs_pc.exe` (o `CMakeLists.txt` já automatiza isso se `PSPLINK_DEPLOY_DIR` estiver definido).
   - Rode `usbhostfs_pc.exe` e, no `pspsh.exe`:
     ```text
     reset
     ./dmc_psp.prx
     ```
   - **PPSSPP:** abra `build/EBOOT.PBP` (com `assets/` na mesma pasta e modelo configurado como **PSP-2000/3000**).
   - **Modo ISO / CSO (arquivo único em `ms0:/ISO/`):**
     ```bash
     python3 tools/build_iso.py --cso
     ```
     Gera `dist/DMC1_PSP.iso` e `dist/DMC1_PSP.cso` (com `PARAM.SFO` `MEMSIZE=1`, `ICON0`/`PIC1`/`SND0` e leitura nativa via `disc0:/PSP_GAME/USRDIR/`). Copie o `.iso` ou `.cso` para `ms0:/ISO/` no PSP ou abra diretamente no PPSSPP.

---

<a id="english"></a>
## 🇺🇸 English

### Overview
This project is a **native C++17 port / engine reimplementation of _Devil May Cry 1_ (PS2, `SLUS-20216`) for the PlayStation Portable (PSP-3001 running ARK-4)**, built directly on `pspdev`, `pspsdk`, `libgu`, `libgum`, and `pspaudio`.

Rather than creating a generic clone from scratch, the engine is designed to **extract, convert, and render authentic assets from the user's own PS2 copy of DMC1** — 3D meshes (`.PLD`/`.FSD`/`.MD`), `TIM2` and `.T32` textures (PS2 GS unswizzled and re-swizzled into native PSP GE `16×8` tiles), fixed camera zones, and SPU2 ADPCM audio (`first.dat`) — strictly engineered around real PSP-3001 hardware limits (**64 MB RAM** unlocked via `MEMSIZE=1` + `PSP_HEAP_SIZE_KB(-1024)` and **2 MB eDRAM/VRAM**).

> **Legal Notice:** This repository **does not contain any copyrighted Capcom game assets** (models, textures, audio, or binaries). Only the C++17 engine source code and extraction/conversion tools are included. You must supply your own legal copy of *Devil May Cry (USA — SLUS-20216)* to extract assets locally.

---

### What's Already Working on Real Hardware (PSP-3001)
- [x] **CMake + `pspdev` toolchain (WSL2 Ubuntu)** building both `dmc_psp.prx` (PSPLink USB) and `EBOOT.PBP` (`MEMSIZE=1` enabling 64 MB user RAM on PSP-3001/ARK-4).
- [x] **2 MB VRAM-aware `libgu` / `libgum` renderer**: `GU_PSM_5650` double buffering (`480×272`, `512` stride) + 16-bit Z-buffer (`816 KB` total, leaving `~1.20 MB` of fast eDRAM for swizzled `GU_PSM_T8` CLUT8 textures, with automatic fallback to 64 MB main RAM).
- [x] **Native Python PS2 extractor (`tools/extract_dmc1_ps2.py`)**:
  - Converts **`Etc/tle_u.tm2`** & **`Etc/capcom.tm2`** (TIM2 → swizzled `GU_PSM_5650` `.dmct`) rendering the **authentic PS2 Title Screen** full-screen on the PSP-3001 LCD.
  - Decodes **Sony PS2 SPU2 ADPCM (`Etc/first.dat`)** into 44.1 kHz stereo WAVs (`dmc_title.wav`, `menu_move.wav`, `menu_ok.wav`) played via `pspaudio`.
  - Extracts **real 3D Dante (`Pld/pl00.pld`, 2,729 tris)** + his **3 original `256×256` CLUT8 textures** using exact PS2 GS `PSMT8` `128×64` Row-Major page unswizzling and `CSM1` CLUT decoding.
  - Extracts **real 3D Castle Room `Fsd/r002.fsd` (32,650 tris, 30 submeshes)** with authentic pre-baked PS2 vertex lighting, normal-verified `GU_CW` winding (hardware `GU_CULL_FACE`), and **33 CLUT8 textures**.
- [x] **Data-driven room loader (`room.cfg`)** with fixed AABB camera zones, camera-relative movement (with classic DMC1 stick-hold continuity across camera cuts), analog + D-Pad input with radial deadzone, Title/Main/Pause menus, and a live **`ASSET STATUS`** diagnostic screen supporting `host0:/` hot-reload (`△`).

---

### Roadmap / Remaining Work
- [ ] **Dante's real skeleton & animations (`pl00.pld[06]`):** decode bone keyframes (walk, run, dodge, Force Edge/Alastor combos, Stinger, High Time, jump, Air Shoot, Devil Trigger) with VFPU-accelerated skinning.
- [ ] **Authentic weapons (`Pld/pw01.pws` .. `pw0a.pwd`):** extract and attach Force Edge, Alastor, Ebony & Ivory, and Shotgun to Dante's hand/back bones.
- [ ] **Native `.FSD` fixed cameras & collisions:** directly parse original PS2 camera tables (`rXXX.fsd[03]`), trigger volumes (`[04]`), floor/wall collision meshes, and room-to-room door portals.
- [ ] **Real enemies (`Emd/em00.emd` — Marionettes & bosses):** extract enemy meshes/textures/animations and implement combat AI, hitboxes, Lock-On (`R`), **Stylish Rank (`D → S`)**, and Red Orbs.
- [ ] **Authentic PS2 HUD (`Etc/efflife.t32`, `opmoji_u.t32`):** render vitality bar, Devil Trigger runes, Style Rank glyphs, and Mission Start/Clear cards using extracted PS2 textures.
- [ ] **Room geometry optimization for locked 60 FPS on PSP-3001:** per-chunk frustum culling and native GE triangle-strip submission for rooms above 30k triangles.
- [ ] **Streaming BGM (`data/ads/BATTLE.XAG` / `EVENT.XAG`):** stream PS2 ADPCM combat/ambient tracks (*Public Enemy*, etc.) from storage without bloating RAM.
- [ ] **Full Mission 1 playable slice:** Mission Start/Clear flow, Red Orb pickups, interactive castle doors, and multi-room progression across Mallet Island.

---

### How to Build & Run (WSL2 + PSP-3001 / PPSSPP)

1. **Extract assets from your legal PS2 copy of DMC1:**
   Extract the `data/` folder from your `SLUS-20216` ISO and run:
   ```bash
   python3 tools/extract_dmc1_ps2.py "/path/to/Devil May Cry (USA)/data" ./assets
   ```

2. **Build inside WSL2 (Ubuntu) with `pspdev`:**
   ```bash
   export PSPDEV="$HOME/pspdev"
   export PATH="$PATH:$PSPDEV/bin"
   mkdir -p build && cd build
   psp-cmake ..
   make -j4
   ```

3. **Run on real PSP-3001 via PSPLink USB (Windows):**
   - Place `build/dmc_psp.prx` and the `assets/` folder in your `usbhostfs_pc.exe` directory (automated by `CMakeLists.txt` when `PSPLINK_DEPLOY_DIR` is set).
   - Start `usbhostfs_pc.exe`, then in `pspsh.exe`:
     ```text
     reset
     ./dmc_psp.prx
     ```
   - **PPSSPP:** load `build/EBOOT.PBP` (with `assets/` alongside it and PSP Model set to **PSP-2000/3000**).
