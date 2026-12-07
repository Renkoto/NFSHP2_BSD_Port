# Unix build (FreeBSD, Linux)

The host lives in `src/unix`: SDL2 window, Vulkan surface and input, OpenAL Soft audio (sndio optional).
It is built only when `HP2_ENABLE_VULKAN` is on, which is the default on Unix.

## Dependencies

FreeBSD: `sudo pkg install cmake ninja pkgconf sdl2 sdl2_ttf dejavu vulkan-loader vulkan-headers openal-soft`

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

Settings are read from `settings.ini` in the profile directory, which also holds
saves and logs. By default it is `$XDG_DATA_HOME/NFSHP2` (`~/.local/share/NFSHP2`).
Portable mode keeps it in `Saves` beside the binary; choose it in the launcher
(Advanced Settings), which copies the current profile over and creates an
`NFSHP2.portable` marker beside the executable. Existing installs with
`Saves/settings.ini` beside the binary stay portable until a settings.ini exists in
the user data directory. `--profile` overrides both; `--help` lists the options.

A settings launcher opens before the game (display, graphics, gameplay options).
It needs SDL2_ttf at build time and a TrueType font at run time (DejaVu, Noto
Sans, Liberation or FreeSans; `HP2_FONT=/path/font.ttf` selects one). `--configure`
opens it without starting the game, `--no-configurator` skips it. To build without it (and without the SDL2_ttf dependency) configure with
`-DHP2_UNIX_LAUNCHER=OFF`. When the launcher cannot open, the game starts with the
saved settings.
Alt+Enter toggles fullscreen. A log is written to `NFSHP2_session.log`.

## Differences from the Windows build

- No DualSense extras (adaptive triggers, speaker); regular rumble works through SDL.
- No crash dump writer.
- Key bindings in `settings.ini` use Win32 virtual-key codes.
