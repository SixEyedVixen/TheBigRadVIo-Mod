# Changelog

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
