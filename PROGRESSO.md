# Progresso do Desenvolvimento — Devil May Cry 1 PSP (`dmc_psp`)

## Marco Atual: Continuidade Canônica 100% Real (23 Missões Mapeadas + Missão 1 Completa do Exterior do Castelo)

### 1. Mapeamento Histórico Completo (`STORY_MAP.md`)
- Documentação canônica das **23 missões (Missão 1 a 23)** do *Devil May Cry 1* (PS2 `SLUS-20216`) cruzada com todos os arquivos reais da ISO (`FSD/*.FSD`, `MOVIE/*.PSS`, `EMD/*.EMD`, `PLD/P*.PLD/PWD/PWS`, `STATUS_U/MI_IMG_U.ITM`, `STATUS/RESULT.ITM`, `ETC/DEAD.TM2`, `ADS/EVENT.XAG` e `ADS/BATTLE.XAG`).

### 2. Fluxo Canônico da Missão 1 (*Curse of the Bloody Puppets*)
1. **Tela Título / New Game (`X` ou `O`):** nunca depende exclusivamente do botão `START` (pausa durante gameplay acessível via **`SELECT`**; debug overlay via `L1 + SELECT`).
2. **Trilogia de Cutscenes FMV Reais da ISO (`.dmv` + `.wav` 44.1 kHz PCM16 pré-carregado na RAM):**
   - `sparda_prologue` (`S01_1.PSS` `00.0s..39.0s`);
   - `trish_office` (`S01_1.PSS` `39.0s..63.9s`);
   - `mallet_arrival` (`S0101_3.PSS` `29.67s`, chegada à Ilha Mallet / Castelo).
3. **Card Oficial de Missão 1 (`STATUS_U/MI_IMG_U.ITM` -> `mission_01.dmct` em RAM).**
4. **Spawn Inicial Fiel FORA do Castelo (`R121.FSD`):**
   - Spawn exato da transição `R002.FSD -> R121.FSD`: `(+17.90, -7.06, +5.22)`, `yaw = -1.50` olhando para a ponte e rampa até os portões duplos do castelo (`(-34.82, +1.60, +27.21)`), sem inimigos inventados e com Red Orbs reais distribuídos pelo trajeto.
5. **Grafo Completo de 6 Salas Reais `.FSD` da Missão 1 (com câmeras `sec[2]` e portas/gatilhos `sec[3]`):**
   - `Room 0`: `R121.FSD` (`r121_exterior`) — 8 câmeras PS2, **172.00 KB** de texturas de sala (**1404.00 KB / 2048 KB VRAM total**).
   - `Room 1`: `R100.FSD` (`r100_hall` — Salão Principal) — todas as **51/51** câmeras PS2 (`kMaxZones = 64`), selo vermelho de **45 Red Orbs** na porta leste (`(+0.10, 0.00, +17.90)`) e porta azul exigindo **Rusty Key** (`(+15.98, 0.00, +10.47)`), totalizando **1560.00 KB / 2048 KB VRAM**.
   - `Room 2`: `R101.FSD` (`r101_corridor` — Corredor Leste das Armaduras) — 15 câmeras PS2, **1520.00 KB / 2048 KB VRAM**.
   - `Room 3`: `R103.FSD` (`r103_tower` — Torre da Escadaria Quebrada) — 8 câmeras PS2, suporte a **Wall Hike / Kick Jump**, **1584.00 KB / 2048 KB VRAM**.
   - `Room 4`: `R11C.FSD` (`r11c_bedroom` — Quarto Superior) — 15 câmeras PS2, coleta da **Rusty Key** na estátua (`(+7.49, 0.00, -3.70)`), panorâmica `MarionetteAwaken` + emboscada inicial de Marionettes (`EM02.EMD`) trancando a saída até serem derrotadas, **1600.00 KB / 2048 KB VRAM** (pico máximo na Missão 1).
   - `Room 5`: `R11B.FSD` (`r11b_biplane` — Salão do Biplano) — 9 câmeras PS2, encontro final de Marionettes e porta final `(+10.16, 0.00, -14.90)` abrindo a tela real **Mission Clear** (`STATUS/RESULT.ITM`), **1504.00 KB / 2048 KB VRAM**.

### 3. Áudio, Combate e Telas Reais Extras
- **BGM Dinâmica PS2 (`ADS/EVENT.XAG` e `ADS/BATTLE.XAG`):** decodificadas de VAG ADPCM estéreo (`44.1 kHz`) para `.ogg` (`bgm_hall.ogg` e `bgm_battle.ogg`) com alternância automática ao entrar/sair de combate.
- **Red Orbs Físicos & Rusty Key:** coleta magnética e drops físicos ao derrotar Marionettes com persistência por sala na missão.
- **Game Over Real (`ETC/DEAD.TM2`) & Mission Clear (`STATUS/RESULT.ITM`):** remoção do auto-heal no HP zero e telas carregadas nos 64 MB de RAM (`0 bytes` de VRAM).
- **Dante PS2 Completo (`PL00.PLD` + `PW06.PWD` + `PW01.PWS`):** 4.498 triângulos, 28 ossos com 3 pesos, clipe real Idle upright e sombras circulares suaves.

### 4. Status de Compilação e Controle de Versão
- Build limpo em `/home/gustavo_bispo/projetos/dmc_psp/build` via `psp-cmake .. && make -j4`: **0 erros e 0 warnings** (`dmc_psp.prx` + `EBOOT.PBP`).
- `.gitignore` atualizado (`!assets/rooms/**/room.cfg`), excluindo ISOs, `iso_raw/`, `build/`, `extracted_preview/` e binários pesados do GitHub.
