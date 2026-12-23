# Copilot Key Remapper

Turn the Windows Copilot key into any key or shortcut. One small native `.exe`: no installer, no admin rights, no network access.

![Copilot Key Remapper window](docs/screenshot.png)

## Features

- Send any key: Right Ctrl, Print Screen, F13–F24, media keys and more
- Send shortcuts such as Ctrl + Shift + V
- Hold it like a real key, so Copilot + C can act as Ctrl + C
- Disable the key completely
- Start with Windows, with an optional hidden tray icon

## Use

1. Download `CopilotKeyRemapper.exe` from Releases and run it.
2. Click **Press a key…** and press the key or shortcut you want, or pick one from the list.
3. Press the Copilot key to test it.
4. Tick **Start with Windows** to keep it after a restart.

Closing the window leaves the app running. If the tray icon is hidden, run the `.exe` again to reopen the window. **Exit** quits.

The `.exe` is unsigned, so SmartScreen may warn you the first time.

## How it works

The Copilot key sends Left Win + Left Shift + F23. A low-level keyboard hook catches that combination, releases Win and Shift, and sends the chosen key. Key presses are not logged.

Settings are stored in `HKCU\Software\CopilotKeyRemapper`.

## Build

Linux: install `gcc-mingw-w64-x86-64`, then run `./build.sh`.
Windows: put 64-bit MinGW-w64 on `PATH`, then run `build.bat`.

Pushing a tag such as `v1.0.0` builds the `.exe` and publishes it as a GitHub release.

## License

[MIT](LICENSE)
