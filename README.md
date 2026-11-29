# Levi VoiceChat

Client-side voice chat mod for [LeviLauncher](https://github.com/LiteLDev) / LeviLamina (Minecraft Bedrock, **Windows x64 only**), modeled on Simple Voice Chat.

> [!NOTE]
> Work in progress, built one feature at a time.

## Planned features

- [x] Project scaffold and build workflow
- [x] Realtime microphone test (WASAPI capture/playback, level meter, loopback)
- [x] Voice transport: Simple Voice Chat UDP protocol client (AES-GCM, Opus), connect via connection string
- [x] Per-player volume adjustment (stored in `player_volumes.txt`; GUI sliders come with the GUI step)
- [x] HUD icons (overlay window: mic / deafen / connection warning / who is speaking)
- [ ] Simple Voice Chat style GUI
- [ ] Group system
- [ ] Noise suppression (optional)

## Build

```
xmake repo -u
xmake f -y -p windows -a x64 -m release --target_type=client
xmake
```

The built mod is in `bin/`.

## License

CC0-1.0 (inherited from the LeviLamina mod template)

## Mic test (temporary, until the GUI exists)

After the first launch, edit `mods/levi-voicechat/config.json`: set `"micTestOnStart": true`.
On the next start the log prints available input/output devices (with ids), then a live level meter
for `micTestSeconds` seconds. `micTestLoopback` plays your voice back, so use headphones.
Set `inputDevice` / `outputDevice` to a device id from the log to pick a non-default device.

## Connecting to a Simple Voice Chat server

The mod speaks the Simple Voice Chat UDP protocol (compatibility version 21) directly.
SVC servers hand out the per-player secret through a Java plugin message that Bedrock clients
(Geyser) never receive, so the mod needs the **connection string** from somewhere else:

`"connection": "svc:<base64 of the raw voicechat:secret payload>"` in `config.json`, plus `"autoConnect": true`.
If the payload carries no voice host, set `"voiceHost"` to the server's address.
Push-to-talk defaults to `V` (`pttKey` is a Windows virtual-key code); `"activation": "voice"` switches to voice activation.
Limitation: distance attenuation is not applied yet (the mod does not know player positions).

## Per-player volume

Each remote speaker is decoded and mixed separately, so every player has their own volume (0-200 %) and a local mute.
Settings are saved in `mods/levi-voicechat/player_volumes.txt`, one player per line:
`<uuid> <volume 0..2> <muted 0|1> [name]`. Players you have heard this session are listed by short UUID until a name source is connected.

## HUD

A transparent, click-through overlay window follows the game window while voice chat is active
(it does not hook the renderer). It shows the microphone state (green while transmitting, slashed when muted),
deafen, a connection warning, and a list of players who are speaking. Configure with `hudEnabled`, `hudPosition`
(`top-left`, `top-right`, `bottom-left`, `bottom-right`), `hudScale`, `hudShowSpeakers`.
It works with borderless/windowed fullscreen; exclusive fullscreen may hide it.
