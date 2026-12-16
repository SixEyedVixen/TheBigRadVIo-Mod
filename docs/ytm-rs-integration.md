# ytm-rs source integration

Spotify Radio can use [ytm-rs](https://github.com/grapedjuice/ytm-rs) as an optional fourth source. The integration lives entirely in Spotify Radio: `ytm-rs`, upstream VODKA and the custom VODKA fork are not modified, and no `ytm-rs` code is bundled or rewritten.

## Configuration

- Set `[Source] Mode=ytmrs` in `SpotifyRadio.ini`. The alias `ytm-rs` is also accepted.
- The graphical installer lists **ytm-rs** after **Spotify**, **Local music** and **YTMDesktop**.
- `ytm-rs` uses the **YT Music Radio** station name and the existing `YTMusicRadio.rgb` artwork.
- Source-specific preferences live in `[YTMRs]`:
  - `MasterVolume` is a percentage from 0 to 200 (default 100).
  - `AutoPlayOnTune=1` starts an existing paused `ytm-rs` session on the first tune-in.
  - `Popups=1` enables optional track notifications for this source.
  - `SilentEndpointId`, `ConfirmSilentEndpoint` and optional `OutputEndpointId` store the confirmed audio route.
- `[YTMRs]` is independent of `[YTMDesktop]` and of `[Spatial] RadioVolume`.

## Audio and routing

- The source matches the `ytm-rs.exe` process (for example `C:\Games\YTM RS\ytm-rs.exe`).
- Spatial capture uses WASAPI process loopback and aggregates sessions that share the selected process tree, as it already does for Spotify and YTMDesktop.
- Audio confirmation, route diagnostics and recovery use the `ytm-rs` source label and the `[YTMRs]` section.
- Keep `ytm-rs` unmuted and assign it manually to a separate, physically inaudible Windows output. Leave the game on its normal output. The installer's **Set up audio** and **Confirm and test** actions work with the runner closed.

## Metadata and transport

- Metadata and playback controls come from the Windows System Media Transport Controls (GSMTC) session whose app ID is `ytm-rs.exe` (a full path ending in `ytm-rs.exe` is also accepted).
- When GSMTC metadata is unavailable or stale, Spotify Radio reads the `ytm-rs` window title:
  - `Title - Artist` when both are present.
  - `Title` when the artist is empty.
  - `YT Music` while idle or stopped and is ignored.
  - Titles ending in the YTMDesktop-only ` | YTMDesktop` suffix are rejected.
- Transport commands require a unique matching media session, matching the existing Spotify and YTMDesktop behavior.
- Desktop app only. Browser tabs are not supported.

## Validation

- `build.cmd --verify-audio` covers source matching, installer INI handling, volume parity and station names, including `ytmrs`.
- `node tools/verify-setup.mjs` covers installer source selection, artwork switching, `[YTMRs]` preferences, the `ytm-rs` alias and status output.
- `SpotifyRadioMetadata.exe --self-test` covers the `ytm-rs.exe` session matching and window-title parsing.
- A live SMTC probe of `ytm-rs.exe` confirmed the session app ID, title/artist/album metadata, timeline, transport capabilities and the window-title formats described above. In-game validation in VODKA remains a separate manual step.

## VODKA compatibility

The integration is compatible with both VODKA trees:

- Upstream VODKA (`vodka-main.zip`).
- The custom VODKA v0.7.5 gyro-weather fork (`vodka-custom-v0.7.5-gyro-weather.zip`), which differs in gyro, weather, rain, settings, launcher, localization and process-environment handling. Those areas are outside Spotify Radio.

The mod loader, radio-wheel and runner interfaces used by Spotify Radio are the same in both VODKA trees, so no source or configuration divergence is required.
