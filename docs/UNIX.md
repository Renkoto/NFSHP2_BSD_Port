# Unix build (FreeBSD, Linux)

The host lives in `src/unix`: SDL2 window, Vulkan surface and input, OpenAL Soft audio (sndio optional).
It is built only when `HP2_ENABLE_VULKAN` is on, which is the default on Unix.

## Dependencies

FreeBSD: `sudo pkg install cmake ninja pkgconf sdl2 vulkan-loader vulkan-headers openal-soft`

A Vulkan driver is required at run time. Audio uses OpenAL Soft by default. With
`-DHP2_AUDIO_OPENAL=OFF -DHP2_AUDIO_SNDIO=ON` it plays through sndio instead and needs
a running `sndiod` (`sudo service sndiod enable && sudo service sndiod start`).
Without either library the build succeeds and audio is silent.

## Build

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build

## Run

    build/NFSHP2 --data /path/to/extracted/game
    build/NFSHP2 --zzdata /path/to/ZZDATA.BIN

Settings are read from `settings.ini` in the profile directory. It is `Saves`
beside the binary when that is writable, otherwise `$XDG_DATA_HOME/NFSHP2`
(`~/.local/share/NFSHP2`). `--profile` overrides it, `--configure` writes the
default file and exits. There is no graphical launcher; `--help` lists the options.
Alt+Enter toggles fullscreen. A log is written to `NFSHP2_session.log`.

## Differences from the Windows build

- No DualSense extras (adaptive triggers, speaker); regular rumble works through SDL.
- No crash dump writer.
- Key bindings in `settings.ini` use Win32 virtual-key codes.
