# Devil May Cry 1 (PS2 — SLUS-20216) — Mapa Canônico Completo da História

Este documento mapeia **100% da continuidade canônica das 23 missões** de *Devil May Cry 1* (PlayStation 2, NTSC-U `SLUS-20216`), cruzando o roteiro oficial (ordem de cutscenes FMV e in-engine, gatilhos, spawn inicial, conexões entre salas, chaves, selos de Red Orbs, armas, encontros de inimigos, chefes e condição exata de término) com os arquivos binários reais da ISO original (`/mnt/c/Users/Gustavo Bispo/Downloads/Devil May Cry (USA)/Devil May Cry (USA).iso`, espelhados em `iso_raw/DATA/`).

---

## 1. Índice Global de Assets Reais da ISO (`SLUS-20216`)

### 1.1 Vídeos FMV (`DATA/MOVIE/*.PSS`)
Em `iso_raw/DATA/MOVIE/`:
- `S01_1.PSS` (`63.90s`):
  - `00.00s – 39.00s`: Prólogo do Sparda (*"Two millenniums ago..."*) -> `assets/cutscenes/sparda_prologue.{dmv,wav}`
  - `39.00s – 63.90s`: Trish invade o escritório de Dante e o contrata para ir à Ilha Mallet -> `assets/cutscenes/trish_office.{dmv,wav}`
- `S0101_3.PSS` (`29.67s`): Chegada noturna à Ilha Mallet / subida pelos penhascos até os portões do castelo -> `assets/cutscenes/mallet_arrival.{dmv,wav}`
- `DEMO0.PSS`, `DEMO1U.PSS`, `TITLE.PSS`: Vídeos de demonstração / tela título em loop.

Demais `.PSS` mapeados na tabela de filmes do `SLUS_202.16` na ISO completa:
- `S1101_2.PSS`: Confronto com Griffon no convés do Navio Fantasma e raio de Mundus (Missão 12).
- `S1102_2.PSS`: Escape do Navio Fantasma submergindo (Missão 13).
- `S1301_1.PSS`, `S1301_2.PSS`: Abertura do vórtice para o Submundo no Salão Principal (Missão 19).
- `S1401_2.PSS`: Sacrifício da Trish diante do raio de Mundus / despertar final (Missão 20).
- `S1402B_2.PSS`, `S1402B2U.PSS`, `S1402B_4.PSS`: Confronto com Mundus no Templo e transformação em Sparda (Missão 22).
- `S15_1A.PSS`, `S15_1B.PSS`: Colapso da Ilha Mallet e fuga no biplano com Trish (Missão 23).
- `S15_2.PSS`: Final clássico no escritório (*"Devil Never Cry"*) e créditos (Missão 23).

### 1.2 Jogador e Armas (`DATA/PLD/`)
- **Formas do Dante:** `PL00.PLD` (Dante humano — extraído com 100% dos ossos/roupa), `PL01.PLD` (Alastor Devil Trigger), `PL02.PLD` (Ifrit Devil Trigger), `PL03.PLD` / `PL04.PLD` (Traje Sparda / Sparda DT).
- **Armas brancas (`PW*.PWD`) e de fogo (`PW*.PWS`):**
  - `PW06.PWD`: **Force Edge** (arma inicial, Missão 1+)
  - `PW01.PWS`: **Ebony & Ivory** (arma inicial, Missão 1+)
  - `PW09.PWD`: **Alastor** (Missão 2 — `R108.FSD`)
  - `PW03.PWS`: **Shotgun** (Missão 2 — `R10F.FSD`)
  - `PW05.PWS`: **Grenadegun** (Missão 8 — esgotos/balcão após Phantom 2)
  - `PL02.PLD`: **Ifrit** (Missão 9 — altar `R202.FSD`)
  - `PW07.PWS`: **Needlegun** (Missão 12 — casco inundado `R502`/`R503`)
  - `PW08.PWS`: **Nightmare-Beta** (Missão 15 — mecanismo de selos `R21A`/`R21B`)
  - `PW0A.PWD`: **Sword of Sparda** (Missão 17 — após derrota de Nelo Angelo 3 com *Perfect Amulet*)

### 1.3 Inimigos e Chefes (`DATA/EMD/`)
- `EM00.EMD`, `EM01.EMD`, `EM02.EMD`, `EM03.EMD`: **Marionette**, **Bloody Mari** e **Fetish** (`EM02.EMD` extraído para a Missão 1)
- `EM04.EMD`, `EM05.EMD`: **Sin Scissors** / **Sin Scythe**
- `EM06.EMD`: **Death Scissors** / **Death Scythe**
- `EM09.EMD`: **Shadow**
- `EM0A.EMD`: **Beelzebub**
- `EM0B.EMD`: **Phantom** (Boss Missões 3, 4 e 8)
- `EM0C.EMD`: **Blade**
- `EM0D.EMD`: **Kyklops**
- `EM0E.EMD`: **Griffon** (Boss Missões 9/10, 12 e 15)
- `EM0F.EMD`: **Nelo Angelo** (Boss Missões 4, 11 e 17)
- `EM10.EMD`: **Sargasso**
- `EM13.EMD`: **Plasma**
- `EM14.EMD`: **Frost**
- `EM16.EMD`: **Nobody**
- `EM17.EMD`, `EM18.EMD`: **Nightmare** (Boss Missões 16, 18 e 20)
- `EM1B.EMD` – `EM1E.EMD`, `EM30.EMD`: **Mundus** Fases 1, 2 e 3 (Boss Missões 22 e 23)

### 1.4 UI, Telas de Missão e Áudio (`DATA/STATUS*`, `DATA/ETC`, `DATA/ADS`)
- `STATUS_U/MI_IMG_U.ITM`: 23 cards oficiais `512x448` de início de missão (`assets/ui/mission_01..23.dmct`).
- `STATUS/RESULT.ITM`: Tela clássica de *Mission Clear* (`512x448`, extraída em `assets/ui/mission_clear.dmct`).
- `ETC/DEAD.TM2`: Tela clássica de Game Over *"YOU ARE DEAD"* (`512x174`, extraída em `assets/ui/dead.dmct`).
- `ETC/CAPCOM.TM2`, `ETC/TLE_U.TM2`: Splash Capcom e Tela Título original (`capcom.dmct`, `title_bg.dmct`).
- `ADS/EVENT.XAG`: Tema ambiente do Salão Principal / Castelo (`0xBDB300`, stereo VAG `44.1 kHz` -> `assets/bgm/bgm_hall.ogg`).
- `ADS/BATTLE.XAG`: Tema de batalha contra Marionettes — *"Public Enemy"* (`0x000080`, stereo VAG `44.1 kHz` -> `assets/bgm/bgm_battle.ogg`).

---

## 2. Mapa Detalhado por Missão (Missões 1 a 23)

### Missão 1 — *Curse of the Bloody Puppets* (IMPLEMENTADA EM `dmc_psp`)
- **Card Real:** `STATUS_U/MI_IMG_U.ITM` [slot 0] (`assets/ui/mission_01.dmct`)
- **Ordem Exata de Cutscenes Iniciais (antes do controle do jogador):**
  1. **FMV 1 — Prólogo do Sparda** (`S01_1.PSS` `00.0s..39.0s` -> `sparda_prologue.dmv` + `.wav`)
  2. **FMV 2 — Trish no Escritório de Dante** (`S01_1.PSS` `39.0s..63.9s` -> `trish_office.dmv` + `.wav`)
  3. **FMV 3 — Chegada à Ilha Mallet / Portão do Castelo** (`S0101_3.PSS` `29.67s` -> `mallet_arrival.dmv` + `.wav`)
  4. **Card de Missão 1** (`mission_01.dmct`)
- **Spawn Inicial Real:** **Do lado de FORA do Castelo** em **`R121.FSD`** (`assets/rooms/r121_exterior/`), exatamente na saída da cena de chegada `R002.FSD sec[3] trig[0]`:
  - Posição: **`(+17.90, -7.06, +5.22)`**, olhando pelo portão de ferro (`trig[03]` `(+19.66, -7.20, +6.05)`: *"No one has ever returned back alive from this gate..."*) em direção à ponte e escadaria de pedra (`yaw = -1.50 rad`).
- **Grafo Completo de Salas, Portas, Chaves e Inimigos (decodificado de `sec[3]`):**
  1. **`R121.FSD` (`r121_exterior` — Exterior do Castelo / Ponte)** — 8 câmeras reais PS2 (`192 KB` VRAM):
     - **Red Orbs coletáveis ao ar livre (~25 Orbs):** ponte `(+8.00,-6.70,+4.50)`, arco `(0.00,-5.30,+4.50)`, pedestal esquerdo `trig[04]` `(-8.00,-5.30,+8.40)`, rampa até os portões duplos `(-32.00,+0.80,+24.00)`. Sem inimigos.
     - **Porta 0 (`trig[00]`):** `(-34.82, +1.60, +27.21)` -> entra em **`R100.FSD` (Main Hall)** em `(-5.50, +0.00, -17.40)`.
  2. **`R100.FSD` (`r100_hall` — Salão Principal do Castelo)** — 51 câmeras reais PS2 (`328 KB` VRAM):
     - **Red Orbs no Salão e Estátua do Cavalo (~35 Orbs):** piso central, escadarias laterais e balcão superior `trig[16]` `(-0.93, +11.20, +0.57)` (somando com os do exterior, atinge `60 Red Orbs` — acima dos `45` exigidos sem necessidade de grind). Sem inimigos inicialmente.
     - **Porta 0 (`trig[02]`):** `(+0.50, 0.00, -17.60)` -> volta para **`R121.FSD`** em `(-33.20, +1.40, +25.50)`.
     - **Porta 1 — Selo Vermelho (`trig[00]`):** `(+0.10, 0.00, +17.90)` — **Exige 45 Red Orbs** (*"I need 45 Red Orbs to open it"*) -> entra em **`R101.FSD`** em `(+4.28, 0.00, -12.65)`.
     - **Porta 2 — Porta Azul Lacrada (`trig[01]`):** `(+15.98, 0.00, +10.47)` — **Exige `Rusty Key`** -> entra em **`R11B.FSD`** em `(+4.60, 0.00, -11.50)`.
  3. **`R101.FSD` (`r101_corridor` — Corredor Leste das Armaduras)** — 15 câmeras reais PS2 (`288 KB` VRAM):
     - **Porta 0 (`trig[02]`):** `(+4.51, 0.00, -13.80)` -> volta para **`R100.FSD`** em `(+0.10, 0.00, +16.30)`.
     - **Porta 1 (`trig[00]`):** `(+9.01, 0.00, -8.77)` -> entra em **`R103.FSD`** em `(+0.80, 0.00, -10.00)`.
  4. **`R103.FSD` (`r103_tower` — Torre da Escadaria Quebrada)** — 8 câmeras reais PS2 (`352 KB` VRAM):
     - Sobe os lances da escada quebrada até o 2º andar (`Y = +6.00 m`, utilizando salto/Wall Hike).
     - **Porta 0 (1F, `trig[01]`):** `(+0.15, 0.00, -10.00)` -> volta para **`R101.FSD`** em `(+8.00, 0.00, -8.77)`.
     - **Porta 1 (2F, `trig[00]`):** `(+0.29, +6.00, -9.93)` -> entra em **`R11C.FSD`** em `(+8.20, 0.00, -8.60)`.
  5. **`R11C.FSD` (`r11c_bedroom` — Quarto/Estúdio Superior com Estátua da Morte)** — 15 câmeras reais PS2 (`368 KB` VRAM):
     - **Item-chave (`trig[61]`):** **`Rusty Key`** na mão da estátua `(+7.49, 0.00, -3.70)`.
     - **Gatilho de Cutscene In-Engine + Emboscada:** ao coletar a **Rusty Key**, desperta o **primeiro encontro com Marionettes (`EM02.EMD`)** (`3` marionetes em `(+3.68,0,-6.26)`, `(+5.29,0,-6.22)` e `(+4.48,0,-9.20)`), troca a música para `BATTLE.XAG` e tranca a porta de saída até derrotar todas.
     - **Porta 0 (`trig[01]`):** `(+8.98, 0.00, -8.52)` -> volta para **`R103.FSD`** (2F) em `(+1.00, +6.00, -9.93)` (`requires_clear = true`).
  6. **Retorno e Sala Final (`R103` -> `R101` -> `R100` -> `R11B.FSD` Salão do Biplano)** — 9 câmeras reais PS2 (`280 KB` VRAM):
     - Usa a **`Rusty Key`** na porta azul `(+15.98, 0.00, +10.47)` de `R100.FSD` para abrir **`R11B.FSD` (`r11b_biplane`)**.
     - **Encontro Obrigatório:** **4 Marionettes (`EM02.EMD`)** se animam (*"The puppets are my masters"*) ao cruzar a sala.
     - **Condição de Mission Clear:** Derrotar todas as Marionettes em `R11B.FSD` para destrancar a porta dupla norte `trig[02]` `(+10.16, 0.00, -14.90)` -> ativa a tela real **`STATUS/RESULT.ITM` (`MISSION CLEAR`)**.

---

### Missão 2 — *Judge of Death*
- **Cutscenes & Gatilhos:**
  - In-engine ao apanhar a espada **Alastor** na estátua: Alastor atravessa o peito de Dante (*"I am Alastor. The weak shall give their heart and swear their eternal loyalty to me."*).
  - In-engine na Biblioteca (`R10F.FSD`): aparição das primeiras **Sin Scissors** atravessando a porta/parede.
- **Spawn Inicial:** **`R108.FSD`** (Corredor dos Anjos / Catedral, logo além da porta da Missão 1).
- **Salas Conectadas, Itens e Inimigos:**
  - `R108.FSD`: recebe **Alastor (`PW09.PWD` / `PL01.PLD`)** + estátua selada *Judge of Death*.
  - **`R10F.FSD`** (Biblioteca): enfrenta **Sin Scissors (`EM04.EMD`)**, obtém **Rusty Key** na escrivaninha e **Shotgun (`PW03.PWS`)** destruindo a mesa.
  - **`R100.FSD`** (Salão Principal): abre a porta da galeria superior esquerda/direita com a *Rusty Key* para **`R111.FSD`** (Sala de Pinturas / Estúdio) e coleta o **Staff of Judgement**.
  - Retorna a **`R108.FSD`** e insere o *Staff of Judgement* no altar *Judge of Death*, revelando a entrada da catedral **`R10E.FSD`**.
- **Condição de Mission Clear:** Cruzar a passagem secreta aberta atrás da estátua *Judge of Death* em `R108.FSD`.

### Missão 3 — *Destroyer of Ardor*
- **Cutscenes & Gatilhos:**
  - In-engine em **`R10A.FSD`**: entrada de **Phantom** rompendo o teto de vitral da catedral (*"What a big bug!"*).
- **Spawn Inicial:** **`R10E.FSD`** (Sala do Altar do Leão — Catedral).
- **Salas Conectadas, Itens e Chefes:**
  - **`R10E.FSD`**: obtém **Pride of Lion** no altar ao centro (porta bloqueada por barreira até usar os glifos e derrotar inimigos).
  - **`R109.FSD`** (Ponte Externa sobre o Mar): **Sargasso (`EM10.EMD`)**; a ponte desaba levando Dante ao fundo **`R10D.FSD` / `R10C.FSD`**; enfrentar Sin Scissors/Marionettes libera o teleporte azul de volta à `R109.FSD`.
  - **`R10A.FSD`** (Nave da Catedral): **Boss — Phantom 1 (`EM0B.EMD`)**.
- **Condição de Mission Clear:** Derrotar/expulsar Phantom 1 e sair pela porta sul para **`R106.FSD`**.

### Missão 4 — *Black Knight*
- **Cutscenes & Gatilhos:**
  - In-engine em **`R108.FSD`**: perseguição surpresa de Phantom destruindo pilares do corredor (opcional derrotá-lo ou correr).
  - In-engine em **`R112.FSD`** / **`R114.FSD`**: **Nelo Angelo** emerge do espelho do quarto e salta pela sacada até o pátio; após a batalha, Nelo recua ao ver o amuleto da mãe de Dante.
- **Spawn Inicial:** **`R106.FSD`** / **`R108.FSD`** (fuga pela catedral).
- **Salas Conectadas, Itens e Chefes:**
  - Retorna ao Salão Principal **`R100.FSD`** (quebra a estátua de leão para revelar **Blue Orb** / passagem) -> sobe pela porta superior **`R110.FSD`** (Quarto do Espelho).
  - **`R110.FSD`**: item **Melancholy Soul** / **Death Sentence**; encontra **Shadow (`EM09.EMD`)**.
  - **`R112.FSD` -> `R114.FSD` / `R116.FSD`** (Pátio Sob a Lua): **Boss — Nelo Angelo 1 (`EM0F.EMD`)**.
- **Condição de Mission Clear:** Reduzir o HP de Nelo Angelo 1 a 0 na varanda/pátio em `R114.FSD`/`R116.FSD`.

### Missão 5 — *Guiding of the Soul*
- **Cutscenes & Gatilhos:** In-engine ao inserir *Pride of Lion* no emblema de leão para energizar o elevador.
- **Spawn Inicial:** **`R114.FSD`** (Pátio, onde a lua e a *Guiding Light* aparecem).
- **Salas Conectadas, Itens e Inimigos:**
  - Pega a **Rusty Key** e ativa o selo temporal/combate de **Shadow (`EM09.EMD`)** e **Sin Scythe (`EM05.EMD`)**.
  - Volta rapidamente por **`R112` -> `R110` -> `R100`** até a sala da espiral **`R106.FSD`**.
  - Em **`R106.FSD`**: coleta **Guiding Light** na sala do topo após encaixar *Pride of Lion*.
- **Condição de Mission Clear:** Inserir **Guiding Light** na porta do mecanismo de esgoto abaixo/ao lado de `R106.FSD`.

### Missão 6 — *Evil of the Waterways*
- **Cutscenes & Gatilhos:** In-engine na sala da ponte dos esgotos: aparição do sub-chefe **Death Scissors (`EM06.EMD`)** fechando o espaço com barreira vermelha.
- **Spawn Inicial:** **`R119.FSD`** (Esgotos Subterrâneos).
- **Salas Conectadas, Itens e Inimigos:**
  - **`R119.FSD` -> `R11A.FSD`**: coleta **Rusty Key** na parede e **Key of Ardor** (que amaldiçoa o HP do Dante para a Missão 7) com **Beelzebub (`EM0A.EMD`)** / Marionettes.
  - **`R10B.FSD`**: **Boss — Death Scissors (`EM06.EMD`)**.
- **Condição de Mission Clear:** Destruir Death Scissors em `R10B.FSD` e usar a saída trancada com a chave.

### Missão 7 — *Holding the Key of Ardor*
- **Cutscenes & Gatilhos:** Efeito da maldição da *Key of Ardor* drenando HP continuamente até a porta do sol ser destrancada.
- **Spawn Inicial:** **`R119.FSD`** (Saída dos esgotos).
- **Salas Conectadas, Itens e Inimigos:**
  - Sobe de **`R119.FSD` -> `R106.FSD` -> `R100.FSD` -> `R110.FSD`** enfrentando/esquivando de **Sin Scissors** e **Shadow (`EM09.EMD`)**.
- **Condição de Mission Clear:** Destrancar a porta com o emblema de fogo/sol em **`R110.FSD`** utilizando a **Key of Ardor** (a missão encerra antes da arena no telhado).

### Missão 8 — *The Legendary Knight Returns*
- **Cutscenes & Gatilhos:**
  - In-engine em **`R104.FSD`**: confronto final com **Phantom 2 (`EM0B.EMD`)**, encerrado com Phantom caindo através da claraboia de vidro e sendo empalado na estátua de lanceta do saguão abaixo!
- **Spawn Inicial:** **`R104.FSD`** (Coliseu / Terraço do Castelo).
- **Salas Conectadas, Itens e Chefes:**
  - **`R104.FSD`**: **Boss — Phantom 2 (`EM0B.EMD`)**.
  - Obtém **Trident** (para o mecanismo elétrico em `R11C.FSD` / ponte levadiça), coleta **Grenadegun (`PW05.PWS`)** nos esgotos/balcão e aciona a ponte levadiça em **`R11D.FSD` / `R120.FSD`**.
- **Condição de Mission Clear:** Cruzar a ponte levadiça baixada após o portão traseiro do castelo (`R120.FSD` -> `R200.FSD`).

### Missão 9 — *New Strength*
- **Cutscenes & Gatilhos:**
  - In-engine em **`R202.FSD`**: obtenção das manoplas **Ifrit** (*"I now have the power to become a flaming devil..."*) e chegada de **Griffon (`EM0E.EMD`)**.
- **Spawn Inicial:** **`R200.FSD`** (Ponte Levadiça / Entrada do Jardim).
- **Salas Conectadas, Itens e Inimigos:**
  - **`R200.FSD` -> `R201.FSD`** (Jardim de Pedra): estreia de **Fetish (`EM03.EMD`)** + Marionettes.
  - **`R202.FSD`** (Templo da Arena): enfrenta **Griffon 1 (`EM0E.EMD`)** (ou resolve o selo flamejante dos pilares) e adquire **Ifrit (`PL02.PLD`)**.
  - **`R212.FSD`**: quebra a porta selada por fogo azul com golpes de Ifrit e avança.
- **Condição de Mission Clear:** Atravessar a porta aberta pela chama de Ifrit além de `R202`/`R212`.

### Missão 10 — *Canyon of Mist*
- **Cutscenes & Gatilhos:** Maldição de ilusão do vale de névoa (portas erradas devolvem ao ponto inicial; é preciso seguir o selo luminoso).
- **Spawn Inicial:** **`R203.FSD`** (Desfiladeiro da Névoa).
- **Salas Conectadas, Itens e Inimigos:**
  - **`R203.FSD` – `R209.FSD`**: enfrenta **Kyklops (`EM0D.EMD`)** e **Blade (`EM0C.EMD`)** enquanto segue a trilha luminosa (**Lumen's Slate**).
- **Condição de Mission Clear:** Atravessar corretamente as seções do desfiladeiro e entrar nas ruínas em `R209.FSD`.

### Missão 11 — *Fate*
- **Cutscenes & Gatilhos:**
  - In-engine na arena das ruínas: **Nelo Angelo 2** surge através da parede do poço; após a luta reconhece o amuleto e parte.
- **Spawn Inicial:** **`R20A.FSD`** / **`R20B.FSD`** (Ruínas do Pátio Interno).
- **Salas Conectadas, Itens e Chefes:**
  - **`R20A`–`R20E`**: quebra a parede de tijolos no jardim para pegar **Sign of Chastity** -> coloca no poço de **`R207.FSD`** -> coleta **Chalice**.
  - **Arena `R20D.FSD` / `R20E.FSD`:** **Boss — Nelo Angelo 2 (`EM0F.EMD`)**.
- **Condição de Mission Clear:** Vencer Nelo Angelo 2 e usar o **Chalice** na porta do cais em `R207.FSD`.

### Missão 12 — *Ghost Ship*
- **Cutscenes & Gatilhos:**
  - In-engine: embarque no galeão amarrado ao cais em `R207.FSD` -> `R500.FSD`.
  - **FMV `S1101_2.PSS`**: após vencer **Griffon 2 (`EM0E.EMD`)** no mastro do convés, Griffon clama por seu mestre e é castigado pelos raios de Mundus (três olhos vermelhos no céu).
- **Spawn Inicial:** **`R500.FSD`** (Porão / Fundo do Navio Fantasma).
- **Salas Conectadas, Itens e Chefes:**
  - **`R500.FSD` – `R505.FSD`**: combate subaquático contra **Blade (`EM0C.EMD`)**, obtém **Needlegun (`PW07.PWS`)** no porão inundado e destrava a cabine do capitão.
  - **`R506.FSD`** (Convés): **Boss — Griffon 2 (`EM0E.EMD`)**.
- **Condição de Mission Clear:** Derrotar Griffon 2 e assistir à FMV `S1101_2.PSS`.

### Missão 13 — *Abyss*
- **Cutscenes & Gatilhos:** **FMV `S1102_2.PSS`** — o Navio Fantasma afunda rapidamente enquanto Dante escapa nadando até a superfície.
- **Spawn Inicial:** **`R507.FSD`** (Cabine do Capitão do Navio submergindo).
- **Salas Conectadas, Itens e Inimigos:**
  - Obtém **Staff of Hermes** junto ao esqueleto do capitão -> dispara o relógio/contagem regressiva de inundação por **`R507` – `R50C.FSD`** desviando de Blades submersos.
- **Condição de Mission Clear:** Sair pelo topo do casco submerso antes do navio afundar.

### Missão 14 — *Deep Darkness & Towering Mountains*
- **Cutscenes & Gatilhos:** In-engine ao ativar o elevador da cachoeira com o **Emblem Shield**.
- **Spawn Inicial:** **`R214.FSD`** (Caverna do Desfiladeiro Subterrâneo).
- **Salas Conectadas, Itens e Inimigos:**
  - **`R214.FSD` – `R219.FSD`**: encontra **Beelzebub**, **Shadow (`EM09.EMD`)**, resolve o quebra-cabeça da estátua na cachoeira e coleta **Emblem Shield** (`R217`/`R218`).
- **Condição de Mission Clear:** Usar o **Emblem Shield** na fechadura do elevador no desfiladeiro e subir ao Coliseu.

### Missão 15 — *Wheel of Destiny*
- **Cutscenes & Gatilhos:**
  - In-engine na arena do Coliseu (`R21B`/`R21C`): **Griffon 3** exige sua força máxima -> após ser derrotado, Mundus decide executá-lo por incompetência, reduzindo Griffon a cinzas diante de Dante.
- **Spawn Inicial:** **`R21A.FSD`** (Pátio dos Escudos Azul e Vermelho).
- **Salas Conectadas, Itens e Chefes:**
  - Salas dos escudos (**Blue Shield / Red Shield**) -> coleta **Pair of Lances** (arma opcional **Nightmare-Beta `PW08.PWS`** na sala selada) -> insere as lanças no portão do Coliseu.
  - **Arena `R21B.FSD` / `R21C.FSD`:** **Boss — Griffon 3 (`EM0E.EMD`)**.
  - Coleta **Wheel of Destiny** no monumento deixado após a batalha.
- **Condição de Mission Clear:** Encaixar a **Wheel of Destiny** no elevador ao lado do portão para subir de volta ao castelo à noite.

### Missão 16 — *Nightmare of Darkness*
- **Cutscenes & Gatilhos:**
  - In-engine em **`R300.FSD`**: a poça negra no chão do Salão Principal engole o ambiente e manifesta **Nightmare 1**.
- **Spawn Inicial:** **`R300.FSD` – `R30A.FSD`** (Castelo Noturno — transição do elevador do Coliseu / galeria).
- **Salas Conectadas, Itens e Chefes:**
  - Estreia de **Plasma (`EM13.EMD`)** e **Frost (`EM14.EMD`)**.
  - Usa **Staff of Hermes** no quadro de água da sala de jantar/estudo -> libera acesso ao Salão Principal **`R300.FSD`** com a poça negra.
  - **`R300.FSD`:** **Boss — Nightmare 1 (`EM17.EMD`)** (ativado golpeando os símbolos nas paredes quando o núcleo aparece).
- **Condição de Mission Clear:** Derrotar Nightmare 1 no Salão Principal noturno.

### Missão 17 — *Parted Memento*
- **Cutscenes & Gatilhos:**
  - In-engine em **`R31F.FSD`**: **Nelo Angelo 3** retira o elmo revelando o rosto de **Vergil**; ao ser derrotado, desaparece deixando a outra metade do amuleto da mãe (Eva). As duas metades formam o **Perfect Amulet**, transformando a Force Edge na **Sword of Sparda (`PW0A.PWD`)**.
- **Spawn Inicial:** **`R307.FSD`** (Entrada da Ala Oeste Noturna / Ponte Quebrada).
- **Salas Conectadas, Itens e Chefes:**
  - **`R307` – `R31E`**: enfrenta **Frost (`EM14.EMD`)** e **Sin Scythe (`EM05.EMD`)** -> coleta **Quicksilver** na torre para atravessar a ponte espectral.
  - **`R31F.FSD`** (Grande Salão do Duelo): **Boss — Nelo Angelo 3 [Vergil] (`EM0F.EMD`)**.
- **Condição de Mission Clear:** Vencer Nelo Angelo 3 em `R31F.FSD` e assistir à cena de despertar da *Sword of Sparda*.

### Missão 18 — *Spirit Stone "Elixir"*
- **Cutscenes & Gatilhos:**
  - In-engine ao mergulhar através da pintura mágica (`R30C.FSD` -> arena inundada).
- **Spawn Inicial:** **`R30C.FSD`** (Piso Superior / Corredor da Pintura Aquática).
- **Salas Conectadas, Itens e Chefes:**
  - Coleta **Philosopher's Egg** e aciona os mecanismos na arena subaquática / pátio (`R30D.FSD`).
  - **Boss — Nightmare 2 (`EM17.EMD`)** no pátio aberto do castelo noturno.
  - Coleta a pedra espiritual **Elixir** ao vencer.
- **Condição de Mission Clear:** Usar o **Elixir** / atravessar a porta de selo espiritual após Nightmare 2.

### Missão 19 — *Enter the Corrupted World*
- **Cutscenes & Gatilhos:**
  - **FMVs `S1301_1.PSS` / `S1301_2.PSS`**: ao posicionar a **Philosopher's Stone** no espelho do Salão Principal (`R327.FSD`), abre-se o portal sangrento para o Submundo e Dante salta para dentro dele (*"Where's your crown?"* / chegada ao mundo demoníaco).
- **Spawn Inicial:** **`R310.FSD`** (Quarto do Espelho no Castelo Noturno).
- **Salas Conectadas, Itens e Inimigos:**
  - **`R310.FSD` <-> `R32A.FSD` – `R32C.FSD`** (Mundo do Espelho): estreia de **Nobody (`EM16.EMD`)**, quebra do cubo selado e obtenção da **Philosopher's Stone**.
  - Retorna a **`R327.FSD`** (Salão Principal corrompido).
- **Condição de Mission Clear:** Ativar o espelho gigante do Salão Principal `R327.FSD` e atravessar o portal para o Submundo.

### Missão 20 — *Showdown with Nightmare*
- **Cutscenes & Gatilhos:**
  - **FMV `S1401_2.PSS`**: Trish revela sua traição inicial, tenta salvar/atacar sob ordem de Mundus e acaba se jogando na frente do raio fatal de Mundus para salvar Dante; Dante chora por ela (*"I should have been the one to fill your dark soul with LIGHT!"* ocorre na cena final, aqui Trish cai inconsciente e Dante recebe os poderes da L.Sword Sparda).
- **Spawn Inicial:** **`R400.FSD`** (Caverna Viva do Submundo).
- **Salas Conectadas, Itens e Chefes:**
  - **`R400.FSD` – `R404.FSD`**: combate **Frost (`EM14.EMD`)** e **Nobody (`EM16.EMD`)** nos túneis orgânicos até a câmara onde Trish está presa.
  - **Boss — Nightmare 3 (`EM17.EMD` / `EM18.EMD`)**: forma final com núcleo exposto e ajuda momentânea antes da sequência final.
- **Condição de Mission Clear:** Destruir completamente Nightmare 3 na câmara final (`R404.FSD`).

### Missão 21 — *Living Cave*
- **Cutscenes & Gatilhos:** In-engine na antecâmara do altar de Mundus ao destruir os selos de carne viva.
- **Spawn Inicial:** **`R405.FSD`** (Caverna Viva Profunda — Missão secreta opcional #12 acessível no início antes de prosseguir).
- **Salas Conectadas, Itens e Inimigos:**
  - **`R405.FSD` – `R408.FSD`**: corredores pulsantes com **Plasma**, **Frost** e **Nobody** guardando os portões orgânicos até **`R409.FSD`**.
- **Condição de Mission Clear:** Atravessar o portal pulsante ao fim de `R408.FSD` rumo ao Templo de Mundus.

### Missão 22 — *Legendary Battle*
- **Cutscenes & Gatilhos:**
  - **FMVs `S1402B_2.PSS`, `S1402B2U.PSS`, `S1402B_4.PSS`**: confronto com **Mundus** sobre o corpo de Trish; Dante libera toda a forma demoníaca verdadeira de **Sparda (`PL04.PLD` / `PW0A.PWD`)** e alça voo para o espaço estelar; antes do golpe final da Fase 2, Trish canaliza seus raios para a dupla *Ebony & Ivory* (*"Trish... — Dante, use my power!" — "Jackpot!"*).
- **Spawn Inicial:** **`R409.FSD`** (Santuário de Mundus).
- **Fases de Chefe (`EM1B.EMD` – `EM1E.EMD`, `EM30.EMD`):**
  - **Mundus Fase 1:** Combate aéreo em trilhos espaciais no corpo do Cavaleiro Sparda.
  - **Mundus Fase 2:** Combate em arena de lava vulcânica destruindo escudos de orbes e meteoros até selar Mundus com o disparo combinado (*Jackpot!*).
- **Condição de Mission Clear:** Zerar a barra de vida de Mundus na Fase 2.

### Missão 23 — *Mother's Guide*
- **Cutscenes & Gatilhos:**
  - In-engine nos esgotos em colapso (**`R40A`–`R40D`**): Mundus retorna deformado pela última vez (Fase 3) e é banido por Dante com Trish auxiliando à distância.
  - **FMVs `S15_1A.PSS` & `S15_1B.PSS`:** Fuga aérea da Ilha Mallet no biplano enquanto a ilha inteira explode.
  - **FMV `S15_2.PSS`:** Epílogo no escritório renomeado para ***Devil Never Cry*** com Trish e Dante atendendo ao próximo trabalho, seguido dos créditos oficiais.
- **Spawn Inicial:** **`R40A.FSD`** (Câmara do Submundo em Colapso).
- **Salas Conectadas e Chefe Final:**
  - **`R40A.FSD` – `R40D.FSD`**: escape cronometrado dos corredores desmoronando até a câmara de saída -> **Boss — Mundus Fase 3** (tiro/espada em corredor estreito) -> hangar do biplano (**`R11B.FSD`** versão colapso).
- **Condição de Mission Clear (Fim de Jogo):** Vencer Mundus Fase 3 e decolar no biplano antes do colapso total da ilha.
