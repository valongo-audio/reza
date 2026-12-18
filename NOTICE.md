# Notices

## License

Copyright (C) 2026 Valongo Audio.

Reza is free software under the **GNU Affero General Public License, version 3 or (at your option) any later version** (AGPL-3.0-or-later). The full license text is in [LICENSE](LICENSE).

Music, drum audio, and kits you create with Reza are 100% yours and royalty-free from Valongo Audio, including for commercial use.

## Engines and audio content

Reza has five engines: `CLUB`, `WARM`, `PCM`, `SNAP` and `REZA`. All of them are DSP synthesis, except that `CLUB` hats and cymbals and the whole `PCM` engine play the sample tables described below.

Reza ships no third-party audio apart from the CC0 1.0 sample tables versioned in `library/roms/` (see [library/roms/SOURCES.md](library/roms/SOURCES.md)). They are byte-for-byte copies of files published in the public domain under [CC0 1.0 Universal](https://creativecommons.org/publicdomain/zero/1.0/) by Fugue State Audio (https://fstateaudio.com), from the [stargate-sample-pack](https://github.com/stargatedaw/stargate-sample-pack). Attribution is not required by CC0; it is given here as a courtesy. The only other sample audio is what you load yourself (WAV / AIFF).

## Third-party software

- **[JUCE](https://juce.com) 8.0.16** is fetched at CMake configure time (`8.0.16-security`) and used under the AGPLv3 license.
- Development tools (CMake, Ninja, pluginval, auval) are used for building and validation only.

## Trademarks and non-affiliation

Valongo Audio, Reza, Trado, Casal, and Pazo are names and marks of Valongo Audio. Consistent with Section 7(e) of `AGPL-3.0-or-later`, the license does not grant permission to use Valongo Audio trademarks, trade names, logos, or product names; modified distributions and forks must use a distinct name and branding. See [TRADEMARK.md](TRADEMARK.md).

VST is a trademark of Steinberg Media Technologies GmbH. Audio Units, macOS and Logic Pro are trademarks of Apple Inc. Reza is an independent work. It is not affiliated with, endorsed by or sponsored by any hardware or software manufacturer, and all other product names are trademarks of their respective owners.

## Contributions

External contributions are accepted under the Valongo Audio Contributor License Agreement (CLA); see [CONTRIBUTING.md](CONTRIBUTING.md).
