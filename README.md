# Reza

**A drum synthesizer that answers to your touch.**

Play it softly and a drum turns darker, shorter and rounder. Lean in and it opens up and cracks. Reza gives you sixteen voices, five sound engines to mix inside one kit, and a Drum Buss that pulls it all together. Pair it with [Trado](https://valongoaudio.com/trado/) to create grooves, fills and full drum arrangements, or play from your DAW or a pad controller. Design and refine sounds in conversation with [Pazo](https://valongoaudio.com/pazo/).

[![Watch Reza — Free Drum Synth With Five Engines in One Kit (0:48)](https://img.youtube.com/vi/REkUn3fxCFY/maxresdefault.jpg)](https://youtu.be/REkUn3fxCFY)

- **Velocity is more than volume:** A ghost note is quieter, darker, shorter and softer in its attack. An accent brings the brightness, the click and the full pitch drop.
- **Five engines, one kit:** Each voice picks its own engine. Put a `WARM` kick under `PCM` hats and a `CLUB` clap, or move the whole kit to one engine from a single menu.
- **Six knobs to the sound you want:** Tune, Decay, Tone, Punch, Drive and Filter on every voice. Add your own WAV or AIFF as a layer when you want some skin on the synth.
- **A bus that makes it a kit:** Glue, drive, transients, boom, tilt and a soft clipper on Main. Prefer your own chain? Each voice also has a direct out.

Every sound is DSP; the only recorded audio inside the plug-in is the CC0 sample tables in `library/roms/`, and the sample layer only loads your own files.

## Status

Reza is in **Open Public Beta**, like Trado and Casal. JUCE 8 + CMake.

| Platform | Formats |
| --- | --- |
| macOS 10.15 or later, Universal (`x86_64` + `arm64`) | VST3 and Audio Unit |
| Windows, 64-bit (x64) | VST3 |
| Linux x86_64, glibc 2.35 or later | VST3 |

Main target hosts on macOS: Studio Pro 8, Logic Pro, Bitwig Studio and Ableton Live 12.

## Install

Reza comes in the Trado & Casal installer of each platform, in the [latest Trado & Casal release](https://github.com/valongo-audio/trado-casal/releases/latest), with a `.sha256` file for each download. `<N>` in the names below is the beta number. The factory kits and voices are installed with it.

### macOS

[![Watch the macOS installation guide (1:10)](https://img.youtube.com/vi/iGjTkvrLKTI/maxresdefault.jpg)](https://youtu.be/iGjTkvrLKTI)

Run **`Trado-Casal-macOS-beta<N>.pkg`**, signed with an Apple Developer ID and notarized by Apple. Leave Reza's **VST3** and **Audio Unit** components checked. You can untick Trado, Casal and Pazo if you only want Reza.

To uninstall the suite, run `sudo bash "/Library/Application Support/Valongo Audio/uninstall.sh"`.

### Windows

[![Watch the Windows installation guide (1:10)](https://img.youtube.com/vi/WnMy7s0UTRU/maxresdefault.jpg)](https://youtu.be/WnMy7s0UTRU)

Run **`Trado-Casal-Windows-x64-beta<N>.exe`**. Choose **Custom** to untick Trado, Casal and Pazo if you only want Reza. It installs `Reza.vst3` in `C:\Program Files\Common Files\VST3\` and copies the factory kits and voices to `%APPDATA%\Valongo Audio\Reza\`.

The setup is **not code-signed**: Microsoft Defender SmartScreen may show *Windows protected your PC*. Check the SHA-256 first, with `Get-FileHash -Algorithm SHA256 .\Trado-Casal-Windows-x64-beta*.exe` in PowerShell, and if it matches the `.sha256` file choose **More info → Run anyway**.

To uninstall the suite, open **Settings → Apps → Installed apps → Valongo Audio → Uninstall**. Your kits, voices and settings stay.

### Linux

[![Watch the Linux installation guide (1:10)](https://img.youtube.com/vi/DnnK8dsDZec/maxresdefault.jpg)](https://youtu.be/DnnK8dsDZec)

```sh
sha256sum -c Trado-Casal-Linux-x86_64-beta*.tar.gz.sha256
tar -xzf Trado-Casal-Linux-x86_64-beta*.tar.gz
cd Trado-Casal-Linux-x86_64-beta*
./install-linux.sh
```

Run it without `sudo`. It installs Trado, Casal and Reza together, with `Reza.vst3` in `~/.vst3`; it asks whether to set up Pazo too. To uninstall, run `bash "$HOME/.local/share/Valongo Audio/uninstall-linux.sh"`. Your kits, voices and settings stay.

- [Code signing policy](https://github.com/valongo-audio/trado-casal/blob/main/CODE_SIGNING_POLICY.md)
- [Reza on valongoaudio.com](https://valongoaudio.com/reza/)
- [Online user guide](https://valongoaudio.com/docs/reza/)
- [Report a problem](https://github.com/valongo-audio/reza/issues)

## Working with a DAW MCP server

If your DAW has an MCP server connected to your AI app, Pazo can use it to add a Reza track with Trado in front and route it, then write the kit and the groove over Link as usual. Pazo neither bundles nor depends on any DAW MCP server. See [how Pazo works with a DAW MCP server](https://valongoaudio.com/docs/pazo/#working-with-a-daw-mcp-server) and the [list of DAW MCP servers](https://valongoaudio.com/docs/daw-mcp-servers/).

## Build from source

Plugin builds default to version `0.9.0` for development. Release builds set `VALONGO_RELEASE_TAG` before configuring CMake: for example `v1.0.0-beta.25` produces plugin version `0.9.25`. Beta numbers are limited to 1–255 for Audio Unit compatibility. This version alone does not identify a development commit.


CMake fetches JUCE automatically on first configuration.

**macOS.** Requirements: Xcode, `brew install cmake ninja`, and `pluginval` in `/Applications` for validation.

```sh
make build            # builds and installs Reza.vst3 and Reza.component for this Mac's architecture
make build-universal  # builds and installs x86_64 + arm64 and checks both with lipo
make test             # builds and runs the unit tests with ctest (does not install)
make validate         # build + pluginval level 5 (VST3 and AU) + auval
```

Installed locations: `~/Library/Audio/Plug-Ins/VST3/Reza.vst3` and `~/Library/Audio/Plug-Ins/Components/Reza.component`.

**Windows and Linux** build the VST3. On Windows, use an x64 developer prompt of Visual Studio 2022 or its Build Tools (*Desktop development with C++*), which includes CMake and Ninja. On Linux, the packages to install are listed in [`linux-plugins.yml`](.github/workflows/linux-plugins.yml).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVALONGO_COPY_PLUGINS=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

The plug-in is written to `build/Reza_artefacts/Release/VST3/Reza.vst3`; copy it to your VST3 folder. The installers are packaged from [trado-casal](https://github.com/valongo-audio/trado-casal).

## Documentation

- [User guide](docs/MANUAL.md)
- [Notices and third-party attributions](NOTICE.md)
- [Contributing](CONTRIBUTING.md)
- [Trademark policy](TRADEMARK.md)

## License

AGPL-3.0-or-later. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).
