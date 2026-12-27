<div align="center">

# FaberODST

**Native 64-bit Vulkan Halo 3: ODST PC wrapper & launcher for [FaberOnline](https://github.com/SutlabSol/FaberSuite) (`Suite\FaberODST\FaberODST.exe`).**

[![Latest Release](https://img.shields.io/github/v/release/SutlabSol/FaberODST?label=release&color=2ea44f)](https://github.com/SutlabSol/FaberODST/releases/latest)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0078D6)](#installation)
[![License: AGPL-3.0-or-later](https://img.shields.io/badge/license-AGPL--3.0--or--later-blue)](LICENSE)

</div>

---

## Overview

**FaberODST** integrates the native 64-bit Vulkan Halo 3: ODST PC engine (`odst_probe.exe`) into **FaberOnline** (`FaberOnline.exe`) with one-click GitHub installation, Steam Workshop (`976730`) discovery, `halostats.cc` identity/achievement sync via **`FaberOnlineLite64.dll`**, and CGNAT-friendly Firefight/Campaign multiplayer (`game_id=4`, `FaberTunnel`).

## Features

- **Campaign & Firefight in High-FPS Vulkan:** Launch in PC Enhanced mode or Authentic Xbox 360 mode (`640p Pure` or `HD 360`).
- **8–16 Player Firefight & Campaign Co-op:** Expanded co-op/Firefight capacity (`ODST_MAX_PLAYERS=4|8|16`, default `16`; Start Menu **Max Co-op / Firefight Players** selector) with safe `0.8f` WU radial ring spawn wrapping for players 5–16 and wrapped starting profile slots. Forced to `4` players in Authentic Xbox 360 Pure mode (`ODST_XBOX360_PURE=1`).
- **Layer 1 `Select Map -> XBOX | MCC` Picker:** Browse installed Xbox 360 maps alongside local Steam MCC Halo 3: ODST maps and Steam Workshop (`976730`) mods using an async `IFileOpenDialog` folder picker (`PORT_HOST_IMPORT`), launching matched retail MCC Campaign (`c100/c200/h100/l200/l300`) and Firefight (`sc100..sc150`) scenarios straight into the lobby.
- **Layer 2+ MCC v13 Runtime & Probe Inspector:** 64-bit tag arena loader (`address_token << 2` fixup), `port_texture_convert_linear_pc` linear BC1/BC7/RGBA8 PC texture conversion, safe `'daeh'`/v13 cache guard, live `H3SP` v2 `rmt2` shader-pack template remapper, `shared.map` secondary resource streaming, 9-group v11/v13 schema delta audit, and external FMOD FSB5/Vorbis sample indexing.
- **3D Armor Shoulder Emblems & `[Alt+F1]` Overlay:** Direct IPC to FaberOnline's curved 360 overlay (`Local\FaberOnline_OverlayEmblem_<pid>`, `_OverlayServiceRecord_<pid>`, `_OverlayGuide_<pid>`).
- **Native Server Browser & Packaging Tools:** Ships `odst_probe.exe`, `shaderpack.exe`, `xex2pe.exe`, `xiso.exe`, pipeline keys, and Halo 3/ODST fonts.

## Bring Your Own Game Data

No copyrighted game files ship in this repository or its releases. Supply your own legally owned **Halo 3: ODST Xbox 360 disc image** (`.iso`) or local **Steam MCC** install:

- Xbox 360 files: `GAME MAPS\halo3_odst_xbox360\` (`default.xex` + `maps\`)
- Steam MCC subpath: `<MCC>\halo3odst\maps`
- Steam Workshop (`976730`): auto-detected by FaberOnline (`HALO_FABER_WORKSHOP_DIR`)

## Installation

Install automatically from **FaberOnline** (click **INSTALL EDITION** on the **HALO 3: ODST** card), or extract `FaberODST-v*-windows-x64.zip` from [Releases](https://github.com/SutlabSol/FaberODST/releases/latest) into `<FaberOnline>\Suite\FaberODST\`.

## Launch Gate

`FaberODST.exe` expects to be launched by `FaberOnline.exe` (`HALO_EXTERNAL_LAUNCHPAD=1` + live `HALO_FABERLIVE_OVERLAY_PID`). Running standalone exits with code `78` and redirects to `FaberOnline.exe --launch faberodst`.

## Building & Packaging

```powershell
$env:PATH = "C:\Program Files\LLVM\bin;$env:PATH"
python build.py         # Compile FaberODST.exe launcher + copy banner.jpg + write version.txt
python build.py --zip   # Also package dist/FaberODST-v<ver>-windows-x64.zip + dist/SHA256SUMS.txt
```

## License & Credits

Licensed under **GNU AGPL-3.0-or-later** (see [`LICENSE`](LICENSE)). Unofficial fan project, not affiliated with Microsoft, Halo Studios, or Bungie.
