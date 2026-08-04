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

- Shape and PNG crosshairs (dot, cross, circle, ring, and more)
- Color, size, thickness, gap, opacity, outline
- Profiles with quick switching
- Custom hotkeys (default toggle: **Ctrl+Shift+H**)
- Light / dark UI
- Click-through overlay, optional follow active monitor

## Build from source

Requirements: Visual Studio 2026 (MSVC toolset **v145**) with Desktop C++ workload.

```bat
msbuild CrosshairOverlay.sln /p:Configuration=Release /p:Platform=x64
```

Output: `x64\Release\CrosshairOverlay.exe`

## License

MIT
