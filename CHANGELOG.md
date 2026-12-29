# Changelog

## 2.2.3

- **Skip songs on the game's own stations**, with the same buttons as on yours: on the open radio wheel, `B` / `L` plays the next song and `X` / `J` starts the current one again. With the `Standard` layout only the keys work there, because `RB` / `LB` change the station. `[Controls] StationSkip=0` turns it off.
- `Y` / `B` no longer change the volume of the game's stations in the `Classic` layout, where `B` skips. Hold D-Pad Left and press Up / Down instead.
- Fix a likely cause of game crashes (`0xc0000374`) with no controller connected, or after one disconnected. The mod looked for PlayStation pads through an old Windows feature that crashed inside the game. It now reads DualShock 4, DualSense and DualSense Edge directly.
- The loader's log now says so when `[Controls] Enabled=0` turns off the track buttons and the volume slider.
- Fix the radio not working in Tequila's native version. The helper app rejected its folder layout (`native\tequila.exe` with `mods` one folder up) and quit, with `Bridge rejected` in `TheBigRadVIoDesktop.log`.

## 2.2.2

- Fix the volume slider appearing on the weapon wheel in 2.2.1, where its buttons also changed the game's radio volume. It now shows on the radio wheel only.
- Fix the song title missing from the radio wheel, with only the artist showing, after tuning to the station while the radio was off. It came back only after changing station or pausing.
- Fix your song title and artist staying on the wheel after switching to a station that has nothing playing.
- Correct the credits and other text that the rename in 2.2.0 had changed by mistake. Alex Guale Muñoz created Spotify Radio, the mod TheBigRadVIo is based on.

## 2.2.1

- Fix the volume slider missing on the game's own stations while on foot. It only worked there on TheBigRadVIo's station.

## 2.2.0

- **The mod is now called TheBigRadVIo.** Its files, folders, logs, settings window and installer use the new name, with a new logo. **Update** in the new installer renames an existing installation and keeps your settings; the previous names are listed in `Install.mjs`. If you copied the files by hand, delete the old `zSpotifyRadioTrial.dll` (or `SpotifyRadioVise.asi`), `SpotifySpatialAudio.exe` and `SpotifyRadioMetadata.exe`, and rename `SpotifyRadio.ini` to `TheBigRadVIo.ini`. The station that plays Spotify is still called Spotify Radio on the wheel.
- Versions are plain numbers from here on (2.2.0 instead of 2.1.0-ytmrs.6).
- **Volume slider on the radio wheel.** While the wheel is open, a slider under the song shows the volume of the station: the game's media volume on its own stations, the source's own volume (up to 200 %) on TheBigRadVIo. Hold **D-Pad Left** and press **D-Pad Up / Down**, or hold **Q** and press **Up / Down**. This works in every controller layout and replaces the corner strip from 2.1.0-ytmrs.4. **Y / B** still work on the game's stations.
- New installs use the **Classic** layout: **B / X** skip tracks. In Standard, RB / LB skip tracks while the wheel also uses them to change station. Existing settings are kept.
- The installer's runner **Browse** button now asks for `vodka.exe`, `larp.exe` or `tequila.exe` instead of a folder, says what is left to do, and finds the game folder from VODKA's and Larp More Better's own settings.

## 2.1.0-ytmrs.5

- Fix the station never loading on **Larp More Better** and **Tequila** with their default settings. Both replace the game's lock routine at startup (`LARP_TTAS_SPINFIX`), which the mod took for an unknown game build and refused to start. It now recognizes the replacement and uses it. The log says so, or names the lock routine when it really is unknown.

## 2.1.0-ytmrs.4

- **Radio volume for the game's own stations.** On the open radio wheel, hold **D-Pad Left** or **Q** and press **Y / B** or **Up / Down** to move the game's media volume in steps of 10 %. A small strip shows the level (`[Card] Hud`). On Spotify Radio the arrow keys change that source's own volume. Works with ViceHook and VISE; `[RadioVolume]` turns it off or changes the buttons. Based on RadioVolume by LoronsoDev, with offsets from SpurgtFuglen (both MIT).
- Fix a player staying at 0.1 % in the Windows Volume Mixer when it closed before its level was restored. The level stays in `SpotifyMixerRecovery.ini` until that player is seen again, and setup restores it before uninstalling or changing the loader.
- Fix near-silent playback in Volume Mixer mode when the player uses more than one audio process. That mode now also honours `OutputEndpointId` and falls back to polling when event-driven capture is unavailable.
- Close `.ogg` files that are not valid Vorbis only once, instead of twice.
- Fix custom logos: they now work with VISE and `bin/mods` installs, return after setup changes the artwork, survive an interrupted change, and no longer block setup for other runners that share the game folder.
- Traffic radio is no longer muted by the last car's switched-off radio.
- The settings window keeps folder and station names in any language, notification switches and the media card apply while playing, and Spotify and local music go up to 200 %.
- `Mode=local` and `Mode=youtube-music-desktop` work in every part of the mod.
- The update notice shows in game without `StationNotifications=1`. The built-in version is correct again, and the release workflow stops when it differs from the tag.

## 2.1.0-ytmrs.3

- Fix a `GET_CLOSEST_VEHICLE` (`0xC9BAE7E4AD0BA2FC`) crash and deadlock on build `1.0.2.1` (`1794606036`) when traffic radio (`NpcRadio=1`) is enabled. Install two signature-verified null-guard relays inside the native (`0x4AAD51E` after `0x4EB3780`, and `0x4BEBB60` after `0x4DA10F0`) so invalid/streaming vehicles or occupants are skipped cleanly instead of faulting while holding `nativeLock` (`0xAAD44E0`). If the signatures do not match another build, traffic radio disables calling the unguarded native.
- Fix `LB + RT` / `LB + LT` (switching weapons in the same slot on the shared quick-select wheel `0x2c790e9c`) also seeking music. Suppress `SeekForward` / `SeekBack` while `LB` is held (and all unbound-`LB` wheel pad actions in `Classic` preset), including when `LB` is released slightly before `RT` / `LT`, and add regression tests to `verify-features.cpp`.

## 2.1.0-ytmrs.2

- Recognize `tequila.exe` as a supported runner in `RunnerIdentity.cs` and `Install.mjs` (blocks installs while `tequila` / `tequila-launcher` is running, without blocking on `tequila-mods`).
- Document compatibility and load-order notes for **Larp More Better (`v0.6.3`)** and **Tequila (`main`)** on build `1.0.2.1` (`1794606036`, `0x0B06D000`).

## 2.1.0-ytmrs.1

Features modelled on [GTA6 Custom Radio](https://github.com/kunaiss/GTA-6-Custom-Radio-Station), written for this mod. Tested in game with ytm-rs on ViceHook: the station loads and plays. Please report any feature that misbehaves.

- **Settings window.** While the game runs, a tray icon opens a settings window for the source, sound, controls, vehicle and display options. It writes only the values you change in `SpotifyRadio.ini`. `[UI] TrayIcon=0` hides the icon.
- **Settings apply while playing.** The plugin and both helpers notice edits to `SpotifyRadio.ini`, from the window or a text editor, and apply them without a restart: source, volume, spatial mix and range, controls, vehicle options, station name, pause rules and the card. Turning controls or personal radios on or off still needs a restart.
- **No inaudible output needed.** With no `SilentEndpointId` saved, the player stays on your normal output and is lowered to 0.1 % in the Windows Volume Mixer while the mod records it in 32-bit float and raises it back, so quality is kept. Its level is restored when you switch source or the game closes, and after a crash on the next start. `[Source] Silence` and `MixerLevel` change this; a saved `SilentEndpointId` keeps the old behaviour.
- **Launch the player.** `[Source] LaunchPlayer=1` starts Spotify, YTMDesktop or ytm-rs (`PlayerPath` in its section) when it is selected and not running.
- **Switch source in game.** **X / Square / Page Down** on the open wheel cycles through the sources in `[Source] Cycle` that are running or can be launched. The station name and helpers follow without restarting.
- **Controllers and presets.** XInput pads plus DualSense, DualSense Edge and DualShock 4 read directly. `[Controls] Preset` = Standard (RB/LB skip, L3 play/pause, Y/B volume, LT/RT seek, R3 shuffle, X source), Classic (the old B/X layout, chosen automatically for old settings files) or Custom. `AnytimeChords=1` adds View + button with the wheel closed. Keys work on the wheel or with Ctrl+Alt anytime.
- **Seek, repeat and shuffle.** LT/RT seek by `SeekSeconds`. Holding play/pause for 2 s repeats the current track (`RepeatCount` times, 0 = until turned off). Shuffle toggles for the session. Desktop players use their Windows media controls for these.
- **Loudness.** Local files use ReplayGain tags (`[Source] ReplayGain` = track, album or off). Files without tags are measured once in the background (EBU R128) and cached in `loudness.txt`.
- **Local formats.** MP4 and OGG Vorbis (via stb_vorbis) join MP3, FLAC, WAV, M4A, AAC and WMA.
- **Vehicles.** `[Vehicle] AutoTune` tunes a car to the station when you get in. `OutsidePlayback=DoubleTap` turns the radio off when you leave; double-tap exit (F / Y) to keep it playing outside. `NpcRadio` / `NpcChance` let nearby traffic play the station through the same spatial mixer.
- **Pause rules.** `[Behavior] PauseOnFocusLoss=1` treats alt-tabbing like the pause menu.
- **Your own branding.** `[Station] Name` names the station. A square `logo.png` next to `SpotifyRadio.ini` replaces the artwork; it is written to the game after the game closes and shows from the next launch.
- **HUD.** A small strip shows volume, repeat, shuffle and the controls after each action (`[Card] Hud`).
- **Update check.** Once a day the metadata helper asks GitHub for the newest release of this fork and shows a notice in game when one is newer. It sends only a generic client name. `[Updates] Check=0` turns it off.
- The repository is now [SixEyedVixen/TheBigRadVIo-Mod](https://github.com/SixEyedVixen/TheBigRadVIo-Mod); GitHub redirects the old address.
- Follow WKTT when its position moves during play, so the music no longer stops when the unlocked station count changes mid-session.
- Not included: injecting audio into the game's own audio engine. The reference does this through unlicensed engine hooks; this release keeps the shared spatial mixer, which also plays traffic radio.

## 2.0.1-ytmrs.2

- Fix the station staying named WKTT with no sound once the game has more than 22 radio stations unlocked. The mod now accepts 22 or more and looks up the position of WKTT instead of assuming index 20.
- Log what the mod is waiting for (station count, unlocked count, active station) and why registration was refused.

## 2.0.1-ytmrs.1

- Add an opt-in **ytm-rs** source (`Mode=ytmrs`, alias `ytm-rs`) for the separately installed `ytm-rs` desktop app. Add ytm-rs to the installer source selector and use the YT Music Radio station name and artwork.
- Capture `ytm-rs.exe` audio sessions and process trees through the existing spatial WASAPI route. Confirmation, routing, process discovery and diagnostics now recognize ytm-rs and its `[YTMRs]` section.
- Select ytm-rs metadata and transport through its `ytm-rs.exe` GSMTC session, with `Title - Artist` and `Title` window-caption fallback that ignores the idle `YT Music` caption and YTMDesktop-only suffixes.
- Give ytm-rs its own `[YTMRs]` `MasterVolume` (0-200%), `AutoPlayOnTune` and `Popups` settings, separate from `[YTMDesktop]` and `[Spatial] RadioVolume`.
- Update `YTMusicRadio` station artwork to the `ytm-rs` icon, refine source labels/INI reads in the setup and metadata helpers, and add the GitHub Actions release workflow.
- Keep the integration inside SpotifyRadio: `ytm-rs`, upstream VODKA and the custom VODKA fork are unchanged. Update the installer, verifiers, configuration and documentation.

## 2.0.1

- Apply the source’s artwork with the runner closed and show Spotify Radio, YT Music Radio, or Local Music Radio in the native selector. Preserve shared artwork and verified original-resource backups.
- Keep YTMDesktop title and artist current with GSMTC events, bounded retry polling while tuned in, and a window-caption fallback. Spotify and local music retain their existing native metadata paths.
- Preserve playback when switching active receivers. Pause on confirmed power-off and resume only playback paused by the mod. Tuning away on headphones silences the mod without pausing the source.
- Require an open native selector, the custom station selected and highlighted, and game focus for direct X/B and J/L track changes.
- Apply portable radio Low, Medium, and Loud levels to spatial gain without restarting playback. Preserve the 35-meter exterior vehicle range.
- Remember validated runner and game folders, preserve preferences during loader migration, and remove the previous adapter’s own logs. Strengthen transaction recovery and update the bundled Node.js runtime.
- Validated Spotify, YTMDesktop, and Local Music in VODKA with both ViceHook and VISE.

## 2.0.0

### Added

- Spotify desktop, YTMDesktop and local-folder sources in one installer and radio station. Local playback uses Media Foundation, with shuffle, optional subfolders, tags and cover art where available.
- ViceHook and VISE adapters for the shared core, plus explicit loader selection and migration while preserving preferences.
- Native real-time title and artist refresh with the wheel open. The layout path accepts Spotify, local and YTMDesktop metadata.
- In-game headphones and AirPods, portable radios and compatible speakers with stereo or positional playback as appropriate. Portable radios support power control and three volume levels.
- Optional media card, independently configurable notifications and experimental playback shortcuts. Direct track navigation uses J/L or Square/X and Circle/B in the Spotify Radio wheel.
- New station artwork, installer palette, application icons and media-card artwork.

### Changed

- Unified gain, normalization, spatial attenuation and audio state handling across both loaders. The exterior default remains 35 m.
- Used event-driven WASAPI capture, MMCSS, adaptive buffering and a separate Windows media-session worker to reduce avoidable waits and dropouts.
- Improved runner detection, including the official renamed VODKA 0.5.2 executable, and transactional install, update and uninstall with shared resource ownership, verified backups and recovery.
- Kept the English/Spanish installer self-contained and added integrated audio routing, source controls and diagnostics.

### Known limitations

- In-game playback controls remain experimental. Inputs can be delayed or missed, and desktop control depends on the selected app reporting a compatible media session.
- Audio can briefly drop out or fail to start on some setups. YTMDesktop requires the desktop app and a separate inaudible output. Local format support depends on the installed Windows codecs.
- Native layouts are build-sensitive. Linux and Proton are outside the scope of this release.

## 1.1.3 pre-release

- Added the standalone English/Spanish graphical installer for install, update, audio setup, diagnostics and uninstall.
- Bundled a private Node.js runtime so the graphical installer could run without a separate Node.js installation.
- Preserved the original WKTT-based Spotify station, vehicle audio and spatial playback. [Tagged documentation](https://github.com/alexguale0508/LARP-SpotifyRadio/tree/v1.1.3-pre-release).

## 1.1.2 pre-release

- Recognized ViceHook in `mods` and `bin/mods`, including discovery by the metadata helper.
- Allowed audio setup and removal with ViceHook absent, and reported which runner or helper needed to close before making changes. [Tagged documentation](https://github.com/alexguale0508/LARP-SpotifyRadio/tree/v1.1.2-pre-release).

## 1.1.1 pre-release

- Verified station labels in Spanish, English, Italian and French.
- Improved Spotify dropout handling, ViceHook load order and Windows error 126 diagnostics.
- Refined GSMTC session selection and added a periodic metadata fallback. [Tagged documentation](https://github.com/alexguale0508/LARP-SpotifyRadio/tree/v1.1.1-pre-release).

## 1.1.0 pre-release

- Introduced the Spotify Radio station in the WKTT slot, with Spotify desktop capture, in-cabin stereo, exterior positioning, and a configurable installation. [Tagged documentation](https://github.com/alexguale0508/LARP-SpotifyRadio/tree/v1.1.0-pre-release).
