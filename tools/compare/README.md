# Comparison kit

Measures what processed files did to the dry file they came from, and says it in words,
so you can compare Unfurl with your own renders through another processor (a
trial of another plug-in, a reference chain) and know what to listen for.

**Clean-room rules (docs/PLAN.md).** Only Simon renders through another product, on a
licensed or trial copy, with material he owns or may use. The report is for listening
against: write what you hear in `docs/reference-listening.md` as observations ("ours
lifts the top more on vocals"). Never copy its numbers or curves into Unfurl's targets,
presets or code.

## Getting the tool

Every CI run on GitHub Actions has it as a download: `Unfurl-Compare-macOS.tar.gz`,
`Unfurl-Compare-Windows-x64.zip` and `Unfurl-Compare-Linux-x64.tar.gz` (the tool and this
README). Or build it with Unfurl: it ends up in `build/tools/compare/`.

It is a command-line program: run it from Terminal (macOS, Linux) or PowerShell
(Windows). It is unsigned, so on macOS clear the download flag first:

```bash
xattr -d com.apple.quarantine unfurl_compare
```

and on Windows choose More info > Run anyway if SmartScreen asks. In the examples below,
`unfurl_compare` stands for wherever you put it (for example `./unfurl_compare`, or
`.\unfurl_compare.exe` on Windows).

## Workflow

1. Export short dry clips (WAV or AIFF, any rate) of material you know: a vocal, drums,
   bass, a mix. 20 to 60 seconds each is plenty.
2. Render each clip through the other processor in your DAW, at the settings you want to
   compare, with latency compensation on. Export at the same rate as the dry clip.
3. Render the same clips through Unfurl with the tool, at settings you choose:

   ```bash
   unfurl_compare render vocal.wav vocal-unfurl.wav --preset "Vocal presence"
   ```

   or set any parameter by its ID, in its own units (choices by name):

   ```bash
   unfurl_compare render vocal.wav vocal-unfurl.wav --set amount=0.6 --set speed=Slow --set quality="Low latency"
   ```

   `--preset` also takes a `.unfurlpreset` file. Parameter IDs are in
   `source/plugin/Parameters.h` (amount, weight, body, presence, air, squash,
   squashCharacter, colour, speed, speedFine, quality, stereo, focusLow, focusHigh, mix,
   output, autoGain, delta). Renders are latency compensated, so they line up with the dry clip.
4. Compare:

   ```bash
   unfurl_compare compare vocal.wav vocal-other.wav vocal-unfurl.wav --labels "Other,Unfurl" --out vocal-report.md
   ```

   This writes `vocal-report.md` and `vocal-report.csv` (every band).

## What the report measures

| Measure | Meaning |
|---|---|
| Loudness | K-weighted RMS change from the dry file (an approximation of ITU-R BS.1770's weighting, not integrated LUFS). |
| Peak | Sample peak change. |
| Null depth | What remains after subtracting the dry file: lower means a subtler change. |
| Width | Side against mid energy, change from dry (n/a when the dry file is mono). |
| Lag | Any delay found between dry and processed; it is taken out before measuring. |
| Balance change | Per region (lows, low mids, mids, upper mids, top) and per band in the CSV: the change in level relative to the median band's change, so a plain level difference doesn't read as tone. |
| Movement | How much that change wanders from second to second (standard deviation): a measure of how actively each processor works, and of pumping. |

The Observations section turns differences of 0.5 dB or more into sentences, and flags a
loudness difference so you match levels before judging tone.

## Self-test

`unfurl_compare selftest` renders generated noise three ways and checks the results make
sense; CI runs it on every platform.
