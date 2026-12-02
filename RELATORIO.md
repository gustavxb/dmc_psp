# Relatório Técnico e Status Atual — Devil May Cry 1 PSP (`dmc_psp`)

## 1. Hardware Alvo e Restrições Garantidas (PSP-3001 / ARK-4)
- **CPU / Barramento:** `scePowerSetClockFrequency(333, 333, 166)` em [main.cpp](src/main.cpp).
- **RAM Principal (64 MB desbloqueados):** `PSP_HEAP_SIZE_KB(-1024)` em [main.cpp](src/main.cpp) combinado com `MEMSIZE 1` no `PARAM.SFO` ([CMakeLists.txt](CMakeLists.txt)).
- **Pool Estrito de 2 MB de VRAM (`eDRAM`):** gerenciado via `GuRenderer` com `VramPoolMark` e `restore_vram_texture_pool()`, liberando 100% da sala anterior antes de cutscenes ou trocas de sala, mantendo telas fullscreen (cards de missão, splash, *Mission Clear* e *Game Over*) e buffers FMV inteiramente na RAM de 64 MB (**0 bytes de VRAM**).
- **Controles Independentes do Botão `START`:** todas as telas, menus, cutscenes, cards de missão, portas e coleta de itens avançam/pulam/confirmam com **`X`** ou **`O`**; durante o gameplay e *Dante Showcase*, **`SELECT`** abre o menu de pausa e **`L1 + SELECT`** alterna a telemetria/zoom (com `START` mantido apenas como alias secundário).
- **Modo Standalone 100% no Memory Stick (`dist/DMC1_PSP/`):**
  - Todas as funções `open_asset_ro` em `src/` abrem caminhos relativos (`assets/...`) **primeiro** (direto de `ms0:/PSP/GAME/DMC1_PSP/`), usando `host0:/` apenas como fallback para PSPLink USB.
  - Artes XMB oficiais embutidas no `EBOOT.PBP` via `CMakeLists.txt` (`TITLE "Devil May Cry"`, `MEMSIZE 1`): `assets/xmb/ICON0.PNG` (**144×80 RGBA**) e `assets/xmb/PIC1.PNG` (**480×272 RGBA**), gerenciáveis por `tools/prepare_xmb_and_dist.py` (respeitando substituições manuais em `assets/xmb/`).
  - Pacote pronto para cópia em `dist/DMC1_PSP/` (`EBOOT.PBP` + `assets/` enxuta, sem `iso_raw/`, `extracted_preview/` ou arquivos temporários), com `dist/` bloqueado no `.gitignore`.

---

## 2. O Que Já Está Funcionando de Verdade no PSP-3001

### 2.1 Fluxo Completo de Telas, Cutscenes e Campanha (Missão 1)
1. **Boot & Menus Oficiais (`src/render/title_menu.*`):**
   - Splash `CAPCOM.TM2` -> Tela Título `TLE_U.TM2` com áudio original *"Devil May Cry!"* (`FIRST.DAT` Bank 9) -> Menu (`NEW GAME`, `DANTE SHOWCASE`, `ASSET STATUS`, `EXIT`).
   - Tela de resultados **Mission Clear** real (`STATUS/RESULT.ITM[0]` + tempo/Rank/Orbs) e tela real de **Game Over** (`ETC/DEAD.TM2` — *"You are Dead"* quando HP chega a 0).
2. **Cutscenes FMV & In-Engine (`src/cutscene/*`, `src/audio/cutscene_audio.*`):**
   - **Trilogia de Abertura Real extraída da ISO:**
     1. `sparda_prologue` (`S01_1.PSS` `00.0s–39.0s`);
     2. `trish_office` (`S01_1.PSS` `39.0s–63.9s`);
     3. `mallet_arrival` (`S0101_3.PSS` `29.67s`).
   - Decodificação MJPEG `480×272` (`.dmv` em RAM via `sceJpegDecodeMJpeg` / `libjpeg`) com **áudio `.wav` `44.1 kHz` estéreo PCM16 pré-carregado inteiro na RAM** antes do primeiro frame, eliminando engasgos/chiados de leitura no `usbhostfs`.
   - Cena in-engine `MarionetteAwaken` em `R11C.FSD` ao recolher a *Rusty Key* (panorâmica nas câmeras reais sem legendas inventadas).
3. **Card da Missão 1 & Continuidade Canônica (`STORY_MAP.md` + `src/story/mission.hpp`):**
   - Card oficial de `STATUS_U/MI_IMG_U.ITM` (*Mission 1: Curse of the Bloody Puppets*).
   - **Spawn inicial verdadeiro FORA do Castelo em `R121.FSD`** (`(+17.90, -7.06, +5.22)`), avançando pela ponte e rampa até os portões duplos `(-34.82, +1.60, +27.21)`.
   - **Grafo completo das 6 salas reais `.FSD` da Missão 1:**
     - `R121.FSD` (`r121_exterior` — Exterior do Castelo) ↔
     - `R100.FSD` (`r100_hall` — Salão Principal, selo vermelho de **45 Red Orbs** e porta azul da **Rusty Key**) ↔
     - `R101.FSD` (`r101_corridor` — Corredor Leste das Armaduras) ↔
     - `R103.FSD` (`r103_tower` — Torre da Escadaria Quebrada, subida ao 2º andar com **Wall Hike**) ↔
     - `R11C.FSD` (`r11c_bedroom` — Quarto Superior: **Rusty Key** em `(+7.49, 0.00, -3.70)` + emboscada inicial de **Marionettes** trancando a saída até derrotá-las) → retorno a `R100` →
     - `R11B.FSD` (`r11b_biplane` — Salão do Biplano: encontro final de Marionettes e porta norte `(+10.16, 0.00, -14.90)` que encerra a Missão 1).

### 2.2 Dante, Câmeras, Colisões, Combate, Áudio e HUD
- **Dante 3D Fiel (`PL00.PLD` + `PW06.PWD` + `PW01.PWS`):** 13.494 vértices (`4.498` triângulos) incluindo cabeça, cabelo, cinto/fivelas, saia do sobretudo (`sec[2]`), **Force Edge** (`432` tris) e **Ebony & Ivory** (`156` tris), 3 texturas nativas `256×256 PSMT8`, esqueleto de 28 ossos com *skinning* suave de 3 pesos, sombra circular suave e **animações reais corrigidas de `PL00.PLD[6]`** (`bone_id = cids[ci]` corrigindo o deslocamento *off-by-one* `ci - 2`, proteção contra overshoot de tangentes Hermite e interpolação pelo menor caminho angular em `[-π, +π]` eliminando os espasmos/"passinho").
- **Tela Clássica do Primeiro Red Orb (`AppScreen::FirstRedOrb`):** na primeira coleta de Red Orb da campanha, pausa o jogo e exibe a arte oficial combinada de `STATUS_U/SH_IMG_U.ITM[0]` + `STATUS/ITEM_BIG.ITM[2]` (`assets/ui/first_red_orb.dmct`, alocada na RAM de 64 MB = **0 bytes de VRAM**), fechável com `X` ou `O`.
- **Câmeras Fixas Originais PS2 (`src/camera/*`):** leitura direta de `sec[2]` dos `.FSD` com limite ampliado para `64` zonas por sala (carregando todas as **51/51** câmeras de `R100.FSD`), histerese anti-jitter (`0.14m`) e trava da base direcional estilo DMC1.
- **Colisões Reais de Piso e Paredes (`src/assets/room.*`):** amostragem triangular contínua de piso (`FloorTri`, ignorando plano oceânico profundo em `R121` e evitando salto falso entre andares em `R103`) + grade espacial 2D (`WallSeg`) com deslizamento e suporte a **Wall Hike / Kick Jump**.
- **Combate (`src/combat/*`):** combo de 3 golpes (`△ → △ → △`), *High Time*, *Stinger*, *Helm Breaker*, tiros terrestres/aéreos com sustentação (*juggle*), *Dodge Roll* frontal/lateral (`○` / `R1+lateral+×`), *Lock-On* (`R1`), *Devil Trigger* (`L1`), *Hitstop* (3–4 frames), *Style Rank* `D→S`, IA das **Marionettes (`EM02.EMD`)**, drops físicos de **Red Orbs** com atração magnética e **Rusty Key**.
- **HUD & Áudio In-Game Corrigido (`src/render/hud.*`, `src/audio/audio.*`):** HUD gótica extraída de `COCKPIT.T32` + `COCKPIT2.T32` (`128 KB` VRAM). O áudio in-game agora usa o **mesmo pipeline das cutscenes**: `44.1 kHz` estéreo PCM16, **double-buffer DMA alinhado em 64 bytes** com `sceKernelDcacheWritebackRange`, **pré-carregamento integral de todos os SFX e de ambas as BGMs (`EVENT.XAG` e `BATTLE.XAG`) na RAM de 64 MB** (zero I/O via `usbhostfs` na thread de áudio), normalização sem clipping (`clip = 0` validado em `extracted_preview/ingame_audio/`) e *soft-limiter* no mixer.

### 2.3 Diagnóstico das Correções Aplicadas
- **Causa raiz do áudio in-game ruim:** (1) streaming OGG via `usbhostfs` (`ov_read -> sceIoRead`) ocorrendo dentro da thread de áudio segurando `lock_audio()`, causando engasgos de buffer; (2) uso de buffer único na stack sem *double-buffering* DMA alinhado em 64 bytes; (3) picos de SFX (`~32762`) e BGM (`32768`) estourando o teto `±32767` na soma do mixer sem *headroom* nem *soft-limiter*.
- **Causa raiz do "passinho do romano" do Dante:** (1) erro *off-by-one* em `decode_ps2_anim_clip()` (`bone_id = ci - 2` em vez de `bone_id = cids[ci]`, aplicando a rotação de cada osso no osso anterior — p. ex. o ombro direito rodando a cabeça); (2) interpolação linear `lerpf()` em ângulos Euler em `sample_ps2_clip()` e `bone_rot_` sem menor caminho angular `[-π, +π]`; (3) seleção de clipes instáveis (`cid=5, 57, 65`) e overshoot de tangentes Hermite — corrigido para os clipes verificados `[1, 27, 3, 131, 193, 203, 67, 155]` com proteção angular.
- **Ajuste fino das Cutscenes:** corte de `S01_1.PSS` corrigido de `39.0s` para **`37.95s`** (centro exato do fade preto detectado via `blackdetect`), taxa ajustada para **`30/1` fps** nativo do `.PSS`, proporção 4:3 PS2 (`640×448`) preservada antes do crop letterbox para `480×272` sem esticar, e término imediato sem congelar no último frame.

---

## 3. Uso Atual de VRAM, FPS e Assets Reais da ISO Integrados

### 3.1 Orçamento Exato de VRAM (`2048.00 KB` disponíveis)
- **Alocação base residente no gameplay (`1232.00 KB`):**
  - Buffers de vídeo/profundidade (`fbp0 + fbp1 + zbp` `512×272×2`): `816.00 KB`
  - HUD (`assets/ui/hud_dmc1.dmct` `256×256` `GU_PSM_4444`): `128.00 KB`
  - Dante + Force Edge + Ebony & Ivory: `232.00 KB`
  - Marionette (`EM02.EMD`): `56.00 KB`
- **Total por sala da Missão 1:**

| Sala (`.FSD`) | Câmeras `sec[2]` | Texturas da Sala | VRAM Total | Folga Livre |
|---|---|---|---|---|
| `R121.FSD` (`r121_exterior`) | `8 / 8` | `172.00 KB` (17 tex) | **`1404.00 KB / 2048 KB`** | `644.00 KB` |
| `R100.FSD` (`r100_hall`) | `51 / 51` | `328.00 KB` (36 tex) | **`1560.00 KB / 2048 KB`** | `488.00 KB` |
| `R101.FSD` (`r101_corridor`) | `15 / 15` | `288.00 KB` (19 tex) | **`1520.00 KB / 2048 KB`** | `528.00 KB` |
| `R103.FSD` (`r103_tower`) | `8 / 8` | `352.00 KB` (22 tex) | **`1584.00 KB / 2048 KB`** | `464.00 KB` |
| `R11C.FSD` (`r11c_bedroom`) | `15 / 15` | `368.00 KB` (23 tex) | **`1600.00 KB / 2048 KB`** | `448.00 KB` |
| `R11B.FSD` (`r11b_biplane`) | `9 / 9` | `272.00 KB` (19 tex) | **`1504.00 KB / 2048 KB`** | `544.00 KB` |

- **FPS Esperado/Alvo:** `30–60 FPS` no PSP-3001 a `333 MHz` com frustum culling por submesh e vértices alinhados em 16 bytes.

### 3.2 Arquivos Reais da ISO Já Integrados
- **Vídeos:** `MOVIE/S01_1.PSS`, `MOVIE/S0101_3.PSS`
- **Telas UI / HUD:** `ETC/CAPCOM.TM2`, `ETC/TLE_U.TM2`, `ETC/DEAD.TM2`, `STATUS/RESULT.ITM`, `STATUS_U/MI_IMG_U.ITM` (23 cards), `STATUS/COCKPIT.T32`, `STATUS/COCKPIT2.T32`
- **Personagens / Armas / Inimigos:** `PLD/PL00.PLD`, `PLD/PW06.PWD`, `PLD/PW01.PWS`, `EMD/EM02.EMD`
- **Salas:** `FSD/R121.FSD`, `FSD/R100.FSD`, `FSD/R101.FSD`, `FSD/R103.FSD`, `FSD/R11C.FSD`, `FSD/R11B.FSD`
- **Áudio:** `ETC/FIRST.DAT`, `ETC/MAJIN.SE`, `ADS/EVENT.XAG`, `ADS/BATTLE.XAG`
- **Roteiro Completo:** [STORY_MAP.md](STORY_MAP.md) com todas as **23 missões** mapeadas contra os arquivos da ISO.

---

## 4. Bugs Conhecidos e Pendências Abertas
- **Missões 2 a 23 ainda não jogáveis:** possuem roteiro completo em [STORY_MAP.md](STORY_MAP.md) e cards `mission_02..23.dmct` prontos, porém suas salas `.FSD`, inimigos adicionais e chefes ainda não foram extraídos (`playable = false` retorna ao título após exibir o card).
- **Animações das Marionettes (`EM02.EMD`) e golpes:** as Marionettes usam malha e texturas originais do PS2, mas movimentação/ataques/hitstun ainda usam poses procedurais em código; no Dante, apenas o ciclo Idle (`PL00.PLD[6]` clipe `65`) foi decodificado até o momento, enquanto corrida e golpes usam poses FK por estado.
- **Modelos 3D dedicados de orbes e chave:** as coordenadas vêm de `sec[3]` dos `.FSD`, mas Red Orbs e a *Rusty Key* ainda são renderizados com geometria simples (`LineVertex`) em vez dos modelos originais de item do PS2.
- **Persistência / Savegame & Menus de Upgrades:** sem salvamento em Memory Stick (`sceUtilitySavedata`) ou tela de *Divinity Statue*.

---

## 5. Próximo Passo Exato para a Próxima Sessão
- **Implementar a Missão 2 completa (*Judge of Death*) seguindo o [STORY_MAP.md](STORY_MAP.md):**
  1. Extrair as salas reais `R108.FSD` (Corredor dos Anjos / Catedral), `R10F.FSD` (Biblioteca) e `R111.FSD` (Sala de Pinturas / Estúdio);
  2. Extrair a espada **Alastor (`PW09.PWD` / `PL01.PLD`)**, a **Shotgun (`PW03.PWS`)** e o inimigo **Sin Scissors (`EM04.EMD`)**;
  3. Conectar a saída norte da Missão 1 (`R11B`) à Missão 2 em `R108`, adicionando a cena de aquisição da Alastor, coleta da segunda *Rusty Key* e do *Staff of Judgement*, e o desbloqueio do altar *Judge of Death*.
