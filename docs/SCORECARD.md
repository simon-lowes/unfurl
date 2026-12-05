# Scorecard

Where Unfurl stands against the best tools of its kind, by measurement and by public
documentation. Unfurl's figures come from `tools/measure` (how each is measured:
`tools/measure/README.md`); run it to refresh them. Competitor figures come only from
their public manuals, product pages and reviews (linked). Nothing here comes from
running, inspecting or measuring another product (clean-room rules, `docs/PLAN.md`).

"Not published" means no public figure was found; the target is then our own bar.

Last refreshed: 2026-12-05 (Full reach added; research last checked 2026-12-04).

## Measured qualities

| # | Quality | Unfurl now | Best documented competitor | Target | Gap |
|---|---|---|---|---|---|
| 1 | Reaching the target: share of long-term shape error removed at Amount 100% (corpus mean; `target.mean.reduction100`) | Default: 33.8% (7.62 → 5.05 dB RMS); Amount 50% removes 32.0%, and on drums and mix 100% ends further from the target than 50% (drums 4.05 → 4.38, mix 1.80 → 2.04 dB). With **Long-term** on: **40.3%** at 100% and 33.6% at 50% (`*.longterm`); drums 3.02, mix 0.96 dB at 100%, and 100% is never further than 50% on any source. Both Steady and Long-term: 40.5%. With **Long-term and Full reach**: **57.8%** at 100% and 40.7% at 50% (`*.longterm.fullreach`); vocal 5.61, drums **1.38**, bass **7.44**, mix 0.95 dB at 100%, and 100% never further than 50%; with Steady as well 58.0%. **Reachable floor** (`target.*.floor`: the least error any band gains within Unfurl's +9/-12 dB limits could leave, level free): vocal 3.34, drums 0.31, bass 7.09, mix 0.00, bumped noise 0.00; corpus mean 2.15 dB, so at most 72% is removable. Of the reachable part Unfurl removes **47.0%** at 100% (`target.mean.reachable100`), 56.0% with Long-term, **80.4%** with Long-term and Full reach. What held Long-term back was the limits applying again after the power-keeping offset: when the loud bands are cut the offset lifts everything and the boosts hit the ceiling (vocal mids got -3 dB of a -16 dB need). Bass now ends 0.35 dB above its floor; the largest remaining shortfall is vocal (5.61 against 3.34) | Not published. smart:EQ 4 and Ozone 12 Stabilizer match long-term references and profiles ([smart:EQ 4 manual](https://sonible.com/wp-content/uploads/2024/02/manual-smEQ4_ES.pdf), [Stabilizer](https://www.izotope.com/en/products/ozone/features/stabilizer)) | ≥ 60% at Amount 100%, and Amount 100% never further than 50% | **Small** with Long-term and Full reach (57.8%; both off by default, so the default is still 33.8%) |
| 2 | Cross-band pumping: gain swing above 1 kHz caused by a kick under steady noise (`pump.*`) | With **Steady** on: Fast 0.62 dB p-p; Medium 0.33; Medium with Squash 6 dB 0.33 (`pump.*.steady`). Steady off (the default, as earlier betas): Fast 7.22; Medium 2.44; Squash 6 dB 2.44. With Long-term on: Fast 6.06, Medium 2.59; with Steady and Long-term: Medium 0.75 (`pump.*.longterm`): most of that is the trim settling over its first 10 s or so (the swing within each second is about 0.25 dB). With Long-term and Full reach: Medium 2.59, **Fast 7.40** (the swing within each second about 6.9 against 5.8 without Full reach: the standard limits had been clipping the kick's swing along with the balance), with Steady as well Medium 0.75 (`pump.*.longterm.fullreach`) | Not published | ≤ 1 dB at Fast, ≤ 0.5 dB at Medium | Met with Steady on; open while it is off by default |
| 3 | Gain movement on drums, mean per-band SD (`movement.drums.*`) | With Steady on: Fast 1.80 dB; Medium 0.83 dB (`movement.drums.*.steady`). Off: Fast 2.95; Medium 2.10. With Long-term on: Fast 3.08; Medium 2.22 (`movement.drums.*.longterm`); with Full reach as well: Fast 3.09, Medium 2.22 (Full reach acts only on the slow trim; given to the short-term gains too it took Medium to 3.49, so it isn't) | Not published | Medium ≤ 1.5 dB without losing row 1 | Met with Steady on, at a cost to row 1 of 1.6 points; Long-term adds a little movement (0.1 dB) |
| 4 | Pre-ringing, Normal and High (`prering.*`) | Linear (the default, as earlier betas): -34.1 dB of the response before the click (Normal), -34.0 (High). With **Phase Minimum** (`prering.energy.*.minphase`): **-57.2** (Normal), **-53.4** (High), and nothing above -40 dB before the click (was 0.1 ms). With the click 20 dB down (`prering.filter.*`), which isolates the filter: linear -34.1/-34.1, minimum **-69.2/-65.0**. What still arrives early with Minimum is the frame's gains reacting to the click across the whole frame (look-ahead, the same in both phases), not filter ringing: tapering the filter's impulse response in time left it unchanged. Low latency none | Bloom's Normal and High are mixed-phase and its cuts always minimum-phase ([manual](https://oeksound.com/manuals/bloom)); Pro-Q 4 and Soothe 3 offer minimum or natural phase beside linear ([Pro-Q 4](https://www.fabfilter.com/help/pro-q/using/processingmode), [Soothe 3](https://oeksound.com/manuals/soothe3)) | A phase option for Normal and High with pre-ringing ≤ -60 dB | **Small**: the option exists and its filter alone is under -60 dB; the full click figure is -57/-53 because of the gains' look-ahead |
| 5 | Phase shift correcting a +6 dB bump (`phase.max.*`) | Normal 1.6°, High 1.9° (linear phase); Low latency 12.7°; Phase Minimum 12.0° (Normal), 13.0° (High), the price of no pre-ringing | Linear-phase modes in Pro-Q 4, Soothe 3, smart:EQ 4 (figures not published) | Hold | Held |
| 6 | THD+N on a 1 kHz sine, Colour off (`thdn.*`) | Low latency -127.5 dB; Normal -83.9; High -89.8 (the residue in Normal and High is sidebands at the STFT hop rate, ±93.75 Hz, about -85 dB). Phase Minimum: Normal -80.5, High -87.8 (the gains' frame-to-frame changes now move phase as well as level) | Not published | ≤ -100 dB in every mode | Small |
| 7 | Aliasing with Colour at 100%, 7 kHz sine at -6 dBFS (`alias.colour100.*`) | -93.9 dB in every mode | Not published (Kelvin advertises linear-phase oversampling in four quality modes: [Kelvin](https://toneprojects.com/kelvin-tone-shaper.html)) | ≤ -90 dB | Held |
| 8 | Loudness independence: EQ curve change across 0/-18/-36 dB input (`level.*`) | 0.00 dB (default, Squash 6 dB, Steady on, Long-term on, Long-term and Full reach on) | Not published | ≤ 0.1 dB | Held |
| 9 | Null at Amount 0 (`null.amount0.*`) | Low latency -345.8 dB; Normal -138.7; High -139.2 (the same with Long-term on, and with Long-term and Full reach) | Not published | ≤ -120 dB | Held |
| 10 | Latency accuracy, reported against measured (`latency.error.*`) | 0 samples in every mode at 44.1/48/96 kHz | Not published | 0 | Held |
| 11 | Lowest latency (`latency.ms48.lowlat`) | 0 samples (Low latency) | Soothe 3 low latency 0 samples at 44.1/48 kHz ([manual](https://oeksound.com/manuals/soothe3)); Bloom low latency 64 samples, 1.33 ms ([manual](https://oeksound.com/manuals/bloom)); Pro-Q 4 zero latency 0 | 0 | Held |
| 12 | Latency of the high-resolution modes at 48 kHz (`latency.ms48.*`) | Normal 42.7 ms (2048); High 85.3 ms (4096) | Soothe 3 regular 2304 samples (48 ms at 48 kHz), linear phase 3456 (72 ms); smart:EQ 4 linear phase about 70 ms; Pro-Q 4 linear phase Low 3072 samples at 44.1 kHz (70 ms) | Hold | Held |
| 13 | CPU, stereo, Squash and Colour on (`cpu.*`) | Low latency 6.0%, Normal 4.4%, High 4.5% of one core (this run's container; earlier runs read 4.9/3.9/3.5, so compare within a run). Phase Minimum: Normal 5.1%, High 5.3% (two more FFTs per frame for the cepstrum). Long-term on: no difference beyond run-to-run noise (about ±0.5 points here) | Not published as figures (Pro-Q 4 "very low"; Soothe 2's eco resolution "roughly halves CPU") | Low latency ≤ Normal | Small |
| 14 | Perceptual score | Not measured (see `tools/measure/README.md`: ViSQOL is the only permissive metric found, and it scores against a reference, which a tone shaper doesn't have) | Not published | A meaningful metric, or a documented reason none applies | Open |
| 15 | Real recordings in the corpus | Synthetic only | n/a | Add CC0 vocal, drums, bass and mix stems, licences in `NOTICE.md` | Open |
| 16 | A target profile steers its source towards its own curve (`target.vocal.profile.*`, `target.bass.profile.*`) | Vocal against the Vocal curve: unprocessed 8.99 dB; Amount 100% through Universal 8.30, through **Vocal 7.30** (50%: 8.18 → 7.54); floor 3.62. Bass against the Bass curve: unprocessed 12.84; through Universal 10.03, through Bass 10.13 (no better: the synthetic bass is darker above 2 kHz than either curve and the engine won't lift near-empty bands); with Long-term and Full reach, through Bass **8.22** (vocal through Vocal 6.03); floor 5.04. Drums through each profile: 1 to 3 dB closer to that profile than through Universal | smart:EQ 4 profiles and Ozone Stabilizer targets steer towards their profiles (no figures published) | Each profile at least 1 dB closer to its curve than Universal, on its own source | Vocal met; bass open |

## Features

| # | Feature | Unfurl | Best competitor (source) | Target |
|---|---|---|---|---|
| F1 | Target profiles per source (vocal, drums, bass, mix) | **Target: Universal, Vocal, Bass** (new option; Universal, the default, is the one curve earlier betas had), each bent by the four handles; nine factory presets. Curves from published data, not from any product: Vocal from the ANSI S3.5-1997 speech spectrum, Bass from the instrument's range (`source/engine/targets/`) | smart:EQ 4: universal plus instrument, vocal, dialogue and genre profiles ([manual](https://sonible.com/wp-content/uploads/2024/02/manual-smEQ4_ES.pdf)); Ozone 12 Stabilizer: 25 genre targets ([Stabilizer](https://www.izotope.com/en/products/ozone/features/stabilizer)) | Drums and genre (mix) profiles; tune Vocal and Bass by listening (Simon) |
| F2 | Learn a target from a reference track | No | smart:EQ 4 (about 6 s of reference), Ozone Track Referencing, Pro-Q 4 EQ Match | New option |
| F3 | External sidechain for the analysis | No (stereo in, stereo out) | Bloom ([manual](https://oeksound.com/manuals/bloom)), Soothe 3, TDR Nova, Pro-Q 4 | Add |
| F12 | Use the whole correction range over a song | **Full reach** (new option, with Long-term; off by default) | smart:EQ 4 and Ozone Stabilizer correct towards a long-term target (range behaviour not published) | Held |
| F4 | Phase choice for the high-resolution modes | **Phase: Linear, Minimum** for Normal and High (new option; Linear, the default, is how earlier betas played); Low latency is minimum phase. Minimum is the homomorphic (cepstral) minimum-phase version of each frame's gain curve: the same magnitude, same latency | Pro-Q 4 zero latency / natural / linear; Soothe 3 minimum or linear; Bloom mixed phase in Normal and High | Held; a mixed (natural) phase is a candidate |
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

Row 1 is now close with Long-term and Full reach (57.8% against 60%), but both are off by
default, so a new instance still removes 33.8%. What is left with both on: vocal ends 5.61 dB
against a floor of 3.34 and drums 1.38 against 0.31. On the vocal the near-empty low bands
(20–150 Hz, 23–40 dB short) are lifted only partly and the cross-band smoothing blurs the
narrow 200–700 Hz dips; on the mix most of the 0.95 dB is that smoothing (band 9, 663 Hz).
Next: the median that sets the level offset (`GainComputer`) jumps when a tiny change swaps
which band is the median, so a small click moves every gain a little (the look-ahead residue
in row 4); then F3 (sidechain) and F2 (learn from a reference). Fast with Long-term and Full
reach pumps more than Fast alone (7.40 against 7.22 dB p-p); Steady cures it.

Simon's calls: whether Steady, Long-term, Full reach and Phase Minimum should be the defaults
in new instances (the beta rule keeps existing sessions on the old behaviour either way;
Full reach only matters with Long-term, so the two could become one switch for new
instances), and how the Vocal and Bass curves sound: they are first drafts from published
data, never listened to.

## History

| Date | Change | Figures |
|---|---|---|
| 2026-12-04 | Scorecard and `tools/measure` harness added | Baseline |
| 2026-12-04 | **Steady** (`steadyLevel`, off by default): the power-keeping offset follows the signal over 1.5 s instead of every frame, so a loud moment in one region no longer lifts every other band | With Steady on: pumping Fast 7.22 → 0.62 dB p-p, Medium 2.44 → 0.33; drums movement Medium 2.10 → 0.83 dB, Fast 2.95 → 1.80; reach at 100% 28.9 → 27.3%, at 50% 27.9 → 27.4%; loudness independence, null and latency unchanged. Every figure with Steady off is identical to before |
| 2026-12-04 | Target scoring fixed: bands more than 30 dB short are now chosen once per source from the unprocessed signal, not per render (processing that moved a band across the line changed which bands counted) | Same audio, rescored: reach at 100% 28.9 → 33.8%, at 50% 27.9 → 32.0%; Steady 27.3 → 32.2% (100%), 27.4 → 31.6% (50%) |
| 2026-12-04 | **Long-term** (`longTermMatch`, off by default): a slow trim, from power averages over 6 s, so the balance over seconds lands where Amount aims; the short-term gains cut a band hardest exactly when it is loudest, so over a song they missed it | With Long-term on: reach at 100% 33.8 → 40.3%, at 50% 32.0 → 33.6%; drums 4.38 → 3.02 dB, mix 2.04 → 0.96 dB at 100%; pumping Fast 7.22 → 6.06, Medium 2.44 → 2.59 dB p-p; drums movement Medium 2.10 → 2.22 dB; loudness independence, null, latency and CPU unchanged. Every figure with it off is identical to before |
| 2026-12-04 | **Target** (`targetProfile`: Universal, Vocal, Bass; Universal by default) and the **reachable floor** in `tools/measure` | Every earlier figure unchanged (Universal is the old curve; golden renders identical; CPU within run-to-run noise). New: vocal against the Vocal curve at Amount 100% 8.30 dB through Universal → 7.30 through Vocal; bass no change (10.03 → 10.13). Floors: corpus mean 2.15 dB; Unfurl removes 47.0% of the reachable error at 100% (56.0% with Long-term) |
| 2026-12-05 | **Phase** (`phase`: Linear, Minimum; Linear by default) for Normal and High: each frame's gain curve made minimum phase by the real cepstrum, same magnitude and latency. `prering.filter.*` added (click 20 dB down) | Every earlier figure identical (golden renders identical; CPU within run-to-run noise). With Minimum: pre-ringing Normal -34.1 → -57.2 dB, High -34.0 → -53.4 (filter alone -69.2, -65.0); band levels within 0.25 dB of Linear; phase shift 12–13°; THD+N Normal -83.9 → -80.5, High -89.8 → -87.8; null -138.7/-139.2 dB and latency error 0 as Linear; CPU +0.7 points |
| 2026-12-05 | **Full reach** (`fullReach`, off by default; refines Long-term match and does nothing without it): the long-term aim applies the boost and cut limits to the curve's shape, slid to where they clip least, and its trim may go to ±21 dB, so the power-keeping offset no longer takes the boosts' range away | Every earlier figure identical (golden renders identical; CPU within run-to-run noise). With Long-term and Full reach: reach at 100% 40.3 → **57.8%**, at 50% 33.6 → 40.7%; of the reachable error 56.0 → **80.4%**; drums 3.02 → 1.38, bass 11.90 → 7.44, vocal 6.18 → 5.61, mix 0.96 → 0.95 dB; loudness 0.00 dB, null, latency and movement (Medium 2.22) unchanged; pumping Medium 2.59 unchanged, Fast 6.06 → 7.40 dB p-p (Steady takes it to 0.75 at Medium as before) |
