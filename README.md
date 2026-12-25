# FaberODST (HALO 3: ODST)

Sister repository for **HALO 3: ODST** inside **FaberOnline Suite** (`Suite\FaberODST\FaberODST.exe`).

- **Branch:** `testing`
- **Master Server `game_id`:** `4`
- **Architecture:** `x86_64-pc-windows-msvc`
- **Xbox / 360 Disc Dir:** `GAME MAPS\halo3_odst_xbox360\` (`default.xex` + `maps\`)
- **Steam MCC Subpath:** `<MCC>\halo3odst\maps`
- **Upstream Target:** Clean-room ReXGlue X360 recomp or future OpenODST (license-verified)
- **Planned Scope:** Target: Campaign + Firefight, VISR 4K/high-FPS, Steam MCC + X360 ISO, game_id=4, CGNAT FaberTunnel

## Build

```powershell
$env:PATH = "C:\Program Files\LLVM\bin;$env:PATH"
python build.py
```

## Launch Gate

Requires launching from `FaberOnline.exe` (`HALO_EXTERNAL_LAUNCHPAD=1` + live `HALO_FABERLIVE_OVERLAY_PID`). Standalone execution exits with code `78` and redirects to `FaberOnline.exe --launch faberodst`.
