# Credits and licenses

## TheBigRadVIo

- **SixEyedVixen** maintains TheBigRadVIo, a fork of [Spotify Radio (LARP-SpotifyRadio)](https://github.com/alexguale0508/LARP-SpotifyRadio).
- **Alex Guale Muñoz** created Spotify Radio, the mod TheBigRadVIo is built on, maintains that project and led its v2.0.0 integration.
- **SardineCat** provided the layout-pass and `Text`/`RawText` metadata reference and YTMDesktop integration in [PR #5](https://github.com/alexguale0508/LARP-SpotifyRadio/pull/5). The personal-device behavior draws on the [alpha.18 source](https://github.com/SardineCat/LARP-SpotifyRadio/tree/c94d4b6fcbe603bfa12edc2f04ced49cbbb7c095/ytmdesktop). The v2.0.1 comparison also used alpha.18's YTMDesktop refresh cadence, receiver power handling, portable volume prompts and saved runner location as technical references. The original standalone installer, branding and binaries are separate. SardineCat created the [original YT Music Radio logo](https://github.com/SardineCat/LARP-SpotifyRadio/blob/c94d4b6fcbe603bfa12edc2f04ced49cbbb7c095/ytmdesktop/installer/art/station.svg). Alex Guale Muñoz supplied the square adaptation used here and the Local Music Radio artwork.
- **Yannam-Builds** (Git author **DeccanHYD**) contributed the VISE adapter, folder playback and bridge, shared-resource ownership approach, and work on media and controls used as a basis or reference. [PR #3](https://github.com/alexguale0508/LARP-SpotifyRadio/pull/3) · [ViceWave](https://github.com/Yannam-Builds/ViceWave).
- **Yuykkk** contributed the opt-in notification behavior. [Original commit](https://github.com/Yuykkk/LARP-SpotifyRadio/commit/863adb9404a419c78c5242b40d9d8a31de3ea66a).
- **Nipeno** provided a technical reference for radio-wheel controls and native audio and metadata investigation. The mod stays separate and its binary is absent from the installer.
- **Procyron** reported layout and setup problems and verified fixes in-game, including audio. **Lana** contributed external testing and technical findings.

## Technical references

- **gcardoso93** contributed native title and artist support and fixes to GTA6 Custom Radio. **kunaiss** authored the PC/VISE port used for comparison. **mastersword64** created GTA6-FM, the original radio-wheel and music-player design credited by that project. These projects served as technical references. [GTA6 Custom Radio v1.6.0](https://github.com/kunaiss/GTA-6-Custom-Radio-Station/tree/v1.6.0) · [GTA6-FM](https://github.com/mastersword64/GTA6-FM).
- **letilav0** maintains VISE. Thanks also to the ViceHook and LarpCity teams and to **skuza-oss** for VODKA. [VISE](https://github.com/letilav0/VISE) · [LarpCity](https://github.com/larpcity/larp) · [VODKA](https://github.com/skuza-oss/vodka).
- **kunaiss** — [GTA6 Custom Radio](https://github.com/kunaiss/GTA-6-Custom-Radio-Station) was the feature reference for v2.1.0 (mixer muting, source switching, controller presets, ReplayGain, vehicle behaviour, HUD). Its code has no licence and was not copied; the implementations here are new.
- **LoronsoDev** — the radio volume control follows [RadioVolume](https://github.com/LoronsoDev/gta6-vise-mods/tree/84b6147/RadioVolume) (MIT): the hold and repeat behaviour and the safety checks. It is rewritten here so it also runs on ViceHook. **SpurgtFuglen** found the two game offsets it uses in [Radio Volume Control](https://github.com/SpurgtFuglen/Radio-Volume-Control) (MIT).
- **worldsmithh** — skipping to the next song on the game's stations follows the method of WorldSmith Trainer (GPL-3.0), as adapted for a custom build of [Kerosene](https://github.com/ACDevkit/Kerosene) (MIT). The code here is new.
- **SixNG** and **Xbox-Radio-Modding** provided texture-format references. **EarTrumpet** provided research on Windows per-application audio routing. Microsoft supplies the Windows APIs used by the mod, including WASAPI, XAudio2, Media Foundation and GSMTC.
- **grapedjuice** develops [ytm-rs](https://github.com/grapedjuice/ytm-rs) (GPL-3.0-only), an external desktop application obtained separately. TheBigRadVIo's optional ytm-rs source only reads its Windows media session and window title; ytm-rs itself is not bundled or modified.

## Notices in the installer

| Component | License and source |
| --- | --- |
| TheBigRadVIo | [GPL-3.0-or-later](LICENSE). This repository contains the corresponding source and build scripts. Distribute the installer with access to the exact source revision used to build it. |
| VISE SDK interface | MIT, copyright © 2026 letilav0. [Included notice](src/vise-sdk/LICENSE) · [Upstream revision](https://github.com/letilav0/VISE/tree/5c929eb13f1a5c3e1f6fb5b7ed00930ab701686e). |
| RadioVolume and Radio Volume Control | MIT, copyright © 2026 LoronsoDev and copyright © 2026 SpurgtFuglen. [Included notices](src/third-party/RadioVolume-LICENSE.txt). |
| stb_vorbis 1.25 | Public domain or MIT, by Sean Barrett. Used for OGG Vorbis. [Included source](src/third-party/stb_vorbis.c) · [Upstream](https://github.com/nothings/stb). |
| Node.js 26.15.0 private runtime | Copyright Node.js contributors. Its MIT terms and third-party notices ship in full. [Included license](installer/third-party/NODE-LICENSE.txt) · [Node.js source at v26.15.0](https://github.com/nodejs/node/tree/v26.15.0) · [Pinned runtime identity](installer/third-party/Node-runtime.txt). |

The installer’s **Licenses** link displays the distributed notices. ViceHook, the VISE loader, VODKA, Spotify, YTMDesktop and ytm-rs are obtained separately.
