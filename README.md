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

Reza is in **Open Public Beta**, like Trado and Casal. Builds are Universal (`x86_64` + `arm64`), macOS 10.15 or later, JUCE 8 + CMake. Main target hosts: Studio Pro 8, Logic Pro, Bitwig Studio and Ableton Live 12.

## Install

[![Watch the macOS installation guide (1:10)](https://img.youtube.com/vi/iGjTkvrLKTI/maxresdefault.jpg)](https://youtu.be/iGjTkvrLKTI)

Reza comes in the signed and notarized [Trado & Casal installer for macOS](https://github.com/valongo-audio/trado-casal/releases/download/v1.0.0-beta.19/Trado-Casal-macOS-beta19.pkg) (latest: `v1.0.0-beta.19`). Leave Reza's **VST3** and **Audio Unit** components checked; both also install the factory kits and voices. You can untick Trado, Casal and Pazo if you only want Reza.

- [Reza on valongoaudio.com](https://valongoaudio.com/reza/)
- [Online user guide](https://valongoaudio.com/docs/reza/)
- [Report a problem](https://github.com/valongo-audio/reza/issues)

## Working with a DAW MCP server

If your DAW has an MCP server connected to your AI app, Pazo can use it to add a Reza track with Trado in front and route it, then write the kit and the groove over Link as usual. Pazo neither bundles nor depends on any DAW MCP server. See [how Pazo works with a DAW MCP server](https://valongoaudio.com/docs/pazo/#working-with-a-daw-mcp-server) and the [list of DAW MCP servers](https://valongoaudio.com/docs/daw-mcp-servers/).

## Build from source

Requirements: Xcode, `brew install cmake ninja`, and `pluginval` in `/Applications` for validation.

```sh
make build            # builds and installs Reza.vst3 and Reza.component for this Mac's architecture
make build-universal  # builds x86_64 + arm64 and checks both with lipo
make test             # builds and runs the unit tests with ctest (does not install)
make validate         # build + pluginval level 5 (VST3 and AU) + auval
```

Installed locations: `~/Library/Audio/Plug-Ins/VST3/Reza.vst3` and `~/Library/Audio/Plug-Ins/Components/Reza.component`.

## Documentation

- [User guide](docs/MANUAL.md)
- [Notices and third-party attributions](NOTICE.md)
- [Contributing](CONTRIBUTING.md)
- [Trademark policy](TRADEMARK.md)

## License

AGPL-3.0-or-later. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).
