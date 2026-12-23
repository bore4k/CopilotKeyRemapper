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

### Open Lightshot or another screenshot tool

Choose **Print Screen**. On Windows 11, also turn off **Settings → Accessibility → Keyboard → Use the Print screen key to open screen capture**.

## Without a running app

`registry/copilot-key-to-win-shift-s.reg` makes the Copilot key send Win + Shift + S (the Windows snipping overlay) using the built-in Windows Scancode Map. It needs admin rights and a restart. `registry/undo.reg` reverts it.

- It replaces any existing Scancode Map, including remaps made with SharpKeys. `undo.reg` deletes the map; it does not restore an earlier one.
- It also removes this app's startup entry and settings.
- It assumes a layout with S in the QWERTY position.
- The app cannot detect the Copilot key while this is active.
- Only Win + Shift + *key* is possible this way, because the Scancode Map can change F23 but not drop Win and Shift.

## How it works

The Copilot key sends Left Win + Left Shift + F23. A low-level keyboard hook catches that combination, releases Win and Shift, and sends the chosen key. Key presses are not logged.

Settings are stored in `HKCU\Software\CopilotKeyRemapper`.

## Limitations

- It does not work while a program running as administrator is in focus, unless this app also runs as administrator.
- Windows delays startup apps slightly after sign-in.

## Build

Linux: install `gcc-mingw-w64-x86-64`, then run `./build.sh`.
Windows: put 64-bit MinGW-w64 on `PATH`, then run `build.bat`.

Pushing a tag such as `v1.0.0` builds the `.exe` and publishes it as a GitHub release.

## Tests

`build.sh` also builds `build/test.exe`, which simulates Copilot key presses and checks what the app sends. Run it from the `build` folder, under Wine or on Windows, with the app closed. It changes the app's saved settings.

## License

[MIT](LICENSE)
