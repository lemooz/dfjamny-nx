<p align="center">
  <img src="assets/icon_hd.jpg" alt="Def Jam: Fight for NY Remastered" width="280" />
</p>

# Def Jam: Fight for NY Remastered for Nintendo Switch

[![Platform: Nintendo Switch](https://img.shields.io/badge/Platform-Nintendo%20Switch-E60012.svg?logo=nintendoswitch&logoColor=white)](https://github.com/markaurel13/defjamHD_nx)
[![Performance: 60 FPS](https://img.shields.io/badge/Performance-60%20FPS-brightgreen.svg)]()
[![Renderer: Deko3D](https://img.shields.io/badge/Renderer-Deko3D-blue.svg)]()
[![HD Packs: 13,932 Textures](https://img.shields.io/badge/HD%20Packs-13%2C932%20Textures-yellow.svg)]()
[![Authors: markaurel13 / Boss Shifu](https://img.shields.io/badge/Authors-markaurel13%20%2F%20Boss%20Shifu-orange.svg)](https://github.com/markaurel13/defjamHD_nx)
[![License: MIT](https://img.shields.io/badge/License-MIT-lightgrey.svg)](LICENSE)

A high-performance native port of **Def Jam: Fight for NY** (Original Xbox NTSC-U, Title ID `0x45410049`) for the Nintendo Switch, built via static recompilation.

Unlike traditional emulation, the original game runs natively on Nintendo Switch hardware with zero emulation overhead—delivering locked **60 FPS** gameplay on a bare-metal **Deko3D** renderer, crisp **SMAA** anti-aliasing, **16:9 native widescreen**, **13,932 remastered HD textures**, **Spanish translation (ZARF)**, a **custom Beatbox soundtrack**, an **in-game Mod Menu**, and **up to 4-player local multiplayer**.

---

## ✨ Features

- **Bare-Metal Deko3D Engine (60 FPS):** Built directly on Tegra X1 hardware using `deko3d`, a vendored patched `uam` shader compiler, persistent SD shader caching (`dksh_cache.bin`), and native BC1/BC2/BC3 texture streaming.
- **Crisp Remastered Visuals:** Native **16:9 widescreen** with expanded menu walls, **SMAA** anti-aliasing in both Handheld (`1280×480`) and Docked (`1280×540`) modes, **16× Anisotropic Filtering**, **`-0.25` Mipmap LOD Bias**, and **3× HD Story Portraits** (`384×384` / `96×96`).
- **Official Nintendo Switch Clocks:** Runs on stock **`1020 MHz` CPU** with zero CPU overclocking. Uses the official **`384 MHz` handheld GPU** profile by default (configurable `307 / 384 / 460 MHz` in `defjamx_env.txt`).
- **13,932 Remastered HD Textures:** Loads compressed LZ4 `.hdpack` archives with background RAM preloading across all 4 community HD packs plus ZARF's HD Spanish UI:
  - `menu-ui-hd-wide-v1-7-1` — 1,787 textures (`164` widescreen extensions)
  - `hd-fighter-portraits-v1-0-1` — 2,184 Select/Story/loading portraits
  - `hd-fighters-v1-1-0` — 218 main 3D fighter atlases & injury maps
  - `hd-textures-high-v1-1-0` — 9,581 Story Mode clothing, hair, tattoo, jewelry & shop icon textures
- **Spanish Translation Included (ZARF):** Automatically enabled when your Switch system language is Spanish (or forced via `DEFJAM_LANG=es`). The Web Installer rebuilds all 5 patched files directly in your browser from 28 binary `.djd` deltas alongside 162 4× HD Spanish textures.
- **In-Game Mod Menu (`Hold Minus (-) for 1s`):** Live toggles for **Unlock Everything** (all 74 fighters, venues, and 10,000 pts purely in RAM without touching your real SD save), FPS counter, AF, RCAS sharpening, LOD bias, 16:9/4:3 Widescreen, HD Rumble, Nintendo/Xbox button layout, and Beatbox song shortcuts—with automatic clean restart when needed.
- **Custom Beatbox Soundtrack:** Drop up to **27** `.mp3`, `.flac`, `.ogg`, or `.wav` tracks into `sdmc:/switch/defjamx_re/songs/` and skip/restart songs on the fly using `R3 + D-Pad Right / Left`.
- **Up to 4-Player Local Multiplayer:** Full support for Handheld, Pro Controller, Dual Joy-Con, and sideways Single Joy-Con with persistent player slot assignment and native **HD Rumble**.

---

## 📁 Installation (Nintendo Switch)

1. **Prepare Your Package (Web Installer):**
   - Open the **[Def Jam: Fight for NY Remastered Web Installer](https://markaurel13.github.io/defjamHD_nx/)** in your browser (runs 100% locally—your game files are never uploaded).
   - Drop your own legal **USA (NTSC-U)** Xbox copy (`.iso`, `.xiso`, or extracted folder containing `default.xbe`, SHA-256 `31cc0d11...`).
   - Toggle the included **ZARF Spanish translation**, any of the **4 HD texture packs**, optional **custom Beatbox songs**, and your initial **`defjamx_env.txt`** settings.
   - Choose one of the three output options:
     - **Direct install to microSD / folder** *(Chrome, Edge, Brave)*
     - **Streaming ZIP64 download** (`defjamx_re_switch.zip`) — extract into `sdmc:/`
     - **Quick Update ZIP** (`defjamx_re_update.zip`) — updates `defjamx.nro` + `LICENSES.txt` without re-selecting your ISO

2. **Manual Updates (`defjamx.nro`):**
   - Download the latest `defjamx.nro` from **[Releases](https://github.com/markaurel13/defjamHD_nx/releases)** (already bundled when using the Web Installer) and copy it to `sdmc:/switch/defjamx_re/defjamx.nro`.

Your microSD card directory structure should look like this:

```text
sdmc:/
└── switch/
    └── defjamx_re/
        ├── defjamx.nro                    # Latest Switch executable
        ├── defjamx_env.txt                # Initial runtime settings (GPU, AF, LOD, pack order)
        ├── modmenu.cfg                    # Saved in-game Mod Menu preferences (created automatically)
        ├── LICENSES.txt                   # Third-party license notices
        ├── game/                          # Extracted Xbox NTSC-U disc files (default.xbe, assets/, audio/, movies/...)
        ├── mods/                          # Optional HD texture & language packs
        │   ├── es-zarf/                   # ZARF Spanish translation (patched game/ + textures.hdpack)
        │   ├── menu-ui-hd-wide-v1-7-1/    # HD Menus & 16:9 widescreen walls
        │   ├── hd-fighter-portraits-v1-0-1/ # HD Select/Story/loading portraits
        │   ├── hd-fighters-v1-1-0/        # HD 3D fighter atlases & injury maps
        │   └── hd-textures-high-v1-1-0/   # HD Story customization clothing & icons
        └── songs/                         # Optional custom Beatbox tracks (.mp3/.flac/.ogg/.wav, up to 27)
```

> [!TIP]
> Launch **Def Jam: Fight for NY Remastered** from the Homebrew Menu using **title override** (hold **`R`** while starting any installed game) for full RAM access. Do **not** launch in Album / Applet Mode.

---

## 🇧🇷 Tradução Português (Brasil) — Passo a Passo

O port (`v1.0.7+`) tem suporte completo à tradução **PT-BR** (`JJalesTeam-Portuguese_Translation`), incluindo textos, menus, **796 legendas de voz** (`speech_subtitles.txt`), **193 texturas HD/widescreen traduzidas** e o próprio **Mod Menu em PT-BR**, permitindo alternar entre **PT-BR** e **English** direto pelo menu do port.

> Por questões de direitos autorais, este repositório **não** distribui arquivos originais do jogo. A tradução é aplicada localmente sobre uma cópia do seu próprio dump usando patches `.djd` (sem modificar sua pasta `game/` original).

### 1. Requisitos no PC
- **Python 3** instalado ([python.org](https://www.python.org/downloads/)).
- Seu dump já extraído do jogo de Xbox Original (pasta `game/` contendo `default.xbe`, `assets/`, `fonts/`, `screens/`).
- O pacote de tradução **`JJalesTeam-Portuguese_Translation`** (contendo a pasta `pt-br-sanvg/` com `language.ini`, `patches/`, `textures/`, `wide/` e `speech_subtitles.txt`).
- O script [`tools/install_langpack_ptbr.py`](tools/install_langpack_ptbr.py) deste repositório.

### 2. Gerar a pasta do mod no PC
No terminal (PowerShell ou CMD), execute ajustando os caminhos:

```bash
python tools/install_langpack_ptbr.py \
  --game-dir "CAMINHO/PARA/game" \
  --pack-dir "CAMINHO/PARA/JJalesTeam-Portuguese_Translation/pt-br-sanvg" \
  --out-mod-dir "CAMINHO/SAIDA/pt-br-sanvg"
```

O script aplica automaticamente os **57 patches `.djd`**, valida o **SHA-256** de cada arquivo e monta a pasta `pt-br-sanvg/` pronta para o Switch.

### 3. Copiar para o cartão SD do Switch
1. Atualize o port para a **v1.0.7+** (pelo próprio jogo em **L3 + R3 → SISTEMA → Buscar Atualizações**, ou baixando o `defjamx.nro` em **[Releases](https://github.com/lemooz/dfjamny-nx/releases)**).
2. Copie a pasta `pt-br-sanvg` gerada para:
   ```text
   sdmc:/switch/defjamx_re/mods/pt-br-sanvg/
   ```
3. *(Opcional)* Se o seu `sdmc:/switch/defjamx_re/defjamx_env.txt` tiver `DEFJAM_LANG=en`, remova ou comente (`#DEFJAM_LANG=en`) para o menu controlar o idioma.

### 4. Escolher o idioma no Switch
- Abra o jogo: com `mods/pt-br-sanvg/game/default.xbe` presente, o port inicia em **PT-BR** automaticamente.
- Para alternar entre **PT-BR** e **English** a qualquer momento: pressione **L3 + R3** → aba **SISTEMA** → **Idioma do Jogo** (`PT-BR` / `English`) e reinicie pelo próprio menu.

---

## 🎮 Controls & Shortcuts

The default face-button layout follows **Nintendo labels** (`A→A`, `B→B`, `X→X`, `Y→Y`). You can switch live to the **Xbox positional layout** (`B→A`, `A→B`, `Y→X`, `X→Y`) inside the Mod Menu (`Sistema → Disposición Botones`).

| Switch Input | Xbox Equivalent (Default) | Notes |
| :--- | :--- | :--- |
| **Left Stick / D-Pad** | Left Stick / D-Pad | Movement / Menu Navigation |
| **Right Stick** | Right Stick | Camera / Controls |
| **`A` / `B` / `X` / `Y`** | `A` / `B` / `X` / `Y` *(Nintendo)* | Switchable live to Xbox positional (`B/A/Y/X`) |
| **`L`** | `White` | Left shoulder action |
| **`R`** | `Black` | Right shoulder action |
| **`ZL`** | `LT` (Left Trigger) | Left trigger |
| **`ZR`** | `RT` (Right Trigger) | Right trigger |
| **`Plus (+)`** | `Start` | Start / Pause Menu |
| **`Minus (-)`** | `Back` | Tap: Back · **Hold (1s): Open / Close Mod Menu** |
| **`L3` / `R3`** *(Stick Clicks)* | `L-Thumb` / `R-Thumb` | Thumbstick clicks / Beatbox combo |

### Special Shortcuts

| Shortcut | Action |
| :--- | :--- |
| **Hold `Minus (-)` (1s)** | Open / close the in-game **Mod Menu** |
| **`L + R + D-Pad Down`** | Toggle the **FPS & frame-time overlay** |
| **`R3 + D-Pad Right`** | Skip to the next **Beatbox** track |
| **`R3 + D-Pad Left`** | Restart / previous **Beatbox** track |

*Single Joy-Con held sideways is automatically remapped for 3–4 player sessions.*

---

## 🎛️ Mod Menu & Configuration

Hold **`Minus (-)` for 1 second** at any time to open the on-demand **Mod Menu** (settings persist to `sdmc:/switch/defjamx_re/modmenu.cfg`):

- **Juego:** Unlock Everything in RAM *(74 fighters, all venues & 10,000 pts — never modifies your SD save)*, Beatbox song shortcuts (`R3 + D-Pad`).
- **Video:** FPS counter, Anisotropic Filtering (`1×–16×`), RCAS sharpening, Mipmap LOD Bias, Widescreen `16:9 / 4:3`.
- **Sistema:** HD Rumble toggle, Button Layout (`Nintendo` / `Xbox`).

Initial boot defaults (`DEFJAM_GPU_MHZ`, `DEFJAM_AF`, `DEFJAM_LOD_BIAS`, `DEFJAM_TEXTURE_PACKS`, `DEFJAM_LANG`, `RECOMP_FPS_LOG`) are configured in `sdmc:/switch/defjamx_re/defjamx_env.txt` and generated automatically by the Web Installer.

---

## 🛠️ Building from Source

### Prerequisites
- [devkitPro](https://devkitpro.org/) with `devkitA64`, `libnx`, and `deko3d`
- `cmake`, `ninja`, and Python 3

### 1. Build `defjamx.nro` (Deko3D)
```bash
./switch/build_dk.sh
```
Or for incremental rebuilds once `build-switch-dk/` is configured:
```bash
cmake --build build-switch-dk -- -j$(nproc)
```
The compiled executable is generated at `build-switch-dk/defjam_recomp.nro` and must be copied to:
```text
sdmc:/switch/defjamx_re/defjamx.nro
```

> [!WARNING]
> Do **not** run `tools/regen.sh` without a backup: `gen/` contains manual fixes and stubs.

### 2. Local Web Installer & Release Sync
```bash
# Run the Web Installer locally (auto-detects the 4 HD packs in switch_sd/ with zero duplication)
python3 tools/serve_installer.py --open

# Update docs/release/defjamx.nro + manifest.json SHA-256 after a new build
python3 tools/sync_installer_release.py
```
See [docs/HOSTING_HDPACKS.md](docs/HOSTING_HDPACKS.md) for deploying the Web Installer on GitHub Pages with 1-click HD pack hosting.

---

## 🙏 Credits & Upstream

- **Switch Remastered Port & Web Installer:** **markaurel13 / Boss Shifu**
- **Upstream Switch Port:** [R-drg/defjam-sw](https://github.com/R-drg/defjam-sw)
- **Def Jam Recompiled & HD Texture Packs:** [vyanhursky/DefJamFFNY-recomp](https://github.com/vyanhursky/DefJamFFNY-recomp) *(artwork licensed CC BY-NC 4.0)*
- **Spanish Translation:** [ZARF (MOD-ZARF)](https://github.com/MODZARF/Parche-textos-en-espanol-DJFFNY-Compatible-con-Xbox-360) *(CC BY-NC-SA 4.0 / MIT)*
- **Base Static Recomp Architecture:** [antoxa2584x/nfsu2-sw](https://github.com/antoxa2584x/nfsu2-sw) & [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp)
- **Emulation References:** [xemu](https://github.com/xemu-project/xemu) *(LGPL-2.1)*
- **Web Installer Lineage:** [StevensND/nfsmw-nx-installer](https://github.com/StevensND/nfsmw-nx-installer)
- **Switch Graphics & SDK:** [fincs/deko3d](https://github.com/fincs/deko3d) & [devkitPro / libnx](https://github.com/switchbrew/libnx)

See [NOTICE.md](NOTICE.md) for full third-party attribution and license details.

---

## ⚖️ Legal Notice

This repository contains **no copyrighted game assets, ROMs, ISOs, XBEs, or game binary data**. You must provide your own legally obtained copy of **Def Jam: Fight for NY (Xbox NTSC-U)** to run or build this project.
*Def Jam: Fight for NY* is © 2004 Electronic Arts Inc., developed by AKI Corporation. This is an unofficial fan project and is not affiliated with or endorsed by Electronic Arts, AKI Corporation, Def Jam Recordings, Microsoft, or Nintendo.
