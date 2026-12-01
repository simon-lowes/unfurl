# Unfurl user guide (friends beta)

Thank you for testing Unfurl. It listens to your audio, compares its tonal balance with a target you shape, and gently pushes it there with dynamic EQ, frequency-dependent compression (Squash) and warm saturation (Colour). One knob, Amount, does most of the work; the rest shape how.

This beta is the full product with no licence check. Please try to break it, and tell us when you do (see [Reporting problems](#reporting-problems)).

## Installing

Unfurl comes as VST3, Audio Unit (macOS only), CLAP and a standalone app. There is no AAX (Pro Tools) version in this beta.

You need macOS 11 or later (Apple Silicon or Intel), or 64-bit Windows 10 or 11.

### macOS

1. Open the disk image (.dmg), then the .pkg installer inside it. The installer is unsigned, so macOS won't open it with a double-click at first:
   - On macOS 15 (Sequoia) or later, double-click it once and click **Done** when macOS refuses. Then go to System Settings > Privacy & Security, scroll down to the message about Unfurl, click **Open Anyway** and confirm with your password.
   - On macOS 11 to 14, right-click it and choose **Open**, then **Open** again.
2. Choose **Customise** if you want to leave out any of the Audio Unit, VST3, CLAP or the app.

The plug-ins go in `/Library/Audio/Plug-Ins` (Components, VST3 and CLAP), the app in `/Applications`, and this guide in `/Library/Application Support/Unfurl`.

### Windows

1. Run the installer (`Unfurl-…-Windows-Setup.exe`). It is unsigned, so Windows SmartScreen may warn you: choose **More info**, then **Run anyway**.
2. Choose which formats to install, or leave everything ticked.

The VST3 goes in `C:\Program Files\Common Files\VST3`, the CLAP in `C:\Program Files\Common Files\CLAP`, and the app, this guide and the licences in `C:\Program Files\Unfurl`. Uninstall from Settings > Apps.

After installing, rescan plug-ins in your host if Unfurl doesn't appear.

## Quick start

1. Put Unfurl on a track or bus.
2. Play something. The display fills in: grey is your audio's balance, copper is the target.
3. Turn up **Amount** until it sounds right. The green line shows the gain Unfurl is applying.
4. Drag the four dots on the copper line to bend the target (more weight, less body, more presence, more air...).
5. Add **Squash** if some notes or hits jump out, and **Colour** for warmth.

Use **Auto gain** while you compare with the plug-in bypassed, so you hear the change in tone rather than in level, and **Delta** to hear only what Unfurl is changing.

## The display

| Line | What it shows |
|---|---|
| Grey (filled) | The balance of your audio, measured over the last moments (as fast as **Speed** says). |
| Copper | The target balance Unfurl pushes towards. |
| Green | The gain Unfurl applies at each frequency, read on the scale at the right (±12 dB). |
| Rose | The part of that gain that comes from Squash. |

Balances are drawn as shapes, tilted so that pink noise would look flat: only the shape matters, never the level. Shaded areas at the edges are outside **Focus**, where Unfurl does nothing.

The four dots on the target are its handles: **Weight** (low end), **Body** (low mids), **Presence** (upper mids) and **Air** (top). Drag one up or down (±6 dB on the target); its value shows while you drag. Double-click a dot to put it back to 0.

## Controls

| Control | What it does | Range | Default |
|---|---|---|---|
| Amount | How far towards the target your audio is pushed. At 0 Unfurl changes nothing. | 0–100 % | 50 % |
| Weight, Body, Presence, Air | Bend the target in the lows, low mids, upper mids and top. These move the target, not a fixed EQ: Unfurl still only does what your audio needs. | ±6 dB | 0 dB |
| Squash | How much a band may be turned down when it jumps above its own recent level: frequency-dependent compression that catches harsh notes, boomy hits or sharp transients in their own range. Off at 0. | 0–12 dB | Off |
| Character | Squash's response, from gentle (a soft ratio, only big jumps) to firm (a strong ratio, smaller jumps too). | Gentle–Firm | 50 % |
| Colour | Warm saturation, strongest in the lows, light in the mids and barely there in the top, so it thickens without fizz. Level-matched, so turning it up doesn't just make it louder. Off at 0. | Off–100 % | Off |
| Speed | How quickly Unfurl follows changes in your audio's balance. Fast follows each phrase; Slow treats a whole section as one balance. | Fast, Medium, Slow | Medium |
| Fine | Fine control of Speed: towards + is faster, towards − slower. | ±100 % | 0 % |
| Focus low, Focus high | The range Unfurl works in. Below Focus low and above Focus high it leaves your audio alone. | 20 Hz–2 kHz, 500 Hz–20 kHz | 20 Hz, 20 kHz |
| Mix | Blend of the processed and the original signal. | 0–100 % | 100 % |
| Output | Output level. | ±24 dB | 0 dB |
| Quality | Low latency: no delay at all, filters do the work (for tracking and live use). Normal: spectral processing, a little latency (about 43 ms at 48 kHz). High: finer resolution, twice the latency. Your host compensates the latency automatically. | Low latency, Normal, High | Normal |
| Stereo | Linked: one set of gains for both channels, so the stereo image stays put. Left/Right: each channel shaped on its own. Mid/Side: mid and side each shaped on their own. Mid only or Side only: one is shaped and the other passes through untouched. | | Linked |
| Auto gain | Matches the processed loudness to the input's, so A/B comparisons are about tone. | On, off | Off |
| Delta | Plays only what Unfurl changes (the output minus the original). Add the original back and you get the output exactly. | On, off | Off |

Every control can be automated, and everything (including the A/B slots and the window size) is saved with your session.

## Presets, A/B and undo

The menu at the top left holds the factory presets, starting points for common jobs, and your own presets. **<** and **>** step through the factory presets; **Save** saves the current settings as a preset of your own (they live in `Documents/Unfurl/Presets`).

**A** and **B** are two complete sets of settings: set one up, click **B**, change things, and flip between them to compare. **A > B** (or **B > A**) copies the one you're on to the other.

**Undo** and **Redo** step through your changes, as do Cmd-Z and Cmd-Shift-Z (Ctrl-Z and Ctrl-Y on Windows).

Drag the bottom-right corner to resize the window.

## Tips

- On a mix bus, start with Amount around 30–40 %, Speed Slow and Stereo Linked.
- On a vocal, try a little Presence and Squash with Character around the middle to calm harsh syllables.
- On drums, Squash at a firmer Character tames ringing hits in their own range without pumping the rest.
- If Unfurl pulls the low end of a bass-heavy part more than you want, bring Focus low up, or add Weight.
- Use Low latency while recording, and switch to Normal or High for mixing.

## Reporting problems

Please tell whoever sent you this beta about anything that sounds, looks or behaves wrong. It helps a great deal to include:

- your host and its version, and your macOS or Windows version;
- which format (AU, VST3, CLAP or the app) and which Quality setting;
- what you did, what you expected and what happened instead;
- if you can, the preset or a saved session that shows it, or a short audio example.
