# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
- YouTube music player ported from the Soundboard mod: search, queue, seek, speed, volume, tabbed panel (F8).
- Native YouTube resolver (InnerTube) and Media Foundation decoder; yt-dlp is not required.

### Changed
- The Win32 window is replaced by an in-game panel drawn with Minecraft's own UI renderer (same technique as CameraOverhaul):
  no separate window; mouse and keyboard input are captured while it is open and the cursor is released.
- Typed characters are translated with the active keyboard layout, pasting keeps spaces.

### Fixed
- Spaces could not be typed into text fields.
- "HTTP 404 while downloading audio": the player now tries the `visionos`, `android` and embedded InnerTube clients in turn (the
  Android VR client is rejected by YouTube since 2026-08-17), uses standard `Range` headers instead of the `&range=` URL parameter,
  sends the matching User-Agent on the session, retries transient failures and reports which client failed with which error.
- Compile errors in the old window code (stale `mConnectThread`, `std::max` type mismatch).
