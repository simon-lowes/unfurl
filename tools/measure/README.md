# Measurement harness

`unfurl_measure` prints the objective figures behind `docs/SCORECARD.md`. It drives the
engine (`ToneShaper`) directly, without JUCE, on synthetic material (the same generators
the tests use, `tests/ProgrammeMaterial.h`) and four short real recordings (`corpus/`,
CC BY 4.0, never shipped), so every figure is reproducible on any machine.

```bash
cmake --build build --target unfurl_measure
./build/tools/measure/unfurl_measure            # full figures (about 30 s)
./build/tools/measure/unfurl_measure --quick    # shorter material, as CI runs it
./build/tools/measure/unfurl_measure --out figures.md
```

CI runs the quick version on macOS, Windows and Linux and puts the table on each job's
summary page and in an `Unfurl-Measurements-<OS>` download. The figures the scorecard
treats as must-not-regress are also unit tests (`tests/MeasureTests.cpp`, tag
`[scorecard]`).

## What it measures

Everything runs at 48 kHz with the plug-in's defaults (Amount 50%, Medium, Normal, Squash
and Colour off) unless a row says otherwise.

| Figure (ID prefix) | How |
|---|---|
| Target error (`target.`) | Long-term spectrum of the output in the engine's 32 ERB bands (4096-point analysis, after the first seconds), against the target curve: RMS over 40 Hz–16 kHz of target minus measured, after removing their median difference, so only shape counts. Bands more than 30 dB short in the unprocessed source are skipped in every render of that source (the engine treats them as empty), so all renders of a source are scored on the same bands. Sources: synthetic vocal, drums, bass, mix and pink noise with a +6 dB bump at 1 kHz. |
| Reachable floor (`target.*.floor`, `target.mean.reachable100`) | The least target error any set of band gains could leave if, like Unfurl, it may lift a band at most 9 dB and cut it at most 12 dB relative to the others (level is free): the window slid to where it leaves least, scored as above. Error above the floor is the engine's shortfall; error below it no band gain can remove. `reachable100` is the share of (unprocessed less floor) removed at Amount 100%. |
| Curve floor (`*.curvefloor`, `*.curvereachable100.*`) | The reachable floor assumes each band can be set on its own, but Unfurl applies its band gains as a curve drawn between band centres and reads a band as a triangle reaching to its neighbours, so a band can read mostly a neighbour's energy and barely follow its own gain. The curve floor is the least error found for fixed band gains (each within -12 to +9 dB) applied that way to the unprocessed long-term spectrum (`longTermBinPowers()`, read through the bands exactly as `longTermBands()`), scored as above: a bounded Levenberg-Marquardt search with exact derivatives, started from the band floor's gains and from none. It is never below the band floor, and, being a search, may sit slightly above the true least error (12 more random starts lowered none by more than 0.03 dB). Time-varying gains could in principle do a little better than fixed ones; Unfurl's long-term figures are meant to be judged against fixed ones. Given for the synthetic sources, the capture pairs and the real recordings. |
| Target profiles (`target.*.profile.*`) | Vocal and bass scored against their own profiles (`source/engine/targets/vocal.target`, `bass.target`), unprocessed and with that profile chosen; `target.mean.*.profile` averages them with the other sources on Universal. `*.newinstance` scores vocal and bass against their own profiles, and synthetic and real drums against the Drums curve, through Universal and through their own profile with a new instance's settings (Steady, Long-term match with Full reach, Precise and Band fit, and Clean) at Amount 100% and 50%. |
| Real recordings (`target.real.*`, `level.real.*`, `movement.real.*`) | Four 12 s excerpts of one song in AlbumDB (`corpus/README.md`): the raw lead vocal, raw drum kit and raw bass, and the released master. Each excerpt plays twice and only the second pass is scored, so Long-term match has settled. Target error (Universal target, scored as above) unprocessed, at Amount 50% and 100%, with Long-term match, and with Long-term match, Full reach, Precise and Band fit; the reachable floor; loudness independence on the mix and gain movement on the drums (Medium), default and with the long-term options. `target.real.count` says how many files were found (a figure is left out rather than guessed if one is missing). |
| Loudness independence (`level.`) | The long-term EQ curve (output minus input per band) with the mix at 0, -18 and -36 dB; the largest difference from the 0 dB curve. |
| Pumping (`pump.`) | Steady pink noise with a 60 Hz kick every half second: the peak-to-peak swing of the engine's mean gain above 1 kHz, where the kick has no energy. Any swing there is the kick moving gains in bands it doesn't touch. |
| Settled pumping (`pump.*.settled`) | The pumping figure with a new instance's settings (Steady, and Long-term match with Full reach, Precise and Band fit) and with Steady alone, on the noise and kick for twice as long, scored on the second half only: the plain `pump.` figures start 5 s in, while Long-term match is still settling, so with it on they count its settling too. |
| Settling (`settle.drums.`) | Drums from a reset (as when a host prepares the plug-in, usually before an offline bounce) with Steady, with and without the four long-term options: each band's gain averaged over each second; the settled value is the mean of the last quarter; the figure is when the last second with any scored band more than 1 dB from it ends. |
| Gain movement (`movement.`) | On drums: each band's standard deviation of gain over time, averaged over 40 Hz–16 kHz. |
| Steady level (`*.steady`) | The target, loudness, pumping and movement figures again with Steady level on (`steadyLevel`), so the option's cost and benefit sit beside the default's. |
| Long-term match (`*.longterm`) | The target, loudness, pumping, movement and null figures again with Long-term match on (`longTermMatch`), and the target and pumping figures with both options on (`*.steady.longterm`). |
| THD+N (`thdn.`) | A 1 kHz sine at -12 dBFS; least-squares fit of the sine over 2 steady seconds, residual against fit. |
| Inharmonic spurs (`alias.`) | A 6997 Hz sine at -6 dBFS with Colour at 100%: power everywhere except the fundamental and its harmonics below Nyquist (aliases, intermodulation, modulation noise), against the fundamental. |
| Pre-ringing and phase (`prering.`, `phase.`) | The response to a click under bumped pink noise (difference of two renders with and without the click, Speed Slow so the click barely moves the gains): energy arriving before the click, how long before it the response first passes -40 dB of its peak, and the largest phase departure from a pure delay over 50 Hz–15 kHz. `prering.filter.` repeats the energy with the click 20 dB down: what still arrives early then is mostly the filter itself, not the frame's gains reacting to the click (in Normal and High a frame's gains reach every sample of the frame, so the gains can move a little before a loud click arrives, in either phase). |
| Full reach (`*.longterm.fullreach`) | The target, loudness, pumping, movement and null figures again with Long-term match and Full reach on (`fullReach`; it refines Long-term match and does nothing without it, which a test checks sample for sample), and the target and pumping figures with Steady level as well. |
| Precise (`*.longterm.fullreach.precise`, `*.longterm.precise`) | The target, capture, loudness, pumping, movement and null figures again with Precise on as well (`preciseMatch`: the long-term aim isn't smoothed across bands; it refines Long-term match and does nothing without it, which a test checks sample for sample). Because a sharper curve has a longer impulse response, the THD+N, pre-ringing and phase figures are repeated for every mode with Long-term and Full reach, with and without Precise (`thdn.longterm.fullreach.*`, `prering.*.longterm.fullreach.*`, `phase.max.longterm.fullreach.*`). |
| Band fit (`*.longterm.fullreach.precise.bandfit`) | The target, capture, profile, loudness, pumping, movement, null, THD+N, pre-ringing and phase figures again with Band fit on as well (`bandFit`: the long-term trim lands in the long-term spectrum as meant, allowing for the curve drawn between band centres; it refines Long-term match and does nothing without it, which a test checks sample for sample). `cpu.normal.longterm.fullreach.precise[.bandfit]` is the CPU with the long-term options, without and with it. |
| Phase option (`*.minphase`) | The THD+N, pre-ringing, phase, null, latency and CPU figures again for Normal and High with Phase Minimum (`phase`); Low latency is minimum phase already. |
| Clean (`*.clean`) | The THD+N, aliasing, pre-ringing, phase, null, latency and CPU figures again for Normal and High, in both phases, with Clean on (`clean`: the gains applied through a half-length frame zero-padded in the same FFT, so a fixed gain curve is one fixed filter), with and without the long-term options; the target figures at Amount 50% and 100% (`target.mean.reduction*.clean`) and with Long-term match, Full reach, Precise and Band fit (`target.*.longterm.fullreach.precise.bandfit.clean`), since its shorter impulse response smooths the curve a little. |
| Capture (`capture.`) | A reference's curve learned as the plug-in's Capture learns it (`captureCurve()`: the reference through a ToneShaper with capturing on, then off), then another source rendered with the Captured target at Amount 100%, alone and with Long-term match and Full reach, scored as the target figures are but against the reference's own long-term spectrum (so how faithfully Capture learned it counts too). Pairs: vocal, drums and bass to the mix; the mix to the vocal. `cpu.normal.capturing` is the CPU figure while Capture listens. `capture.*.sidechain` capture the reference from the sidechain while the source plays as the input (Sidechain on), as a reference on another track would be; `capture.sidechain.curvediff` is how far that curve is from the one captured with the reference as the input. `capture.file.curvediff` is how far a curve learned as Capture from a file learns it (`ReferenceCapture`, fed in the plug-in's 65536-sample pieces) is from the same reference played through Capture, over every pair's reference. |
| Sidechain (`sidechain.`) | The mix as the input with the vocal on the sidechain, Amount 100%, per mode. `gains.maxdiff`: the largest band-gain difference, over every block, between that and the vocal rendered as the input (0 means the key is analysed exactly as an input would be, over the same stretch of time). `null.off`: the output with the vocal routed but Sidechain off, against no sidechain at all. `cpu.normal.sidechain` is the CPU figure with a stereo sidechain (it includes copying the key into the harness's padded buffers). |
| Null (`null.`) | Amount 0 against the input, latency removed. |
| Latency (`latency.`) | Cross-correlation lag of the raw output against the input, minus the reported latency, worst of 44.1, 48 and 96 kHz. |
| CPU (`cpu.`) | Wall time to process 20 s of stereo mix (Squash 6 dB, Colour 30%) as a share of real time on one core, the fastest of three renders (single renders moved by up to a point between runs on a busy machine). `cpu.*.plain` repeats it with Squash and Colour off, which isolates each mode's apply path (`cpu.lowlat.mono.plain` on one channel, as a mono track or each channel of L/R and M/S runs): Colour's oversampled saturation is the same in every mode and costs more than any path. Depends on the machine: compare figures from the same machine only. |

## Limits

- Most material is synthetic: it has the spectral and dynamic shape of each kind of source,
  not the detail of real recordings. The real corpus is one song, one singer and one
  engineer's recording chain; more songs and genres (CC0 or CC BY, recorded in `NOTICE.md`)
  would make the real figures less particular to it.
- No perceptual score yet. ViSQOL (Apache-2.0; the pure-Python port needs no Bazel) is the
  only permissively licensed candidate found, but it was trained on codec and network
  degradations and compares against a reference: for a tone shaper the dry signal is not
  the ideal output, so a score against it would only measure how much changed.
- Never measure another product with this tool. Comparisons with other processors are
  Simon's, by ear or with `tools/compare`, under the clean-room rules in `docs/PLAN.md`.
