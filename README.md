# CrosshairARTJ

Customizable crosshair overlay for Windows.

## Download

Grab the latest build from [Releases](https://github.com/ARTJ1/CrosshairARTJ/releases).

Unpack the zip and run `CrosshairOverlay.exe`.

## Features

- Shape and PNG crosshairs (dot, cross, circle, ring, and more)
- Color, size, thickness, gap, opacity, outline
- Profiles with quick switching
- Custom hotkeys (default toggle: **Ctrl+Shift+H**)
- Light / dark UI
- Click-through overlay, optional follow active monitor

## Build from source

Requirements: Visual Studio 2026 (MSVC toolset **v145**) with Desktop development C++.

```bat
msbuild CrosshairOverlay.sln /p:Configuration=Release /p:Platform=x64
```

Output: `x64\Release\CrosshairOverlay.exe`

## License

MIT
