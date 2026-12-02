# Levi Music

A client-side **YouTube music player** for [LeviLauncher](https://github.com/LiteLDev) / LeviLamina (Minecraft Bedrock, **Windows x64 only**).
It is a port of the music player from [Creeperuuu/soundboard](https://github.com/Creeperuuu/soundboard) (`feature/youtube-music-enhanced`),
without the Simple Voice Chat integration.

> Work in progress. The code is built by CI but has not been tested in game yet.

## Features

- Play a YouTube link, video ID or search term; queue tracks
- Queue management: reorder, play now, remove, clear
- Search tab with results you can play or queue
- Scrubber with seek, -10 s / +10 s, pause / resume, skip, stop
- Playback speed 0.5x - 2.0x (pitch preserved) and volume 0 - 200 %
- Auto-advance, buffer length, output device picker with automatic recovery when the device changes
- Drawn **inside the game** (no extra window): a panel on top of the HUD, mouse and keyboard work like a normal menu
- Optional hotkeys for open / pause / next / stop (work while the HUD is showing)
- **Playback status writer:** exports the current track and playback position to `music_status.json` every 250 ms for external client-side scripts (e.g. an LSE lyrics HUD)
- **No yt-dlp.** Tracks are resolved directly through YouTube's InnerTube API (visionos / android / embedded clients, tried in turn),
  downloaded with WinHTTP and decoded with Windows Media Foundation (AAC/MP4). yt-dlp can optionally be configured as a fallback only.

## Playback status file

The writer creates `music_status.json` in the mod's LeviLamina data directory (the same directory that contains the mod's cache directory). The file is refreshed every 250 ms and is written through a temporary file before replacement so readers are less likely to catch a partially-written JSON document.

Fields:
- `title`, `artist`, `video_id`, `url`
- `position_ms` and `position` (seconds)
- `duration_ms` and `duration` (seconds)
- `state` (`idle`, `loading`, `playing`, or `paused`), `playing`, `paused`, `active`
- `message`, `error`, `updated_at_ms`

The file is intended as a local IPC handoff to another client-side script. It does not contain synced lyrics; the HUD can fetch lyrics separately and use `position_ms` to synchronize them.

## Usage

Press **F8** in a world to open the player panel (`openKey` in `config.json`, or the **Keys** tab). The mouse cursor appears; click a text field and type or paste (Ctrl+V) a YouTube link / search term, then press **Play** or **Queue**.
Press **Esc** or **F8** again to close it. Mouse wheel scrolls the Queue / Search lists. The panel only opens in a world (not in menus or chat).

Settings are stored in `mods/levi-music/config/config.json`.

## Differences from the Fabric mod

| Fabric soundboard | Levi Music |
| --- | --- |
| LavaPlayer + youtube-source, BASS decoder | InnerTube client + Windows Media Foundation |
| Sent to voice chat | local playback only |
| Minecraft screen and `/yt` commands | in-game panel (F8), no chat commands |
| Playlists | single videos only |
| Speed via BASS | built-in SOLA time-stretch |

Audio is downloaded completely before playback starts (a few seconds), then streamed from the cached file.
YouTube changes its API often (e.g. the Android VR client stopped working on 2026-08-17). Each track is tried through every built-in client
in turn and the error lists what each one said; if all of them break, point the optional `ytdlpPath` setting at a yt-dlp.exe as a fallback.

## Build

```
xmake repo -u
xmake f -y -p windows -a x64 -m release --target_type=client
xmake
```

## License

CC0-1.0 (inherited from the LeviLamina mod template)
