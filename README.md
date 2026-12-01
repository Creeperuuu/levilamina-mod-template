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
- Optional global hotkeys for open / pause / next / stop
- **No yt-dlp.** Tracks are resolved directly through YouTube's InnerTube API (Android VR / iOS clients), downloaded with WinHTTP
  and decoded with Windows Media Foundation (AAC/MP4). yt-dlp can optionally be configured as a fallback only.

## Usage

Press **F8** in game to open the in-game player panel (`openKey` in `config.json`). It renders on the HUD layer like a vanilla screen: the mouse is released while it is open and game input is captured. Type or paste a YouTube link / search term and press **Play** or **Queue**.

Settings are stored in `mods/levi-music/config/config.json`.

## Differences from the Fabric mod

| Fabric soundboard | Levi Music |
| --- | --- |
| LavaPlayer + youtube-source, BASS decoder | InnerTube client + Windows Media Foundation |
| Sent to voice chat | local playback only |
| Minecraft screen and `/yt` commands | in-game HUD panel (F8), no chat commands |
| Playlists | single videos only |
| Speed via BASS | built-in SOLA time-stretch |

Audio is downloaded completely before playback starts (a few seconds), then streamed from the cached file.
YouTube changes its API often; if resolving breaks, point the optional `ytdlpPath` setting at a yt-dlp.exe as a fallback.

## Build

```
xmake repo -u
xmake f -y -p windows -a x64 -m release --target_type=client
xmake
```

## License

CC0-1.0 (inherited from the LeviLamina mod template)
