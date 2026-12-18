# Third-party software

Unfurl is proprietary software. All rights reserved.

It is built with the following third-party components. Each is licensed for use in
closed-source commercial software. GPL-licensed code must never be added to this
repository.

| Component | Use | Licence |
| --- | --- | --- |
| [JUCE](https://juce.com) 9 | Plugin wrappers, GUI, platform layer | JUCE Starter or paid JUCE licence (not the AGPL option) |
| [clap-juce-extensions](https://github.com/free-audio/clap-juce-extensions) | CLAP format | MIT |
| [CLAP](https://github.com/free-audio/clap) | CLAP format | MIT |
| [clap-helpers](https://github.com/free-audio/clap-helpers) (inside clap-juce-extensions) | CLAP format | MIT |
| [pffft](https://github.com/marton78/pffft) | FFT for analysis and the spectral apply path | BSD-style FFTPACK licence (Julien Pommier, Hayati Ayguen, Dario Mambro, UCAR) |

JUCE compiles these into the plug-in from its own source tree:

| Component | Use | Licence |
| --- | --- | --- |
| [VST3 SDK](https://github.com/steinbergmedia/vst3sdk) | VST3 format | MIT (Steinberg Media Technologies) |
| [Audio Unit SDK](https://github.com/apple/AudioUnitSDK) | Audio Unit format (macOS) | Apache-2.0 (Apple) |
| [FLAC](https://xiph.org/flac/), [Ogg, Vorbis](https://xiph.org), [Opus, opusfile, libopusenc](https://opus-codec.org) | Audio file codecs (compiled in by JUCE's audio formats module; Capture from a file reads reference tracks with them) | BSD-3-Clause (Xiph.Org Foundation and contributors) |
| [zlib](https://zlib.net) | Compression | zlib (Jean-loup Gailly, Mark Adler) |
| [libpng](http://www.libpng.org/pub/png/libpng.html) | Images | libpng licence |
| [libjpeg](https://ijg.org) | Images | IJG licence (this software is based in part on the work of the Independent JPEG Group) |
| [libwebp](https://chromium.googlesource.com/webm/libwebp) | Images | BSD-3-Clause (Google) |
| [HarfBuzz](https://harfbuzz.github.io) | Text shaping | MIT ("Old MIT") |
| [SheenBidi](https://github.com/Tehreer/SheenBidi) | Bidirectional text | Apache-2.0 (Muhammad Tayyab Akram) |
| [LunaSVG](https://github.com/sammycage/lunasvg), [PlutoVG](https://github.com/sammycage/plutovg) | SVG drawing | MIT (Samuel Ugochukwu) |

The pffft licence, and several of the others, require their copyright notices and
disclaimers to be reproduced in documentation shipped with binaries. The installers show
all of them in full on their licence page and install them beside the plug-ins:
`packaging/third-party-licences.txt`, built by `tools/third_party_licences.py` from this
file and each component's licence. Rebuild it whenever this file or a dependency changes
(CI checks it is up to date).

Tools used only to build, test and package Unfurl, never shipped inside it:
[Catch2](https://github.com/catchorg/Catch2) (unit tests; BSL-1.0),
[pluginval](https://github.com/Tracktion/pluginval) 1.0.4 (plug-in validation in CI, built
and run as a separate program, never linked; GPL-3.0),
[clap-validator](https://github.com/free-audio/clap-validator) 0.3.2 (CLAP validation in CI;
MIT), [Inno Setup](https://jrsoftware.org/isinfo.php) (Windows installer; its own licence
allows commercial use), Apple's `pkgbuild`/`productbuild`, and
[pandoc](https://pandoc.org) (run as a separate program to turn the user guide into HTML;
its output is our own text; GPL), and, for the perceptual score in `tools/measure/perceptual.py`
(installed with pip in CI, never vendored): [visqol-python](https://github.com/talker93/visqol-python)
3.8.0 (a Python port of Google's [ViSQOL](https://github.com/google/visqol), with its trained
audio model; Apache-2.0), [NumPy](https://numpy.org) and [SciPy](https://scipy.org) (BSD-3-Clause),
[soundfile](https://github.com/bastibe/python-soundfile) (BSD-3-Clause),
[libsvm](https://github.com/cjlin1/libsvm) (BSD-3-Clause) and [Numba](https://numba.pydata.org)
(BSD-2-Clause). Never its `fftw` extra: pyFFTW is GPL.

Test material, used only by the measurement harness and its tests (`tools/measure/corpus/`),
never shipped: four 12 s excerpts from the song "No More Mr Nice Guy" in **AlbumDB** (Tom
McKenzie, Eloi Moliner and Alec Wright, "A multitrack dataset of a ten-song album with stereo
and immersive 7.1.4 masters", AES 160th Convention, 2026;
[doi:10.5281/zenodo.19683001](https://doi.org/10.5281/zenodo.19683001)), licensed
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Music by Tom McKenzie. Changed:
excerpted, drum stems summed, mixed to mono, resampled to 48 kHz and normalised (details in
`tools/measure/corpus/README.md`).

VST is a trademark of Steinberg Media Technologies GmbH, registered in Europe and other
countries. Audio Units is a trademark of Apple Inc.

## Published methods used (no code copied)

Designed from public DSP literature only (see the clean-room rules in `docs/PLAN.md`):

- Equivalent rectangular bandwidth scale: Glasberg and Moore, "Derivation of auditory
  filter shapes from notched-noise data", Hearing Research 47 (1990).
- Weighted overlap-add STFT processing: Crochiere (1980); Allen and Rabiner (1977).
- Peaking and shelving biquads: Robert Bristow-Johnson, "Cookbook formulae for audio EQ
  biquad filter coefficients".
- Linkwitz–Riley crossovers: Linkwitz (1976).
- Polyphase IIR half-band filters: Valenzuela and Constantinides, "Digital signal
  processing schemes for efficient interpolation and decimation", IEE Proceedings (1983).
- Pink noise generation for tests: Paul Kellett's published filter (tests only).
- ViSQOL v3 (measurement only): Chinen, Lim, Skoglund, Gureev, O'Gorman and Hines,
  "ViSQOL v3: An Open Source Production Ready Objective Speech and Audio Metric", QoMEX
  2020.
