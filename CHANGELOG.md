# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
- Optional noise suppression (high-pass filter + adaptive noise gate), toggle and strength in the GUI and config.
- Simple Voice Chat style GUI (own window, `guiKey`): connection, mic meter, mute/deafen, activation and push-to-talk key rebinding, gain/volume/threshold sliders, per-player volume and mute; changes are saved to `config.json`. Optional `muteKey` hotkey.
- HUD overlay icons: microphone/transmit state, deafen, connection warning, speaking players.
- Per-player volume and local mute (PlayerRegistry), persisted to `player_volumes.txt`.
- Simple Voice Chat UDP protocol client (AES-128-GCM via BCrypt, Opus via libopus), push-to-talk / voice activation, per-speaker decoding and mixing.
- WASAPI microphone capture and playback (48 kHz mono 16-bit, 20 ms frames), realtime mic test with level meter and loopback, device listing and config.
- Project scaffold: client-only, Windows x64, GitHub Actions build and release workflows.
