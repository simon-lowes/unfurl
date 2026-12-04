# Scorecard

Where Unfurl stands against the best tools of its kind, by measurement and by public
documentation. Unfurl's figures come from `tools/measure` (how each is measured:
`tools/measure/README.md`); run it to refresh them. Competitor figures come only from
their public manuals, product pages and reviews (linked). Nothing here comes from
running, inspecting or measuring another product (clean-room rules, `docs/PLAN.md`).

"Not published" means no public figure was found; the target is then our own bar.

Last refreshed: 2026-12-04 (Steady level added; research checked the same day).

## Measured qualities

| # | Quality | Unfurl now | Best documented competitor | Target | Gap |
|---|---|---|---|---|---|
| 1 | Reaching the target: share of long-term shape error removed at Amount 100% (corpus mean; `target.mean.reduction100`) | 28.9% (7.62 → 5.42 dB RMS). Amount 50% removes 27.9%: Amount 100% adds almost nothing, and on drums and mix it ends further from the target than 50% (drums 4.05 → 4.38, mix 1.80 → 2.04 dB). With Steady on: 27.3% at 100%, 27.4% at 50% (`target.mean.reduction*.steady`) | Not published. smart:EQ 4 and Ozone 12 Stabilizer match long-term references and profiles ([smart:EQ 4 manual](https://sonible.com/wp-content/uploads/2024/02/manual-smEQ4_ES.pdf), [Stabilizer](https://www.izotope.com/en/products/ozone/features/stabilizer)) | ≥ 60% at Amount 100%, and Amount 100% never further than 50% | **Large** |
| 2 | Cross-band pumping: gain swing above 1 kHz caused by a kick under steady noise (`pump.*`) | With **Steady** on: Fast 0.62 dB p-p; Medium 0.33; Medium with Squash 6 dB 0.33 (`pump.*.steady`). Steady off (the default, as earlier betas): Fast 7.22; Medium 2.44; Squash 6 dB 2.44 | Not published | ≤ 1 dB at Fast, ≤ 0.5 dB at Medium | Met with Steady on; open while it is off by default |
| 3 | Gain movement on drums, mean per-band SD (`movement.drums.*`) | With Steady on: Fast 1.80 dB; Medium 0.83 dB (`movement.drums.*.steady`). Off: Fast 2.95; Medium 2.10 | Not published | Medium ≤ 1.5 dB without losing row 1 | Met with Steady on, at a cost to row 1 of 1.5 points (below) |
| 4 | Pre-ringing, Normal and High (`prering.*`) | -34.1 dB of the response before the click (Normal), -34.0 (High); Low latency none | Bloom's Normal and High are mixed-phase and its cuts always minimum-phase ([manual](https://oeksound.com/manuals/bloom)); Pro-Q 4 and Soothe 3 offer minimum or natural phase beside linear ([Pro-Q 4](https://www.fabfilter.com/help/pro-q/using/processingmode), [Soothe 3](https://oeksound.com/manuals/soothe3)) | A phase option for Normal and High with pre-ringing ≤ -60 dB | Medium |
| 5 | Phase shift correcting a +6 dB bump (`phase.max.*`) | Normal 1.6°, High 1.9° (linear phase); Low latency 12.7° | Linear-phase modes in Pro-Q 4, Soothe 3, smart:EQ 4 (figures not published) | Hold | Held |
| 6 | THD+N on a 1 kHz sine, Colour off (`thdn.*`) | Low latency -127.5 dB; Normal -83.9; High -89.8 (the residue in Normal and High is sidebands at the STFT hop rate, ±93.75 Hz, about -85 dB) | Not published | ≤ -100 dB in every mode | Small |
| 7 | Aliasing with Colour at 100%, 7 kHz sine at -6 dBFS (`alias.colour100.*`) | -93.9 dB in every mode | Not published (Kelvin advertises linear-phase oversampling in four quality modes: [Kelvin](https://toneprojects.com/kelvin-tone-shaper.html)) | ≤ -90 dB | Held |
| 8 | Loudness independence: EQ curve change across 0/-18/-36 dB input (`level.*`) | 0.00 dB (default, Squash 6 dB, and Steady on) | Not published | ≤ 0.1 dB | Held |
| 9 | Null at Amount 0 (`null.amount0.*`) | Low latency -345.8 dB; Normal -138.7; High -139.2 | Not published | ≤ -120 dB | Held |
| 10 | Latency accuracy, reported against measured (`latency.error.*`) | 0 samples in every mode at 44.1/48/96 kHz | Not published | 0 | Held |
| 11 | Lowest latency (`latency.ms48.lowlat`) | 0 samples (Low latency) | Soothe 3 low latency 0 samples at 44.1/48 kHz ([manual](https://oeksound.com/manuals/soothe3)); Bloom low latency 64 samples, 1.33 ms ([manual](https://oeksound.com/manuals/bloom)); Pro-Q 4 zero latency 0 | 0 | Held |
| 12 | Latency of the high-resolution modes at 48 kHz (`latency.ms48.*`) | Normal 42.7 ms (2048); High 85.3 ms (4096) | Soothe 3 regular 2304 samples (48 ms at 48 kHz), linear phase 3456 (72 ms); smart:EQ 4 linear phase about 70 ms; Pro-Q 4 linear phase Low 3072 samples at 44.1 kHz (70 ms) | Hold | Held |
| 13 | CPU, stereo, Squash and Colour on (`cpu.*`) | Low latency 4.9%, Normal 3.9%, High 3.5% of one core (cloud container; compare like with like) | Not published as figures (Pro-Q 4 "very low"; Soothe 2's eco resolution "roughly halves CPU") | Low latency ≤ Normal | Small |
| 14 | Perceptual score | Not measured (see `tools/measure/README.md`: ViSQOL is the only permissive metric found, and it scores against a reference, which a tone shaper doesn't have) | Not published | A meaningful metric, or a documented reason none applies | Open |
| 15 | Real recordings in the corpus | Synthetic only | n/a | Add CC0 vocal, drums, bass and mix stems, licences in `NOTICE.md` | Open |

## Features

| # | Feature | Unfurl | Best competitor (source) | Target |
|---|---|---|---|---|
| F1 | Target profiles per source (vocal, drums, bass, mix) | One universal target with four handles; nine factory presets | smart:EQ 4: universal plus instrument, vocal, dialogue and genre profiles ([manual](https://sonible.com/wp-content/uploads/2024/02/manual-smEQ4_ES.pdf)); Ozone 12 Stabilizer: 25 genre targets ([Stabilizer](https://www.izotope.com/en/products/ozone/features/stabilizer)) | Per-source targets as new options (the existing target stays as it is) |
| F2 | Learn a target from a reference track | No | smart:EQ 4 (about 6 s of reference), Ozone Track Referencing, Pro-Q 4 EQ Match | New option |
| F3 | External sidechain for the analysis | No (stereo in, stereo out) | Bloom ([manual](https://oeksound.com/manuals/bloom)), Soothe 3, TDR Nova, Pro-Q 4 | Add |
| F4 | Phase choice for the high-resolution modes | Linear phase only (Normal, High); minimum phase in Low latency | Pro-Q 4 zero latency / natural / linear; Soothe 3 minimum or linear | Add a minimum or mixed-phase option (row 4) |
| F5 | Delta (hear what changed) | Yes | Soothe 3, Soothe 2, TDR Nova (GR delta) | Held |
| F6 | Auto-gain | Yes (K-weighted, ±12 dB) | smart:EQ 4, Kelvin, Bloom's "Set" trim | Held |
| F7 | Stereo modes | Linked, L/R, M/S, Mid only, Side only | Bloom: linked, M/S, L/R; Soothe 3: L/R or M/S with link amount and multichannel to 9.1.6 | Held (link amount is a candidate) |
| F8 | Transient/sustain separation | Squash (frequency-dependent compression) | Ozone 12 transient/sustain modes | Candidate |
| F9 | Multi-instance awareness | No | smart:EQ 4 group mode, up to 10 instances on 3 layers | Later |
| F10 | Render-time top quality | No | Soothe 3 "always render on ultra", Kelvin render at Pristine | Candidate |
| F11 | Undo/redo, A/B, presets, resizable UI | Yes | Bloom presets with a user default | Held |

## Competitor releases to watch

- Soothe 3 (19 May 2026; 1.0.6 on 10 Nov 2026): rebuilt DSP, low-latency tracking mode,
  linear phase, Detail control, multichannel ([changelog](https://oeksound.com/changelog/soothe3)).
- Bloom 1.1.4 (10 Nov 2026): fixes only ([changelog](https://oeksound.com/changelog/bloom/)).
- Ozone 12 (about Sept 2025): Stem EQ, 25 Stabilizer genre targets ([blog](https://www.izotope.com/community/blog/ozone-12)).
- Pro-Q 4 (12 Dec 2024): spectral dynamics, characters, EQ Match ([news](https://www.fabfilter.com/news/1733994000/fabfilter-releases-pro-q-4-equalizer-plug-in)).
- smart:EQ 4 is still current; no smart:EQ 5 found.

## Next up

Row 1 is now the biggest gap: Amount 100% adds little, and drums and mix end further from
the target at 100% than at 50%. A likely cause to test first: the gains are worked out from
dB-averaged short-term levels, while the long-term spectrum is power-averaged, so loud
moments dominate what the output's long-term balance becomes. Any fix changes how existing
settings sound, so it must arrive as a new option or mode. Then row 4 (a phase option) and
F3 (sidechain). Whether Steady should be on in new instances is Simon's call (the beta rule
keeps it off for every existing session either way).

## History

| Date | Change | Figures |
|---|---|---|
| 2026-12-04 | Scorecard and `tools/measure` harness added | Baseline |
| 2026-12-04 | **Steady** (`steadyLevel`, off by default): the power-keeping offset follows the signal over 1.5 s instead of every frame, so a loud moment in one region no longer lifts every other band | With Steady on: pumping Fast 7.22 → 0.62 dB p-p, Medium 2.44 → 0.33; drums movement Medium 2.10 → 0.83 dB, Fast 2.95 → 1.80; reach at 100% 28.9 → 27.3%, at 50% 27.9 → 27.4%; loudness independence, null and latency unchanged. Every figure with Steady off is identical to before |
