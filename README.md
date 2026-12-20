# Reza

**A drum synthesizer that answers to your touch.**

Play it softly and a drum turns darker, shorter and rounder. Lean in and it opens up and cracks. Reza gives you sixteen voices, five sound engines to mix inside one kit, and a Drum Buss that pulls it all together. Play it from Trado, your DAW or a pad controller.

- **Velocity is more than volume:** A ghost note is quieter, darker, shorter and softer in its attack. An accent brings the brightness, the click and the full pitch drop.
- **Five engines, one kit:** Each voice picks its own engine. Put a `WARM` kick under `PCM` hats and a `CLUB` clap, or move the whole kit to one engine from a single menu.
- **Six knobs to the sound you want:** Tune, Decay, Tone, Punch, Drive and Filter on every voice. Add your own WAV or AIFF as a layer when you want some skin on the synth.
- **A bus that makes it a kit:** Glue, drive, transients, boom, tilt and a soft clipper on Main. Prefer your own chain? Each voice also has a direct out.

Every sound is DSP; the only recorded audio inside the plug-in is the CC0 sample tables in `library/roms/`, and the sample layer only loads your own files.

## Status

Reza is in **Open Public Beta**, like Trado and Casal. Builds are Universal (`x86_64` + `arm64`), macOS 10.15 or later, JUCE 8 + CMake. Main target hosts: Studio Pro 8, Logic Pro, Bitwig Studio and Ableton Live 12.

## Install

Reza comes in the signed and notarized [Trado & Casal installer for macOS](https://github.com/valongo-audio/trado-casal/releases/download/v1.0.0-beta.11/Trado-Casal-macOS-beta11.pkg) (latest: `v1.0.0-beta.11`). Leave Reza's **VST3** and **Audio Unit** components checked; both also install the factory kits and voices. You can untick Trado, Casal and Pazo if you only want Reza.

- [Reza on valongoaudio.com](https://valongoaudio.com/reza/)
- [Online user guide](https://valongoaudio.com/docs/reza/)
- [Report a problem](https://github.com/valongo-audio/reza/issues)

## DAW integrations (optional, experimental)

With Pazo, your AI app can also work with your DAW through a third-party DAW MCP: **REAPER** (`pazo setup --reaper-mcp`), **Ableton Live** (`--ableton-mcp`) or **Bitwig Studio** (`--bitwig-mcp`). REAPER is the one we have tested most, with very good results. Try:

- *“Set up a REAPER track with Trado playing Reza and make me a dark techno kit and groove.”*
- *“List the FX on the Drums track in REAPER and add a gentle compressor after Reza.”*

Credits: [REAPER MCP](https://github.com/TwelveTake-Studios/reaper-mcp) by TwelveTake Studios LLC, [AbletonMCP](https://github.com/ahujasid/ableton-mcp) by Siddharth Ahuja (`ahujasid`) and [WigAI](https://github.com/fabb/WigAI) by fabb, all MIT. They are independent projects, not bundled with Pazo. [Setup and limits](https://valongoaudio.com/docs/pazo/#optional-third-party-daw-mcp-servers-experimental).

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
