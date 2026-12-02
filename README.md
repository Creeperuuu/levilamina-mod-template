# Levi TikTok Chat

A Windows x64, client-side TikTok LIVE chat reader for LeviLamina / LeviLauncher.

It connects to a TikTok LIVE account and prints ordinary chat messages in your own Minecraft chat window. Messages are inserted through the local client GUI; they are not sent to the Realm/server and other players cannot see them.

## Setup

1. Install the mod in your LeviLamina client.
2. Start Minecraft once so the mod creates its config.
3. Open `mods/levi-tiktok-chat/config/config.json` and set the TikTok username:

```json
{
  "version": 1,
  "username": "tiktok_username",
  "autoConnect": true
}
```

4. Restart the client while that account is LIVE.

Use the username only (with or without `@`). The mod reconnects while enabled. TikTok may change its web endpoints or require a browser session, so connection availability can vary.

## Current scope

- TikTok LIVE room lookup
- TikTok WebSocket connection and gzip/protobuf frame handling
- Ordinary text chat messages in the local Minecraft chat
- No music playback, YouTube, audio devices, queue, lyrics, or voice-chat integration

Gift/follow events, emotes, chat controls, and an in-game settings screen are not included in this first version.

## Build

```sh
xmake repo -u
xmake f -y -p windows -a x64 -m release --target_type=client
xmake
```
