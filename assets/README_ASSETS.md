# Assets Reais do Devil May Cry 1 (PS2) para o Port de PSP-3001

Coloque nesta estrutura os arquivos convertidos da sua ISO do DMC1 (PS2) usando
Noesis + PSound/vgmstream + `tools/dmc1_convert_psp.py`.

## Caminhos esperados pelo motor (carregados automaticamente via `host0:/` no PSPLink ou `ms0:/`)

### 1. Dante (`assets/dante/`)
- `assets/dante/dante.dmcm` — Malha real do Dante (`PL00` extraido da ISO do DMC1 e convertido)
- `assets/dante/sword.dmcm` — Malha da Force Edge / Alastor (opcional, se separada)
- `assets/dante/*.dmct` — Texturas CLUT8 (`GU_PSM_T8`) ou `GU_PSM_5650` swizzled referenciadas pelo `.dmcm`

### 2. Inimigos (`assets/enemies/`)
- `assets/enemies/marionette.dmcm` + `*.dmct` — Malha/texturas reais da Marionette (`EM00`)

### 3. Salas do Castelo (`assets/rooms/r000_hall/`)
- `assets/rooms/r000_hall/room.dmcm` — Geometria real da sala extraida do DMC1 (ex: Main Hall)
- `assets/rooms/r000_hall/*.dmct` — Texturas swizzled da sala (recomendado: `GU_PSM_T8` CLUT8 para economizar VRAM)
- `assets/rooms/r000_hall/room.cfg` — Cameras fixas, volumes de gatilho, limites, neblina e luzes

### 4. Audios reais extraidos de `.ADS` / `.STR` (`assets/audio/`)
Converta para WAV **PCM 16-bit, 44100 Hz ou 22050 Hz, mono ou estereo**:
- `assets/audio/dmc_title.wav` — Voz original `"Devil May Cry!"` do menu titulo
- `assets/audio/menu_move.wav` — Cursor do menu do DMC1
- `assets/audio/menu_ok.wav` — Confirmacao de menu do DMC1
- `assets/audio/sword.wav` — Corte da Force Edge / Alastor
- `assets/audio/gun.wav` — Disparo de Ebony & Ivory
- `assets/audio/bgm_hall.wav` — Musica ambiente da sala (loop)
