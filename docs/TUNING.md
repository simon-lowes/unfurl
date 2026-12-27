# Tuning Unfurl

Where the sound is set, so the M8 listening pass can change it deliberately. Every
change to the sound with the Universal target fails the golden renders
(`tests/GoldenTests.cpp`) until they are regenerated on purpose (they use no other target:
see the profiles row for what guards those):

```bash
UNFURL_UPDATE_GOLDEN=1 ./build/tests/unfurl_tests "[golden]"
```

Commit the changed `tests/golden/*.txt` with a line on why the sound changed. Once v0.1
ships, a change that alters how an existing session sounds needs a new parameter whose
default keeps the old behaviour (see `CLAUDE.md`).

| What | Where | Now |
|---|---|---|
| Base target curve | `source/engine/targets/default.target` (data, no code) | Pink (−3 dB/oct) with gentle shelving below ~60 Hz and above ~12 kHz |
| Target profiles (Vocal, Bass, Drums, Full mix) | `source/engine/targets/vocal.target`, `bass.target`, `drums.target`, `mix.target` (data; each file says how it was built) | Vocal: 90 Hz high-pass shape, halfway to the ANSI S3.5 speech spectrum above 500 Hz. Bass: Universal to 400 Hz, then 3 dB/oct steeper and a 2.5 kHz low-pass shape. Drums: Universal with a 2nd-order high-pass shape at 30 Hz, a 2 dB dip around 500 Hz and 1.5 dB/oct shallower from 2 to 10 kHz. Those three are first drafts. Full mix: the mean long-term spectrum of 12,345 popular-music tracks (Elowsson and Friberg, AES Convention Paper 9762, 2017), generated once from the paper's Eq. 5 and 6 and held to them within 0.01 dB by `TargetTests` ("The Full mix target is the published mean spectrum of popular music"), so a version tuned by ear would be a new profile beside it, not an edit. None of the four has been listened to. No golden render uses them: retuning one fails only `TargetTests` (its shape checks, and for Full mix the equation) and perhaps the `[scorecard]` profile test or the display test, and moves scorecard row 16. Retuning one changes sessions that use it: after v0.1, add a new profile instead |
| Handle positions and shapes | `TargetCurve::handleHz`, `TargetCurve::handleShape` | Weight shelf 110 Hz, Body bell 350 Hz, Presence bell 3 kHz, Air shelf 10 kHz; ±6 dB |
| Band layout | `BandLayout::Config` | 32 ERB-spaced bands, 20 Hz–20 kHz |
| Analysis speeds | `analysisTimes()` in `SpectralAnalyser.cpp` | Attack/release: Fast 60/180 ms, Medium 250/750 ms, Slow 0.9/2.7 s; Fine ×2^±1.5 |
| Gain limits | `GainComputer::maxBoostDb`, `maxCutDb`, the 30–45 dB empty-band rule | +9 / −12 dB |
| Gain smoothing across bands | `GainComputer::smoothAcrossBands` | Two passes of [¼ ½ ¼] |
| Squash detector | `Squash.cpp`, `Squash::spreadWeight` | Release 100 ms, reference rise 1.5 s / fall 0.6 s, gain release 150 ms, threshold +2.75× expected noise spread |
| Squash character | `Squash::setCharacter` | Gentle 1.5:1 above 6 dB → firm 8:1 above 2 dB; range up to 12 dB |
| Colour | `Colour::bandWeights`, `bandBias`, `minDriveDb`, `maxDriveDb`, crossovers | Drive −24→+24 dB; weights low 1.0, mid 0.7, top 0.25; crossovers 200 Hz / 2.5 kHz |
| Auto-gain | `ToneShaper` (K-weighting, 3 s average, ±12 dB) | |
| Low latency filters | `FilterBankDesign::bandwidthInSpacings` | 1.8 band spacings |
| Factory presets | `PresetManager::factoryPresets` | Nine starting points |

Open questions from `docs/PLAN.md` that tuning should settle: one universal target or
per-source targets (vocal, drums, bass, mix bus); the price model and licence scheme.

Listening notes from black-box comparisons go in `docs/reference-listening.md`, as
observations only (clean-room rules in `docs/PLAN.md`).
