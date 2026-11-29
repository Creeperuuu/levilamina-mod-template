# Levi VoiceChat

Client-side voice chat mod for [LeviLauncher](https://github.com/LiteLDev) / LeviLamina (Minecraft Bedrock, **Windows x64 only**), modeled on Simple Voice Chat.

> [!NOTE]
> Work in progress, built one feature at a time.

## Planned features

- [x] Project scaffold and build workflow
- [ ] Realtime microphone test
- [ ] Voice transport (manual connect for Java servers)
- [ ] Per-player volume adjustment
- [ ] HUD icons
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
