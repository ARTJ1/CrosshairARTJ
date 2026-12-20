# CrosshairARTJ

Customizable crosshair overlay for Windows.

**Languages:** English | [Русский](README.ru.md)

## Download

Get the latest build from [Releases](https://github.com/ARTJ1/CrosshairARTJ/releases).

Unpack the zip and run `CrosshairOverlay.exe`.

### Windows SmartScreen / antivirus warning

Windows may show **“Windows protected your PC”** or flag the download as suspicious.  
That happens because the app is **not code-signed** (a paid certificate). It does **not** mean the file contains malware.

To run it anyway:

1. Click **More info**
2. Click **Run anyway**

If Defender quarantines the file, restore it from Protection history, or allow the exe once you trust the release from this repository.

## Features

- Shape and PNG crosshairs (dot, cross, T-style, circle, ring, and more)
- Layers: add a center dot and a circle to any shape
- Load your own PNG (copied to the `images` folder next to the exe)
- Color, size, thickness, gap, opacity, outline
- Profiles, switched from the tray menu or with a hotkey (**Next profile**, not set by default)
- Share codes: copy a crosshair as a short `CROSS1-…` text and paste it on another PC
- Custom hotkeys (default toggle: **Ctrl+Shift+H**)
- Single-key hotkeys: F1–F12, Insert, Home, numpad and similar keys work without Ctrl/Alt/Shift
- Exact values: type a number, or use the mouse wheel and arrow keys
- Preview at real size (1:1) or zoomed to fit, on a dark or bright background
- Start with Windows (off by default)
- English and Russian interface, light / dark theme
- Click-through overlay, optional follow active monitor

## Build from source

Requirements: Visual Studio 2026 (MSVC toolset **v145**) with Desktop C++ workload.

```bat
msbuild CrosshairOverlay.sln /p:Configuration=Release /p:Platform=x64
```

Output: `x64\Release\CrosshairOverlay.exe`

## License

MIT
