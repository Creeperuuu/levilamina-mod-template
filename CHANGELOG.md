# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Fixed
- Stream URLs are verified with a tiny ranged GET before being accepted, and the IOS InnerTube
  client is tried first: ANDROID_VR URLs resolve but commonly 404 on download, which failed the
  whole lookup and poisoned the 20-minute cache.
- The player UI is now a true in-game panel rendered on Minecraft's HUD layer
  (AfterUIRenderEvent / MinecraftUIRenderContext, CameraOverhaul style) instead of a separate
  Win32 window: the game mouse is released while it is open, game input is captured, and it
  auto-closes when a menu opens or you leave the world.
- Text fields were unusable: text jumped to the right edge while editing and spaces (typed or
  pasted) were silently dropped. Fields are now left-aligned caret editors - spaces allowed on
  every keyboard layout (ToUnicodeEx), arrows/backspace/delete/home/end work and Ctrl+V pastes
  with spaces kept.

### Added
- YouTube music player ported from the Soundboard mod: search, queue, seek, speed, volume, tabbed window (F8).
- Native YouTube resolver (InnerTube) and Media Foundation decoder; yt-dlp is not required.
