# Relatório Técnico — Devil May Cry 1 PSP-3001 Port / Engine (`dmc_psp`)

## 1. Resumo Geral e Alvo de Hardware
O **`dmc_psp`** é um motor nativo em **C++17** baseado no **PSPSDK** (`libgu`, `libgum`, `pspaudio`, `pspctrl`, `psppower`, `psprtc`, `libvorbisidec`/`libogg`) criado para recriar fielmente o **_Devil May Cry 1_ (PS2 — USA `SLUS-20216`)** no hardware real do **PSP-3001 com CFW ARK-4**, utilizando prioritariamente os assets reais extraídos da ISO original do usuário.

Configuração de hardware garantida no código ([src/main.cpp](src/main.cpp) e [CMakeLists.txt](CMakeLists.txt)):
- **CPU / Bus Clock:** `scePowerSetClockFrequency(333, 333, 166)` (333 MHz CPU/GE, 166 MHz barramento).
- **Memória RAM (64 MB desbloqueados no PSP-3001):** `PSP_HEAP_SIZE_KB(-1024)` combinado com `MEMSIZE 1` no `PARAM.SFO` (`create_pbp_file`).
- **eDRAM / VRAM (2 MB estritamente controlados):**
  - `fbp0` (`GU_PSM_5650`, `512×272×2` = `272 KB`)
  - `fbp1` (`GU_PSM_5650`, `512×272×2` = `272 KB`)
  - `zbp` (Depth 16-bit, `512×272×2` = `272 KB`)
  - Textura interna de fallback gótica `32×32` `GU_PSM_T4` swizzled (`512 B`)
  - Saldo aproximado de **`1.23 MB` livres em eDRAM** para texturas, com *fallback* automático alinhado em 16 bytes na RAM principal de 64 MB quando o pool de VRAM enche.

---

## 2. Arquitetura de Pastas e Módulos

```text
dmc_psp/
├── CMakeLists.txt                  # Build C++17 (-Wall -Wextra -Wshadow), MEMSIZE 1, BUILD_PRX + sync PSPLink
├── RELATORIO.md                    # Este relatório técnico
├── README.md                       # Documentação bilíngue (PT-BR / EN) com screenshots em hardware real
├── tools/
│   ├── extract_dmc1_ps2.py         # Extrator nativo direto dos arquivos do DMC1 (PS2 -> PSP)
│   ├── psp_tex_convert.py          # Conversor standalone PNG -> .dmct (pow2, CLUT4/8, swizzle 16x8)
│   ├── psp_model_convert.py        # Conversor standalone OBJ/GLTF/GLB -> .dmcm v3 (16B alinhado) + .dmct
│   └── dmc1_convert_psp.py         # Conversor alternativo dentro do Blender
├── assets/                         # Pastas estruturadas para assets locais extraídos (ignorados no Git)
│   ├── ui/                         # capcom.dmct, title_bg.dmct
│   ├── dante/                      # dante.dmcm, dante_skin.bin, dante_anims.bin, sword/gun, dante_tXX.dmct
│   ├── enemies/                    # marionette.dmcm + mari_tXX.dmct
│   ├── rooms/                      # r000_hall/ (r100.fsd) e r101_hall/ (r101.fsd) + room.cfg
│   ├── audio/                      # SFX em WAV/OGG (dmc_title, menu_move, menu_ok, sword, gun, hit, dt)
│   ├── bgm/                        # Streaming BGM .ogg ou loop .wav (bgm_hall)
│   ├── weapons/                    # Expansão para novas armas (Pld/pw*.pw*)
│   └── animations/                 # Expansão para animações adicionais
└── src/
    ├── main.cpp                    # Boot 333/166MHz, 64MB heap, loop principal, hot-reload e transições
    ├── core/                       # types.hpp (matemática/cores ABGR8888), input (.cpp/.hpp deadzone radial + D-Pad)
    ├── render/                     # gu_renderer (VRAM pool, lighting/fog, fallbacks), font, hud, title_menu
    ├── assets/                     # model (DMCM v2 + v3 Compact16), texture (DMCT T4/T8/5650/4444), room (room.cfg + portas)
    ├── camera/                     # camera fixa por zonas AABB, histerese, tracking suave e trava de direção PS2
    ├── player/                     # dante (rig 28 ossos LBS 3 pesos, locomotiva, esquivas, Devil Trigger L1)
    ├── combat/                     # combat (Marionettes, LockOnSystem R1, Hitbox/Hurtbox 3D) e combat_fsm (combos/hitstop)
    └── audio/                      # audio (pspaudio 44.1kHz estéreo + Tremor libvorbisidec WAV/OGG + streaming BGM)
```

---

## 3. Pipeline de Conversão de Assets do DMC1

1. **Extração Direta Nativa (`tools/extract_dmc1_ps2.py`):**
   - Decodifica telas `TIM2` (`Etc/capcom.tm2`, `Etc/tle_u.tm2`) para `.dmct` `GU_PSM_5650` swizzled.
   - Decodifica áudios SPU2 ADPCM (`Etc/first.dat`, `Etc/majin.se`) para WAV 44.1 kHz estéreo.
   - Extrai Dante (`Pld/pl00.pld` + `dante_skin.bin` 3 ossos/vértice + `dante_anims.bin` clipes Hermite), armas (`pw06.pwd` Force Edge, `pw01.pws` Ebony & Ivory), inimigo Marionette (`Emd/em02.emd`) e salas (`Fsd/r100.fsd`, `Fsd/r101.fsd`) com *unswizzle* `PSMT8`/`PSMT4`, `CSM1` CLUT e *re-swizzle* GE `16×8`.
2. **Conversores Standalone Python 3 Puro (`tools/psp_tex_convert.py` e `tools/psp_model_convert.py`):**
   - **Texturas (`.dmct`):** decoder PNG em Python puro, redimensionamento bilinear para potências de 2 (`16..512`), quantização Median-Cut para paleta indexada **4-bit (`GU_PSM_T4`, 16 cores, 0.5 B/px)** ou **8-bit (`GU_PSM_T8`, 256 cores, 1 B/px)** preservando *alpha cutout* no índice 0, além de `5650`/`4444` e swizzle `16×8` bytes.
   - **Modelos 3D (`.dmcm v3`):** importa `.obj`/`.mtl` e `.gltf`/`.glb` (com transformações de nós e PNGs embutidos), gerando cabeçalho de 80 bytes, descritores de submesh de 48 bytes e payload alinhado em 16 bytes no formato compacto **`CompactVertex16` (16 bytes/vértice: UV 16-bit + Color 4444 + Normal 8-bit + XYZ 16-bit)** ou `Float36` (`36 bytes/vértice`).

---

## 4. Mecânicas Implementadas

- **Câmeras Fixas e Continuidade (`src/camera/`):** zonas AABB no chão com prioridade para sub-zonas menores (aninhadas) + histerese anti-oscilação (`0.14m`), câmera fixa com leve *tracking* amortecido no tronco do Dante e trava da base direcional durante cortes de câmera enquanto o direcional/analógico é segurado.
- **Movimentação do Dante (`src/player/`):** caminhada (`Walk`), corrida (`Run`) e controle aéreo orientados pela câmera ativa, pulo com *coyote time* (`0.08s`) e *jump buffer* (`0.10s`), rolamento frontal livre (`○`) e rolamento lateral travado (`R1 + Lateral + ×/○`) sem artefato de giro reverso.
- **Combate Fiel ao DMC1 (`src/combat/combat_fsm.*`):**
  - Combo de 3 cortes (`△ → △ → △`) com `CombatInputBuffer` ativo inclusive durante o congelamento de impacto.
  - **High Time** (`R1 + Trás + △`, com elevação aérea ao segurar `△`), **Stinger** (`R1 + Frente + △`), **Helm Breaker** (`△` no ar com choque no chão) e **Ebony & Ivory no ar** (`□` no ar com flutuação característica a cada disparo).
  - **Hitstop (`HitstopController`):** congelamento de **3 frames** em cortes leves e **4 frames** em finalizadores/pesados + micro-tremor de câmera.
- **Inimigo Base (Marionette) & Lock-On (`src/combat/combat.*`):** IA completa (`Chase`, `Windup`, `Attack` direcional, `Hitstun`, `Launched` com redução de gravidade para *juggle* com combos e tiros, `Dead`), `LockOnSystem` segurando `R1` com anel no chão + retícula 3D no tronco, e separação física Dante ↔ Marionette respeitando altura de pulo.
- **Renderização, HUD 2D, Devil Trigger e Áudio:**
  - `GuRenderer` com iluminação sombria de 3 luzes (`GU_SEPARATE_SPECULAR_COLOR`), *flicker* de tocha, `GU_FOG`, culling de frustum por esfera e fallbacks automáticos caso falte `.dmcm` ou `.dmct`.
  - **HUD 2D:** barra de vida com trilha vermelha de dano recente, 5 runas de DT com pulso e vinheta roxa, banner de **Style Rank `D→S`**, contador de Red Orbs e HP do alvo em Lock-On.
  - **Devil Trigger (`L1`):** onda de choque radial (`2.2m`) na ativação, aura 3D aditiva, `+50%` dano, `+28%` velocidade, `-40%` dano recebido e regeneração contínua de HP.
  - **Áudio:** mixer em thread dedicada `pspaudio` a 44.1 kHz estéreo com semáforo, suportando `.wav` e `.ogg` (Tremor `libvorbisidec`), incluindo streaming leve de BGM `.ogg` direto do armazenamento.

---

## 5. Bugs Encontrados e Corrigidos

| Área | Bug Identificado | Correção Aplicada |
|---|---|---|
| **Memória / VRAM** | `restore_vram_texture_pool()` restaurava o offset em bytes, mas não restaurava `vram_texture_count`, `ram_fallback_count` e `ram_fallback_bytes`, causando deriva na telemetria entre salas. | Introduzido `VramPoolMark` completo em `GuRenderer` restaurando todos os contadores de VRAM/RAM. |
| **VRAM (Falha de I/O)** | `Texture::load_from_file()` não revertia o ponteiro de VRAM se `sceIoRead` falhasse após `alloc_vram_bytes()`. | Salva `vram_mark` antes de alocar e chama `restore_vram_texture_pool(vram_mark)` em caso de falha de leitura. |
| **Segurança Null / Skinning** | `Dante::load_assets()` chamava `std::memcpy` sobre `body_model_.vertices()` mesmo se o modelo fosse `Compact16` (`vertices() == nullptr`). | Guardado com `if (ok && body_model_.vertices() != nullptr)`. |
| **Vazamento em Falha Parcial** | `Dante::load_anim_clips()` retornava `false` sem liberar os clipes já alocados se um clipe posterior falhasse. | Loop de limpeza `std::free(clips_[k].poses)` em todos os caminhos de erro. |
| **Ciclo de Vida / RAII** | `GuRenderer`, `Dante`, `Room`, `EnemySystem`, `TitleMenu` e `AudioEngine` não tinham destrutores chamando `release()`/`shutdown()`. | Adicionados destrutores RAII e desabilitada cópia acidental em todas as classes de recursos. |
| **Áudio Boot & Stream** | `AudioEngine::init()` carregava os clipes e `main.cpp` chamava `load_default_dmc1_clips()` logo em seguida (leitura duplicada em disco), e fallback `.wav` não fechava stream `.ogg` prévio no reload. | Removida carga duplicada em `init()` e adicionado `close_bgm_stream_locked()` no fallback de BGM. |
| **Combate / Esquiva** | Cancelar combo com `○` entrava em `Dodge` sem aplicar velocidade inicial; animação do rolamento girava `target[19].x` para `2π` causando "desenrolamento" reverso ao sair. | Criado helper unificado `start_dodge_roll()` e aplicada rotação `360°` direta na raiz em FK durante `Dodge`. |
| **Combate / Helm Breaker** | `EnemySystem::apply_melee_hit()` forçava `m.vel.y = 3.6f` para cima mesmo quando `HelmBreaker` tinha `knockback_vel.y < 0`. | Adicionado tratamento para `knockback_vel.y < -0.5f` derrubando inimigos direto para o chão. |
| **Render / Alinhamento** | Verificado uso de `memalign(16, ...)`, `alignas(16)`, `static_assert` em `CompactVertex16`/`ModelHeaderV3`/`SubmeshDiskDescV3`, bounds de `vertex_offset`/`vertex_count` por submesh e `sceKernelDcacheWritebackRange`. | Adicionada validação explícita de faixa (`off`/`cnt`) em submeshes v2 e v3 em `src/assets/model.cpp`. |
| **Fonte 2D & Hot-Reload** | Faltavam glifos `*`, `_` e `&` na fonte 5×7 (afetando `C1/4*`, caminhos em `AssetStatus` e `EBONY&IVORY`), e `ReloadAssets` no menu de pausa não limpava `lock_on`/`hitstop` nem reiniciava inimigos. | Adicionados os 3 glifos em `src/render/font.cpp` e reset de `lock_on`/`hitstop`/inimigos ao recarregar pausado em `src/main.cpp`. |
| **Toolchain / Hardware** | `DMCM` / `ROOM` tinham warnings de truncamento (`-Wformat-truncation`), e `create_pbp_file` sem `MEMSIZE 1` limitava a RAM a 32 MB. | Buffers formatados corretamente, `MEMSIZE 1` + `PSP_HEAP_SIZE_KB(-1024)` ativos e build limpo com `-Wall -Wextra -Wshadow`. |

---

## 6. Como Compilar no WSL2 e Executar no PSP / PPSSPP

### Extrair / Converter Assets da sua cópia de PS2 (`SLUS-20216`)
```bash
# Extração direta da pasta data/ da ISO do DMC1 (PS2)
python3 tools/extract_dmc1_ps2.py "/caminho/para/Devil May Cry (USA)/data" ./assets

# Conversores standalone opcionais (OBJ/GLTF/GLB e PNG exportados do Noesis/Blender)
python3 tools/psp_tex_convert.py textura.png -o assets/dante/tex.dmct --format clut4 --max-size 128
python3 tools/psp_model_convert.py modelo.glb -o assets/dante/modelo.dmcm --vertex-format compact16 --tex-format clut4
```

### Compilar no WSL2 (Ubuntu + `pspdev`)
```bash
export PSPDEV="$HOME/pspdev"
export PATH="$PATH:$PSPDEV/bin"
cd ~/projetos/dmc_psp
rm -rf build && mkdir -p build && cd build
psp-cmake ..
make -j4
```

### Rodar no PSP-3001 (ARK-4) via PSPLink USB
1. O `CMakeLists.txt` já sincroniza `dmc_psp.prx`, `EBOOT.PBP` e `assets/` para `PSPLINK_DEPLOY_DIR` (`/mnt/c/Users/Gustavo Bispo/Downloads/psplink/psplinkusb-windows`) caso a pasta exista.
2. Inicie `usbhostfs_pc.exe` no Windows e execute no `pspsh.exe`:
   ```text
   reset
   ./dmc_psp.prx
   ```
3. **Standalone no Memory Stick / PPSSPP:** copie `build/EBOOT.PBP` e a pasta `assets/` para `ms0:/PSP/GAME/DMC1_PSP/` (ou abra `build/EBOOT.PBP` no PPSSPP com modelo **PSP-2000/3000**).

---

## 7. Pendências para Próximas Versões
- Leitura nativa direta de todas as tabelas de câmeras (`[03]`), gatilhos (`[04]`), portas e malha de colisão 3D completa dos arquivos `.FSD` das demais salas do Castelo de Mallet.
- Extração de animações de combate completas de `pl00.pld` + acoplamento dinâmico de armas adicionais (**Alastor**, **Ifrit**, **Shotgun**, **Grenadegun** em `assets/weapons/`).
- Implementação de novos tipos de inimigos e chefes (`em00`.. chefes como **Phantom** / **Nelo Angelo**) + *drop* físico de Red/Green/Devil Orbs no cenário.
- Decodificador/extrator automático das músicas de batalha e ambiente (`BATTLE.XAG` / `EVENT.XAG` em `data/ads/`) direto para `.ogg` em `assets/bgm/`.
- Telas de *upgrade* de golpes / *Divinity Statue* e salvamento em Memory Stick (`sceUtilitySavedata`).
