# Unfurl: product and build plan

Unfurl is an **adaptive tone shaper**: it listens to the incoming audio,
compares its tonal balance with a target, and nudges it there with dynamic EQ,
frequency-dependent compression and gentle saturation. One knob gets you most
of the way; a few musical controls shape the target.

Category reference: oeksound Bloom, Soothe-style spectral processors, and
"spectral balancing" tools generally. Unfurl is an **independent design**
(see Clean-room rules).

## Clean-room rules (non-negotiable)

- Never decompile, disassemble, debug, hook or otherwise reverse-engineer
  Bloom or any oeksound product (no REA, Ghidra, Hopper, IDA, Frida or similar
  on them). Never import their presets, curves, binaries or UI assets.
- Design from public DSP literature, general knowledge and our own listening.
- Black-box comparison is allowed only by Simon, on a legitimately licensed or
  trial copy: render the same test material through both and compare results
  by ear or by measurement. Write findings in `docs/reference-listening.md` as
  observations ("adds less low-mid than us on vocals"), never as copied
  numbers or curves.
- Don't use oeksound's names, branding, wording or layout. Our own control
  names, layout and look.

## Product spec (v1)

Formats: VST3, AU, CLAP on macOS (universal) and Windows; Linux VST3/CLAP as a
bonus. AAX later, behind the same licence gate as Drenched.

Controls:

| Control | What it does |
|---|---|
| **Amount** | How far towards the target the audio is pushed (0 = bypass-equivalent). Main control. |
| **Target shape** | Four musical handles that bend the target curve: **Weight** (low), **Body** (low-mid), **Presence** (upper-mid), **Air** (top). ±6 dB-ish on the target, not static EQ. |
| **Squash** | Frequency-dependent compression: tames bands that jump above the target in level. Range + ratio-ish character. |
| **Colour** | Per-band soft saturation for warmth; band-weighted so it thickens without fizz. |
| **Speed** | Attack/release of the adaptive analysis (Fast / Medium / Slow + fine control). |
| **Focus** | Frequency range Unfurl works in (low and high limits). |
| **Stereo** | Linked, L/R, M/S, Mid only, Side only. |
| **Quality** | Low latency / Normal / High (analysis resolution and processing path). |
| **Mix / Output / Delta** | Dry/wet, output gain with optional auto-gain, Delta to hear only what's changed. |

UI: a live display of the input spectrum, the target, and the gain Unfurl
applies, with the four handles draggable on it. A/B states, undo/redo,
resizable window, presets.

## DSP architecture

All DSP lives in `source/engine/`, JUCE-free and real-time safe.

1. **Analysis.** STFT (Hann, 50–75% overlap; size by Quality mode) on a
   sidechain copy of the input. Power is collected into perceptual bands
   (roughly ERB or third-octave spacing, 24–40 bands), smoothed across
   frequency and over time with Speed-dependent attack/release.
2. **Target.** A base reference curve plus the four handle offsets. Start with
   an analytic base (a pink-noise-like slope with gentle shelving at the
   extremes), then refine it by listening. Keep the curve data-driven
   (`source/engine/targets/`) so it can be tuned without code changes.
   Loudness-independent: compare *shape* (level-normalised spectra), not
   absolute level.
3. **Gain computer.** For each band: deviation = target − measured (dB),
   scaled by Amount, clamped to a safe range, smoothed. Squash adds downward
   gain where short-term band energy exceeds its slower average by more than a
   threshold (frequency-dependent compression). Gains are smoothed across
   bands to avoid narrow notches.
4. **Apply.**
   - **Normal/High:** apply band gains as a smooth spectral gain curve in the
     STFT domain (overlap-add), linear-phase, latency = FFT size (reported to
     the host).
   - **Low latency:** a bank of minimum-phase dynamic peaking/shelf biquads
     (or a crossover filterbank) driven by the same gains at control rate;
     near-zero latency.
5. **Colour.** Band-split (Linkwitz–Riley) soft saturation with 2–4×
   oversampling only on the saturated bands; level-compensated.
6. **Output.** Mix, output gain, auto-gain (loudness-matched), Delta.

Real-time rules: preallocate everything in `prepare()`, no locks or I/O on the
audio thread, lock-free FIFOs for the UI display data.

## Engineering setup

Mirror Drenched (`simon-lowes/Drenched`) wherever it makes sense: CMake ≥ 3.25,
C++20, the same JUCE fetch and licence approach (`cmake/Dependencies.cmake`),
Catch2 tests, PFFFT (or the FFT Drenched uses) for FFTs, CLAP via
clap-juce-extensions, GitHub Actions for macOS, Windows and Linux, pluginval in
CI, packaging and beta distribution as in Drenched.

## Testing

- Unit tests per engine component (analysis bands, target, gain computer,
  apply paths, colour).
- Behaviour tests on synthetic signals: pink noise with a +6 dB band bump
  should get a cut there; Amount 0 must null against the input; Delta + dry
  must null against the output.
- Latency: the reported latency equals the measured latency in every Quality
  mode.
- Golden renders of short test files, compared with a tolerance, so tuning
  changes are deliberate.
- Session compatibility: once v0.1 ships, old sessions must sound the same.
- pluginval at strictness 10 in CI; sanitizer builds (address, undefined,
  thread, realtime where available).

## Milestones

| # | Milestone | Done when |
|---|---|---|
| M0 | Scaffold: CMake, JUCE, Catch2, pass-through plugin in all formats, CI green on three OSes with pluginval | CI green |
| M1 | Analysis engine + tests | Band spectra match reference values on test signals |
| M2 | Target + gain computer + STFT apply (Normal mode), Amount and handles working | Behaviour tests pass; sounds plausible on drums, vocals, bass, mix bus |
| M3 | Squash | Transient-heavy material tamed per band without pumping |
| M4 | Colour | Level-matched, alias-free (measured) saturation |
| M5 | Low-latency path | Same gains via IIR bank; latency ≈ 0; within tolerance of Normal mode on steady signals |
| M6 | UI: spectrum, target, gain display, draggable handles, presets, A/B | Usable end to end |
| M7 | Stereo modes, Focus, auto-gain, Delta, state save/restore | All controls automatable and saved |
| M8 | Tuning pass with Simon's listening notes; packaging, signing, beta | Friends beta build |

## Open questions for Simon

- Price model and licence protection: same scheme as Drenched?
- Any must-have controls beyond the list above?
- Target curve presets: one universal target, or per-source (vocal, drums,
  bass, mix bus)?
