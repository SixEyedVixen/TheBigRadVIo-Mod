# TheBigRadVIo

Custom in-game radio mod for **GTA VI** (Xbox Series build `1.0.2.1`) on **VODKA**, **Larp More Better** (`v0.6.3`), and **Tequila** (`main`). Replaces the **WKTT** radio slot with **Spotify**, **YouTube Music** (`ytm-rs` or **YTMDesktop**), or **local music** — complete with native radio-wheel metadata, spatial audio, headphones, portable speakers, traffic radio, live settings, and full controller support.

![TheBigRadVIo on the GTA VI radio wheel: the YT Music Radio station with the song title, artist and volume slider](assets/screenshots/radio-wheel.webp)

> Fork of [alexguale0508/LARP-SpotifyRadio](https://github.com/alexguale0508/LARP-SpotifyRadio) (`v2.0.1`), extended with `ytm-rs` support, the `2.1.0` feature suite, and `Larp More Better` / `Tequila` compatibility.

[Download Latest Release](https://github.com/SixEyedVixen/TheBigRadVIo-Mod/releases/latest) · [Install Guide (EN/ES)](INSTALL.txt) · [Changelog](CHANGELOG.md) · [ytm-rs Guide](docs/ytm-rs-integration.md) · [Credits & Licenses](CREDITS.md)

---

## Features

- **Four audio sources — switchable live in-game:**
  - **Spotify desktop** (`Mode=app`)
  - **YouTube Music via `ytm-rs`** (`Mode=ytmrs`) — reads Windows media session + window title with its own `[YTMRs]` volume, autoplay, and popup settings
  - **YouTube Music via YTMDesktop** (`Mode=ytmdesktop`) — reads GSMTC + window caption with its own `[YTMDesktop]` settings
  - **Local music folder** (`Mode=folder`) — MP3, FLAC, WAV, M4A, MP4, AAC, WMA, and OGG Vorbis with ReplayGain tags and background EBU R128 loudness caching (`loudness.txt`)
- **Live tray settings window:** While the game runs, a system-tray icon opens a settings UI for source, volume, spatial audio, controls, vehicles, and display options. Edits to `TheBigRadVIo.ini` (from the UI or a text editor) apply live without restarting.
- **No virtual audio cable required:** When no `SilentEndpointId` is saved, the mod lowers the player to `0.1%` in the Windows Volume Mixer while capturing it cleanly in 32-bit float and boosting it back — restoring the original mixer level on source switch, exit, or next launch after a crash. (A saved `SilentEndpointId` still uses the dedicated silent-output method.)
- **Spatial audio & devices:** Shared ViceHook / VISE spatial mixer with configurable interior/exterior gain, low-pass cutoff, and exterior range (default `35 m`). Works inside vehicles, in stereo through headphones/AirPods, and in 3D world space from portable radios/speakers.
- **Native radio-wheel integration:** Live title and artist updates right inside the original wheel (even while it stays open), custom station name (`[Station] Name`), and custom artwork (`logo.png` beside `TheBigRadVIo.ini`). Follows WKTT automatically even when more than 22 stations are unlocked or the count changes mid-session.
- **Vehicles & world immersion:** Auto-tune on vehicle entry (`AutoTune=1`), double-tap exit (`F` / `Y` / `Triangle`) to keep the radio playing outside (`OutsidePlayback=DoubleTap`), and nearby NPC traffic randomly playing the station (`NpcRadio=1`, `NpcChance=10`).
- **Controller & keyboard presets:** Works with XInput pads plus native DualSense, DualSense Edge, and DualShock 4. Includes `Standard`, `Classic`, and `Custom` presets, seek, track repeat, shuffle, in-game source cycling, optional `AnytimeChords`, and a compact control/status HUD (`[Card] Hud=1`).
- **Auto-launch & update check:** Optional player auto-launch (`LaunchPlayer=1`) and once-a-day GitHub release check (`[Updates] Check=1`).

---

## Compatibility (build `1.0.2.1`)

Requires **Windows x64**, game resources for build `1.0.2.1` (`1794606036`, `0x0B06D000`), and either **ViceHook** or **VISE**. Desktop streaming sources (Spotify, YTMDesktop, `ytm-rs`) require WASAPI process loopback (Windows build `20348+`). Linux/Proton is not supported yet.

| Runner | Installer | Notes |
| --- | --- | --- |
| **VODKA** (upstream & custom forks) | Auto-detected (`vodka.exe`) | `ViceHook.dll` sorts before `zTheBigRadVIo.dll` and is treated as the ASI host automatically. |
| **Larp More Better (`v0.6.3`)** | Auto-detected (`larp.exe`) | `ViceHook.dll` loads before `zTheBigRadVIo.dll`. If you run `.asi` mods beside `ViceHook.dll`, set `LARP_PLUGIN_HOST=ViceHook.dll`. With VISE, avoid `winmm.dll` proxy clashes with LMB's MFG Unlocker. |
| **Tequila (`main`)** | Auto-detected (`tequila.exe`) | `ViceHook.dll` is in `ASI_HOSTS` and loads before `zTheBigRadVIo.dll`. If using `mods\load-order.txt`, list `ViceHook.dll` first. |

---

## Audio Sources

| Source | `Mode` | Requirements |
| --- | --- | --- |
| **Spotify desktop** | `app` | Play on **This computer**. Volume Mixer silencing works automatically; or configure a silent endpoint in the installer. |
| **ytm-rs** | `ytmrs` | Install and run [`ytm-rs`](https://github.com/grapedjuice/ytm-rs) separately with media controls enabled. Uses its own `[YTMRs]` section (`MasterVolume`, `AutoPlayOnTune`, `Popups`). |
| **YTMDesktop** | `ytmdesktop` | Install and run the YTMDesktop app (browser tabs are unsupported). Uses its own `[YTMDesktop]` section. |
| **Local music** | `folder` | Point `Folder=` to your music directory. Supports MP3, FLAC, WAV, M4A, MP4, AAC, WMA, and OGG Vorbis. No internet or external player needed. |

---

## Quick Start

1. Download **`TheBigRadVIoSetup.exe`** (or **`TheBigRadVIo-<version>.zip`**) from [Releases](https://github.com/SixEyedVixen/TheBigRadVIo-Mod/releases/latest).
2. Close your game runner (`vodka.exe`, `larp.exe`, or `tequila.exe`) and any TheBigRadVIo helper processes, then run **`TheBigRadVIoSetup.exe`**.
   - The installer bundles its own Node.js runtime — no Node.js, Git, or Visual Studio needed.
3. Select your runner folder (and game folder if prompted), pick **ViceHook** or **VISE**, and choose your music source.
4. Click **Install** (or **Update** / **Change loader**).
5. Launch the game and tune to the custom station on the radio wheel. Use the system-tray icon anytime to adjust settings live.

To uninstall, close the runner and click **Uninstall** in `TheBigRadVIoSetup.exe` — verified original game resources are restored automatically when no registered runner still uses them.

See [INSTALL.txt](INSTALL.txt) for the full bilingual (English / Spanish) guide.

---

## Controls

Controls apply while the game is focused and the custom station is selected and highlighted on the open radio wheel. Song skip and the volume slider also work on the game's own stations. Keyboard shortcuts also work anytime with **`Ctrl+Alt`**.

| Action | `Classic` (new installs) | `Standard` | Keyboard |
| --- | --- | --- | --- |
| Next / Previous track | `B` / `X` | `RB` / `LB` | `L` / `J` |
| Play / Pause *(hold 2 s: repeat)* | `L3` | `L3` | `K` |
| Volume Up / Down | hold `D-Pad Left` + `Up` / `Down` | the same, or `Y` / `B` | `U` / `M` |
| Seek Forward / Back | `RT` / `LT` | `RT` / `LT` | `]` / `[` |
| Toggle Shuffle | `R3` | `R3` | `Home` |
| Cycle Source | `View` | `X` | `Page Down` |

**Song skip on the game's stations:** open the radio wheel on any of the game's own stations and press **`B`** for the next song or **`X`** to start the current one again (`L` / `J` on the keyboard). The game's stations can't go back to an earlier song. With the `Standard` layout only the keys work there, because `RB` / `LB` change the station. `StationSkip=0` in `[Controls]` turns it off.

**Volume slider:** on **any** station, hold **`D-Pad Left`** and press **`D-Pad Up` / `Down`**, or hold **`Q`** and press **`Up` / `Down`**. A slider under the song shows the level. On the game's stations it changes the game's own radio volume in steps of 10%, and with the `Standard` layout `Y` / `B` work too. If you also have the separate `RadioVolume.asi` plugin, that one is used instead.

- PlayStation pads use the same positions (`B` is Circle, `X` is Square, `Y` is Triangle, `View` is Share / Create).
- Set `Preset=Standard` for the `RB` / `LB` layout, or `Preset=Custom` to define your own masks in `[Controls]`.
- Set `AnytimeChords=1` to control playback with the wheel closed by holding **`View` / `Share`**.
- Manual on-foot receiver toggles: **`Ctrl+Shift+H`** (headphones) and **`Ctrl+Shift+P`** (portable radio/speaker).

---

## Key Settings (`mods\TheBigRadVIo.ini`)

Most options apply **live** while playing (toggling `[Controls] Enabled` or `[PersonalRadio] Enabled` requires a restart):

| Section | Key(s) | Purpose |
| --- | --- | --- |
| `[Source]` | `Mode`, `Cycle`, `Folder`, `Shuffle`, `Subfolders` | Active source, wheel cycle list, and local folder options |
| `[Source]` | `Silence`, `MixerLevel`, `LaunchPlayer` | `auto` / `mixer` / `endpoint` silencing, mixer level (`0.1%`), and auto-launch |
| `[Source]` | `ReplayGain`, `Loudness`, `RepeatCount` | Local loudness normalization (`track`/`album`/`off`) and repeat count (`0` = infinite) |
| `[Station]` | `Name` | Custom wheel name for all sources; drop a square `logo.png` beside the INI for custom artwork |
| `[Vehicle]` | `AutoTune`, `OutsidePlayback`, `NpcRadio`, `NpcChance` | Auto-tune on entry, `DoubleTap` / `Always` / `Never` outside playback, and traffic radio |
| `[Spatial]` | `InteriorVolume`, `ExteriorVolume`, `MaxDistance`, `ExteriorCutoffHz`, `RadioVolume`, `TargetRms` | Spatial mix, range (`35 m`), muffling, Spotify/local volume, and RMS levelling |
| `[YTMRs]` / `[YTMDesktop]` | `MasterVolume`, `AutoPlayOnTune`, `Popups` | Per-app volume (`0–200%`), first tune-in autoplay, and notifications |
| `[Behavior]` | `PauseOnFocusLoss` | Pause playback when alt-tabbing away (`0`/`1`) |
| `[UI]` / `[Card]` | `TrayIcon`, `Hud`, `Enabled`, `X`, `Y`, `Size`, `Opacity` | Tray settings icon, control HUD strip, and optional desktop track card |
| `[Controls]` | `Preset`, `AnytimeChords`, `StationSkip`, `SeekSeconds`, `*Key`, `ExitKey` | Button preset, closed-wheel chords, seek step, and keybindings |
| `[RadioVolume]` | `Enabled`, `PadUp`, `PadDown`, `KeyUp`, `KeyDown` | Volume of the game's own stations from the radio wheel |
| `[Updates]` | `Check` | Once-a-day GitHub release check (`0`/`1`) |

---

## Troubleshooting & Building

- **No audio from Spotify / YTMDesktop / `ytm-rs`:** Confirm the player is actively outputting audio, isn't muted inside the app itself, and (if using a saved `SilentEndpointId`) is still routed to that silent device.
- **Station stuck on WKTT / silent:** Make sure your game build is `1.0.2.1` (`1794606036`) and check `mods\TheBigRadVIoDesktop.log` / `mods\TheBigRadVIoAudio.log`. On Tequila, verify `ViceHook.dll` loads before `zTheBigRadVIo.dll`.
- **Station never appears on Larp More Better or Tequila (`2.1.0-ytmrs.4` and older):** the runner's `LARP_TTAS_SPINFIX` option stopped the mod from starting. Update to `2.1.0-ytmrs.5`. To stay on an older version, turn the option off instead; in Larp More Better, add this at the end of `lmb.toml`:

  ```toml
  [overrides]
  LARP_TTAS_SPINFIX = "0"
  ```

- **Reporting issues:** Use the installer's **Diagnostics** export (preferred over raw personal logs) and include your game build, runner, loader, and source on [GitHub Issues](https://github.com/SixEyedVixen/TheBigRadVIo-Mod/issues).
- **Build from source:** Run `build.cmd` and `installer\Build.ps1`, or trigger [`.github/workflows/release.yml`](.github/workflows/release.yml) on a `v*` tag. See [installer/README.md](installer/README.md).

---

## Documentation

- [ytm-rs source integration](docs/ytm-rs-integration.md)
- [Audio pipeline & ViceHook / VISE parity](docs/Audio-ViceHook-VISE.md)
- [Personal devices (headphones & portable speakers)](docs/Personal-radio.md)
- [Native metadata & YTMDesktop integration](docs/PR5-sardinecat-integration.md)
- [Installer build & verification](installer/README.md)

## Credits & License

- Based on [LARP-SpotifyRadio](https://github.com/alexguale0508/LARP-SpotifyRadio) by [**Alex Guale Muñoz**](https://github.com/alexguale0508), with contributions from SardineCat, Yannam-Builds, Yuykkk, letilav0 (VISE), Nipeno, and Codex.
- `2.1.0` features inspired by [GTA6 Custom Radio](https://github.com/kunaiss/GTA-6-Custom-Radio-Station).
- `ytm-rs` support targets the external [ytm-rs](https://github.com/grapedjuice/ytm-rs) desktop app by **grapedjuice**.
- Licensed under [GPL-3.0-or-later](LICENSE). See [CREDITS.md](CREDITS.md) for full attributions and third-party notices.
