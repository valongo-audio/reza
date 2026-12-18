# Reza

> **Experimental:** the sound, parameters and kit format may change between versions, without migration. Keep the version you used for projects you care about.

A drum synthesizer for macOS, as a **VST3** and **Audio Unit** instrument, built around **musicality** and **easy mixing**. It has no internal sequencer: play it from your DAW or from [Trado](https://github.com/valongo-audio/trado-casal).

- **16 independent voices** (`Bank A` + `Bank B`) with a General MIDI default map, choke on the hats and an optional Synth + Sample Layer (WAV / AIFF).
- **Five engines**, chosen per voice: `CLUB`, `WARM`, `PCM`, `SNAP` and `REZA`. Every sound is DSP; the only recorded audio inside the plug-in is the CC0 sample tables in `library/roms/`, and the Sample Layer only loads your own files.
- **A fast channel strip** per voice (bipolar filter, EQ, compressor, drive, pan, volume, mute/solo, Humanize), a **17-bus stereo multi-out** (`Main` + 16 direct outs) and a mix-oriented **Drum Buss** (Glue, Drive, Transients, Boom, Tilt, Soft Clipper).
- **SCULPT**, a per-voice design layer (colour, filter envelope, phase snap, exciter) that works on any engine.

## Status

Reza is **Experimental** (see the note at the top). Builds are Universal (`x86_64` + `arm64`), macOS 10.15 or later, JUCE 8 + CMake. Main target hosts: Studio Pro 8, Logic Pro, Bitwig Studio and Ableton Live 12.

## Install

Reza comes in the signed and notarized [Trado & Casal installer for macOS](https://github.com/valongo-audio/trado-casal/releases), from version `v1.0.0-beta.7`. Leave **Reza (Experimental) — VST3** and **— Audio Unit** checked; both also install the factory kits and voices. You can untick Trado, Casal and Pazo if you only want Reza.

- [Reza on valongoaudio.com](https://valongoaudio.com/reza/)
- [Online user guide](https://valongoaudio.com/docs/reza/)
- [Report a problem](https://github.com/valongo-audio/reza/issues)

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
