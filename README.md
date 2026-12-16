# Spotify Radio (VODKA Fork)

![Spotify Radio station artwork](assets/SpotifyRadio.png)

> Fork of [alexguale0508/LARP-SpotifyRadio](https://github.com/alexguale0508/LARP-SpotifyRadio) (v2.0.1) adding opt-in **[ytm-rs](docs/ytm-rs-integration.md)** support on top of the v2.0.1 baseline, compatible with both upstream VODKA and the custom VODKA gyro-weather fork.

Spotify Radio is a Windows mod that brings your music to the game's radio wheel. It uses the WKTT station slot and supports Spotify desktop, YouTube Music through YTMDesktop or ytm-rs, and local files. Spotify, YTMDesktop and local music were tested in VODKA with both ViceHook and VISE. The maintainer confirmed the headphone switching and radio-wheel control fixes in-game.

[Instalación en español / Installation in English](INSTALL.txt) · [Releases](https://github.com/SixEyedVixen/VODKA-SpotifyRadio/releases) · [ytm-rs integration](docs/ytm-rs-integration.md) · [Changelog](CHANGELOG.md) · [Credits and licenses](CREDITS.md)

## What’s new

- **Native track information.** The current title and artist refresh in the original radio wheel while it stays open, including manual track changes and automatic track advances. The optional media card and notifications can be configured independently.
- **Vehicle radio and personal devices.** Listen in a vehicle, through the character’s in-game headphones or AirPods, or through a supported portable radio or speaker. Headphones use stereo. A portable speaker plays from the position where you tuned it and offers power and three volume levels through the game interface.
- **Shared spatial audio.** ViceHook and VISE use the same gain, normalization and spatial mixing path. The default exterior range is 35 m. Vehicle, headphone and portable playback share one output voice with smooth transitions.
- **ytm-rs source.** Select **ytm-rs** in the installer to use the separately installed `ytm-rs` desktop app. It reads the app's Windows media session and window title, uses the `ytm-rs` **YT Music Radio** station artwork, and keeps its own `[YTMRs]` volume, autoplay and popup settings. Neither `ytm-rs` nor VODKA needs to be modified.
- **Source and audio settings.** Change sources and select a music folder through the installer. YTMDesktop and ytm-rs each have separate volume, optional autoplay and notifications. Spotify and local music share the radio master level in `SpotifyRadio.ini`.
- **Source-specific artwork and names.** Set the source in the installer with the runner closed to apply Spotify Radio, YT Music Radio, or Local Music Radio. Runners that share game resources can keep a common logo.
- **Receiver and control fixes.** Switching away on headphones silences our music without pausing the source. Confirmed power-off can pause playback, and the mod resumes only playback it paused. Portable Low, Medium, and Loud settings change gain while the track keeps playing.
- **Bilingual setup.** The English/Spanish installer remembers validated paths and explicitly selects ViceHook or VISE. It supports updates, loader migration, diagnostics, and uninstall while preserving managed preferences and verified backups.

## Requirements and sources

Use Windows x64, the supported game's resources, and a runner with ViceHook or VISE already installed. Spotify, YTMDesktop and ytm-rs need WASAPI process loopback, available from Windows build 20348. The native wheel uses game-build-specific checks, and a different executable or loader version may behave differently. The installer includes its own Node.js runtime, so users do not need to install Node.js, Git or Visual Studio. Linux and Proton support is deferred. [Windows API requirements](https://learn.microsoft.com/en-us/windows/win32/api/audioclientactivationparams/ns-audioclientactivationparams-audioclient_process_loopback_params).

| Source | Requirements |
| --- | --- |
| **Spotify desktop** (default) | Play on **This computer**. Assign only Spotify to a separate playback output that is physically inaudible. Keep the game on its normal output. Use **Set up audio** and **Confirm and test** with the runner closed. |
| **YTMDesktop** | Install and open the supported desktop app. Assign its playback manually to an alternate, inaudible output and leave the app unmuted. Its desktop integration and controls depend on the available media session. Browser tabs are unsupported. |
| **ytm-rs** | Install and open `ytm-rs` separately (for example in `C:\Games\YTM RS`) and keep its media controls enabled. Assign its playback manually to an alternate, inaudible output and leave the app unmuted. Metadata and transport come from its Windows media session with a window-title fallback. Browser tabs are unsupported. |
| **Local music** | Select a folder and optionally enable shuffle and subfolders. MP3, FLAC, WAV, M4A, AAC and WMA are supported when Windows Media Foundation can decode the file. No Internet, Spotify or alternate audio output is required. |

## Install, update or remove

1. Download and verify `SpotifyRadioSetup.exe` (or `SpotifyRadio-<version>.zip`) from [Releases](https://github.com/SixEyedVixen/VODKA-SpotifyRadio/releases), built automatically via [GitHub Actions](.github/workflows/release.yml) (or build from source with `build.cmd` and `installer/Build.ps1`). Close the runner and Spotify Radio helpers, then open `SpotifyRadioSetup.exe`.
2. Select the runner folder and, if requested, the game folder. Choose ViceHook or VISE. Automatic detection is available when exactly one compatible loader is found.
3. Choose **Install** or **Update** and configure the music source. To switch loaders later, select the other loader and choose **Change loader**. The installer deploys one adapter.
4. Start the runner and tune to the station name associated with your source. To remove the mod later, close the runner and use **Uninstall**. The installer restores verified original resources when the last registered runner stops using them.

See the [bilingual installation guide](INSTALL.txt) for routing, updates and restoration.

## Experimental controls and troubleshooting

With the game focused and the custom station selected and highlighted in the open radio selector, use **J** or **Square / Xbox X** for the previous track and **L** or **Circle / Xbox B** for the next track. Play/pause defaults to **Ctrl+Alt+K**. Bindings can be changed or disabled in `[Controls]` in `SpotifyRadio.ini`. The controls can respond late or miss an input, and desktop transport depends on the selected app’s media session.

Audio may briefly cut out or fail to start on some combinations of game build, loader, source and device. If Spotify, YTMDesktop or ytm-rs is silent, check its alternate output with the runner closed. When reporting a reproducible issue, give the game build, loader and version, source, and steps. The installer’s **Diagnostics** export is preferable to publishing full personal logs. [Report an issue](https://github.com/SixEyedVixen/VODKA-SpotifyRadio/issues).

## Source and documentation

- [Installer build and verification](installer/README.md)
- [Native metadata and YTMDesktop integration](docs/PR5-sardinecat-integration.md)
- [ytm-rs source integration](docs/ytm-rs-integration.md)
- [Audio pipeline and loader parity](docs/Audio-ViceHook-VISE.md)
- [Personal device behavior](docs/Personal-radio.md)
- [Historical compatibility and validation notes](docs/Community-rc1.md)

## Contributors

| | Contributor | Contribution |
| :---: | --- | --- |
| <img src="https://avatars.githubusercontent.com/u/327019359?v=4" width="36" height="36" alt=""> | [**Alex Guale Muñoz**](https://github.com/alexguale0508) | Created Spotify Radio, maintains the project, and led the in-game validation and v2.0.0 release. |
| <img src="https://avatars.githubusercontent.com/u/107724618?v=4" width="36" height="36" alt=""> | [**SardineCat**](https://github.com/SardineCat) | Contributed the native title and artist refresh and YTMDesktop integration. The release draws on the fork’s headphone and portable radio work and uses adapted artwork based on SardineCat’s original YT Music Radio design. |
| <img src="https://avatars.githubusercontent.com/u/102364239?v=4" width="36" height="36" alt=""> | [**Yannam-Builds**](https://github.com/Yannam-Builds) | Contributed the VISE adapter, local playback, and the shared-resource installation approach. |
| <img src="https://avatars.githubusercontent.com/u/272240671?v=4" width="36" height="36" alt=""> | [**Yuykkk**](https://github.com/Yuykkk) | Contributed the opt-in notification settings. |
| <img src="https://avatars.githubusercontent.com/u/280785812?v=4" width="36" height="36" alt=""> | [**letilav0**](https://github.com/letilav0) | Develops and maintains VISE, which provides the SDK used by the VISE adapter. |
| <img src="https://avatars.githubusercontent.com/u/267193182?v=4" width="36" height="36" alt=""> | [**Codex**](https://github.com/codex) | Contributed implementation and integration work, regression testing, and release preparation. |
| — | **Nipeno** | Provided a technical reference for radio-wheel controls and investigations into native audio and metadata. |

Keep the original author when integrating an existing commit. Use a `Co-authored-by` trailer for work authored jointly, with each co-author’s confirmed GitHub email.

Developed by **Alex Guale Muñoz** and licensed under [GPL-3.0-or-later](LICENSE). See [Credits and licenses](CREDITS.md) for contributions, technical references and dependency sources. The installer contains no original game resources, runner, or third-party mod loader.

[![Ko-fi](https://img.shields.io/badge/Buy%20me%20a%20coffee-Ko--fi-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/alexguale0508)
