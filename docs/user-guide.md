# Unfurl user guide (friends beta)

Thank you for testing Unfurl. It listens to your audio, compares its tonal balance with a target you shape, and gently pushes it there with dynamic EQ, frequency-dependent compression (Squash) and warm saturation (Colour). One knob, Amount, does most of the work; the rest shape how.

This beta is the full product with no licence check. It is a private beta: please don't pass the installer on, and keep backups of your sessions (it comes with no warranty). Please try to break it, and tell us when you do (see [What to try](#what-to-try) and [Reporting problems](#reporting-problems)).

## Installing

Unfurl comes as VST3, Audio Unit (macOS only), CLAP and a standalone app. There is no AAX (Pro Tools) version in this beta.

You need macOS 11 or later (Apple Silicon or Intel), or 64-bit Windows 10 or 11. A Linux build (VST3, CLAP and the app, as a .tar.gz) is available on request; it needs glibc 2.36 or newer (Debian 12, Ubuntu 23.04 or later) and comes with its own install notes.

### macOS

1. Open the disk image (.dmg), then the .pkg installer inside it. The installer is unsigned, so macOS won't open it with a double-click at first:
   - On macOS 15 (Sequoia) or later, double-click it once and click **Done** when macOS refuses. Then go to System Settings > Privacy & Security, scroll down to the message about Unfurl, click **Open Anyway** and confirm with your password.
   - On macOS 11 to 14, right-click it and choose **Open**, then **Open** again.
2. Choose **Customise** (**Customize** on a US-English Mac) if you want to leave out any of the Audio Unit, VST3, CLAP or the app. The user guide and licences are always installed.

The plug-ins go in `/Library/Audio/Plug-Ins` (Components, VST3 and CLAP), the app in `/Applications`, and this guide in `/Library/Application Support/Unfurl`.

To install a newer beta, run its installer over this one. In Logic Pro, then open Settings > Plug-in Manager, select Unfurl and choose **Reset & Rescan Selection**, so Logic checks the new build rather than remembering the old one.

To uninstall, delete `Unfurl.component` from `/Library/Audio/Plug-Ins/Components`, `Unfurl.vst3` from `/Library/Audio/Plug-Ins/VST3`, `Unfurl.clap` from `/Library/Audio/Plug-Ins/CLAP`, `Unfurl.app` from `/Applications` and the folder `/Library/Application Support/Unfurl`.

### Windows

1. Run the installer (`Unfurl-…-Windows-Setup.exe`). It is unsigned, so Windows SmartScreen may warn you: choose **More info**, then **Run anyway**.
2. Choose which formats to install, or leave everything ticked.

The VST3 goes in `C:\Program Files\Common Files\VST3`, the CLAP in `C:\Program Files\Common Files\CLAP`, and the app, this guide and the licences in `C:\Program Files\Unfurl`. To install a newer beta, run its installer over this one. Uninstall from Settings > Apps.

The standalone app needs microphone access for its input: if it hears nothing, check Settings > Privacy & security > Microphone, and turn on **Let desktop apps access your microphone**.

After installing, rescan plug-ins in your host if Unfurl doesn't appear.

## Quick start

1. Put Unfurl on a track or bus.
2. Play something. The display fills in: grey is your audio's balance, copper is the target.
3. Turn up **Amount** until it sounds right. The green line shows the gain Unfurl is applying.
4. Drag the four dots on the copper line to bend the target (more weight, less body, more presence, more air...).
5. Add **Squash** if some notes or hits jump out, and **Colour** for warmth.

Use **Auto gain** while you compare with the plug-in bypassed, so you hear the change in tone rather than in level, and **Delta** to hear only what Unfurl is changing.

## The display

| Line (key name, colour) | What it shows |
|---|---|
| Input (grey, filled) | The balance of your audio, measured over the last moments (as fast as **Speed** says). |
| Target (copper) | The target balance Unfurl pushes towards. |
| Gain (green) | The gain Unfurl gives each frequency, between the bands too, read on the scale at the right. In the lows (below about 300 Hz), where the bands sit close together, a steep change from one band to the next is heard smoother than it is drawn (more so with **Clean**). The scales widen to show the whole curve and EQ: the gain's scale, labelled to ±12 dB, widens (labelled to ±20 or ±30 dB) as soon as the gain needs more room, and narrows again a step at a time once it hasn't for 3 seconds; a target that wouldn't fit the display with its dots anywhere (Bass, or a steep captured curve) is drawn smaller, so it looks flatter than the others, and your audio's balance is drawn to the same scale, so it looks flatter too. |
| Squash (rose) | The part of that gain that comes from Squash. |

Balances are drawn as shapes, tilted so that pink noise would look flat: only the shape matters, never the level. Shaded areas at the edges are outside **Focus**, where Unfurl does nothing.

The four dots on the target are its handles: **Weight** (low end), **Body** (low mids), **Presence** (upper mids) and **Air** (top). Drag one up or down (±6 dB on the target); its value shows while you drag. Double-click a dot to put it back to 0.

**Target**, above the display on the right, picks the curve the handles bend. **Universal** suits any source and full mixes, and is the one curve earlier betas had. **Vocal** steps aside below the lowest sung notes (so rumble and plosives aren't lifted) and sits darker above 1 kHz, as voices do. **Bass** follows Universal through the bass's own range and rolls away above it, so string and amp noise up top isn't lifted towards a full-range balance. **Drums** steps aside below the kick (so stand and floor rumble aren't lifted), asks for a touch less around 500 Hz, between the drums' own notes and the wires' and cymbals' sizzle, and sits brighter at the top than Universal, as a kit does. **Full mix** is the average balance of thousands of released popular-music tracks, from a published study: darker at the top and leaner below about 90 Hz than Universal, for full mixes and masters. Choosing Drums or Full mix in the Target menu turns the other off; in your host they are separate switches (*Drums target*, *Full mix target*), and if both are on, Drums wins. **Captured** (below) wins over both. Sessions from earlier betas open on Universal, with Drums and Full mix off, and play exactly as before.

**Capture** learns a target from a reference: click it, play a track (or a part) whose balance you'd like, then click it again (it shows how many seconds it has heard; it needs at least one, and 10–30 seconds of the loudest part works best). You hear the reference unchanged while it listens. When you stop, its long-term balance becomes the **Captured** target and the **Captured** switch beside it turns on; then play the audio you want to move towards that balance. The handles bend the captured curve as they bend the others, and Amount sets how far towards it you go (Long-term and Full reach take it furthest). Turn **Captured** off to go back to the Target choice; the curve stays, and is saved with the session. Each instance keeps one captured curve: presets and A/B change the switch, not the curve. To capture from another track, route it to Unfurl's sidechain and turn on **Sidechain** while you capture (see below), then turn Sidechain off again. To capture from a **file** instead, click **File** (between Captured and Capture) and choose a reference track on disk, or drop the file anywhere on Unfurl's window: Unfurl reads the whole file in the background (the button shows ... while it reads) and its balance becomes the Captured target exactly as if you had played it all through Capture, at the file's own sample rate. WAV, AIFF, FLAC, Ogg and MP3 files work everywhere, and AAC on macOS and Windows. To aim at the balance of several songs rather than one, choose several files at once, or drop several files or a folder of them: each is read as above and their balances are averaged into one Captured target, every song counting the same however loud or long it is (a folder's audio files are read, not its subfolders). A file with less than a second of sound, or one Unfurl can't read, changes nothing and says why; among several, one such file stops the lot and is named. Nothing you hear changes while it reads.

## Controls

| Control | What it does | Range | Default |
|---|---|---|---|
| Amount | How far towards the target your audio is pushed. At 0 Unfurl changes nothing. | 0–100 % | 50 % |
| Weight, Body, Presence, Air | Bend the target in the lows, low mids, upper mids and top. These move the target, not a fixed EQ: Unfurl still only does what your audio needs. | ±6 dB | 0 dB |
| Squash | How much a band may be turned down when it jumps above its own recent level: frequency-dependent compression that catches harsh notes, boomy hits or sharp transients in their own range. Off at 0. | 0–12 dB | Off |
| Character | Squash's response, from gentle (a soft ratio, only big jumps) to firm (a strong ratio, smaller jumps too). Called *Squash character* in your host. | Gentle (0 %)–Firm (100 %) | 50 % |
| Colour | Warm saturation, strongest in the lows, light in the mids and barely there in the top, so it thickens without fizz. Level-matched, so turning it up doesn't just make it louder. Off at 0. | Off–100 % | Off |
| Speed | How quickly Unfurl follows changes in your audio's balance. Fast follows each note or hit; Medium each phrase; Slow averages over a few seconds. | Fast, Medium, Slow | Medium |
| Fine | Fine control of Speed: towards + is faster, towards − slower. Called *Speed fine* in your host. | ±100 % | 0 % |
| Focus low, Focus high | The range Unfurl works in. Below Focus low and above Focus high it leaves your audio alone. Focus high always stays at least half an octave above Focus low. | 20 Hz–2 kHz, 500 Hz–20 kHz | 20 Hz, 20 kHz |
| Mix | Blend of the processed and the original signal. | 0–100 % | 100 % |
| Output | Output level. | ±24 dB | 0 dB |
| Quality | Low latency: no delay at all, filters do the work (for tracking and live use). Normal: spectral processing, a little latency (about 43 ms at 48 kHz). High: finer resolution, twice the latency. Your host compensates the latency automatically. Changing Quality while playing leaves a short gap while the new setting fills (longer by the latency with Look-ahead off, so the music comes back with its EQ in place), and some hosts only take the new latency after you stop and start playback. Quality can't be automated. | Low latency, Normal, High | Normal |
| Phase | How Normal and High apply their EQ. Linear: no phase shift at all, but a correction rings faintly for a moment just before a sharp hit as well as after it. Minimum: the same EQ curve with no ringing before a hit, and a small phase shift instead (like an analogue or ordinary digital EQ). Same latency either way. Low latency always works like Minimum, whatever this says. It sits above the display, left of Target. Linear plays exactly as earlier betas did. | Linear, Minimum | Linear |
| Clean | How cleanly Normal and High apply their EQ. The standard way leaves faint extra tones beside a steady note, about 85 dB below it (at 94 Hz either side in Normal, 47 Hz in High): far below most noise floors, but there. With Clean on they are gone (a steady tone's distortion plus noise measures about -133 dB, against -84 in Normal and -90 in High) and Phase Minimum rings a little less before a hit, for about twice the processing in those modes (still a small share of Unfurl's total) and an EQ curve that is a touch smoother in the deepest lows. Same latency. Changing it while playing leaves a short gap, as changing Quality does. Low latency ignores it. It sits left of Phase. On in new instances; off plays exactly as earlier betas did, and sessions saved before it was the default keep it off. | On, off | On |
| Look-ahead | When Normal and High move their EQ. On: the EQ for each moment is worked out from audio that runs up to the latency past it (about 43 ms in Normal and 85 ms in High at 48 kHz), so it can start to move a little before the sound it reacts to. Off: the EQ only ever reacts to sound that has already arrived, so with Phase Minimum and Clean what comes before a hit is more than 110 dB down (Minimum without Clean leaves the filter's own faint tail, at least 59 dB down); in return it follows a change that much later (at Fast, half of a sudden change in balance is heard after about 0.11 s in Normal and 0.14 s in High, against 0.06 s with it on), and Amount takes your audio a little less far towards the target. Same latency either way, and it can be changed while playing. Low latency ignores it. It sits left of Clean. On plays exactly as earlier betas did. | On, off | On |
| Stereo | Linked: one set of gains for both channels, so the stereo image stays put. Left/Right: each channel shaped on its own. Mid/Side: mid and side each shaped on their own. Mid only or Side only: one is shaped and the other passes through untouched. Changing it while playing leaves a short gap, as changing Quality does. | | Linked |
| Link | Beside Stereo. In Left/Right and Mid/Side, how far the two channels share their EQ. At 0 % each gets its own, as before. At 100 % both get the same EQ (the average of what each would get), so a part panned to one side can't make the image lean, and in Mid/Side the width stays the same at every frequency. In between, each channel moves that far towards the shared EQ. Try a low setting on mixes with hard-panned parts, higher on a full stereo mix. Linked, Mid only and Side only ignore it (it is greyed out). Called *Stereo link* in your host. 0 % plays exactly as earlier betas did. | 0–100 % | 0 % |
| Auto gain | Matches the processed loudness to the input's, so A/B comparisons are about tone. | On, off | Off |
| Delta | Plays only what Unfurl changes (the output minus the original). Add the original back and you get the output exactly. | On, off | Off |
| Steady | Unfurl keeps your overall level where it was while it rebalances. With Steady off it does that moment by moment, so a loud kick or bass note that it turns down also nudges every other band up for that moment. With Steady on it keeps the level over a second or two instead, so the top end stays put under a kick. Called *Steady level* in your host. On in new instances; off plays exactly as earlier betas did, and sessions saved before it was the default keep it off. | On, off | On |
| Full reach | Works with Long-term (it does nothing while Long-term is off). Unfurl lifts a band at most 9 dB and cuts one at most 12 dB against the others, and it keeps your overall level. Normally those limits are measured after the level is kept, so when Unfurl turns the loud bands down and lifts everything to make up for it, the quiet bands can't rise as far as they should. With Full reach on, Long-term may use the whole range however the level falls, so Amount 100 % gets much closer to the target. At Fast, a kick can move the top end a little more with it on; turn on Steady too if you hear that. It has no button of its own: the **Long-term** switch turns it on and off along with Long-term (your host lists it separately). On in new instances; off plays exactly as earlier betas did. | On, off (with Long-term) | On |
| Precise | Works with Long-term (it does nothing while Long-term is off). Called *Precise match* in your host. Unfurl blends each band's correction a little with its neighbours', so its moment-to-moment EQ never cuts a narrow notch. With Precise on, the slow, long-term part of the correction isn't blended: each band's balance over a song lands on its own part of the target, so a narrow dip or bump in the target (or in a captured reference) is followed more closely. The moment-to-moment gains stay as smooth as before. It has no button of its own: the **Long-term** switch turns it on and off along with Long-term (your host lists it separately). On in new instances; off plays exactly as earlier betas did. | On, off (with Long-term) | On |
| Fit | Works with Long-term (it does nothing while Long-term is off). Called *Band fit* in your host. Unfurl sets a gain for each of its bands and draws a smooth EQ curve between them. Where a band's sound sits close to a neighbouring band (a strong harmonic near the edge of a band, say), part of that band's correction lands on its neighbour's gain instead, so over a song the band ends short of where Long-term aimed it. With Fit on, Unfurl watches the long-term spectrum and works out every band's gain together so each band's long-term change lands as aimed, as nearly as the smooth curve allows; a band that can't be reached is left alone rather than pushed to its limit. The moment-to-moment gains stay as before. It has no button of its own: the **Long-term** switch turns it on and off along with Long-term (your host lists it separately). On in new instances; off plays exactly as earlier betas did. | On, off (with Long-term) | On |
| Captured | Aim at the balance you captured with Capture (above the display, on the right) instead of the Target choice. Turns on by itself when a capture finishes. Until you capture something it is the Universal curve. Off plays exactly as earlier betas did. | On, off | Off |
| Sidechain | Listen to the sidechain input instead of the track itself: another track's balance sets the EQ this one gets, and Capture learns from the sidechain. Route a track (or a bus) to Unfurl's sidechain in your DAW first; with nothing routed, Unfurl simply hears its own input. Unfurl hears the sidechain over exactly the same moments as the audio it shapes, so its EQ lines up as it does without one. In Mid/Side and the other stereo modes the sidechain is split the same way as the track; a mono sidechain feeds both channels. The display shows the sidechain's spectrum while it is on. Off plays exactly as earlier betas did. | On, off | Off |
| Long-term | Unfurl works out its gains from the last moments of your audio, and it turns a band down hardest exactly when that band is loudest, so over a whole song the balance can end up short of (or past) where Amount aims. With Long-term on it also keeps track of your audio's balance over several seconds and trims its gains slowly so that, taken as a whole, the result lands where Amount says. It takes a few seconds to settle after you start playback. Called *Long-term match* in your host. The switch also turns Full reach, Precise and Fit on and off with it, as one step. On in new instances; off plays exactly as earlier betas did, and sessions saved before it was the default keep it off. | On, off | On |

Double-click a knob to put it back to its default, or click its value and type a new one.

Every control but Quality can be automated, and everything (including the A/B slots, the preset's name and the window size) is saved with your session. Bypassing Unfurl in your host keeps it in time with everything else.

## Presets, A/B and undo

The menu at the top left holds the factory presets, starting points for common jobs, and your own presets. **<** and **>** step through the factory presets; **Save** saves the current settings as a preset of your own (they live in `Documents/Unfurl/Presets`; keep them in that folder to see them in the menu). To rename or delete one of your presets, rename or delete its file there.

A factory preset sets the sound: Amount, the target handles, Squash, Colour, Speed, Focus, Mix, Steady, Long-term (with Full reach, Precise and Fit), Target and the Captured switch (not the captured curve). It leaves how you're working as it is: Quality (and so the latency), Phase, Clean, Look-ahead, Stereo, Output, Auto gain and Delta. Your own presets restore everything.

**A** and **B** are two complete sets of settings: set one up, click **B**, change things, and flip between them to compare. **A > B** (or **B > A**) copies the one you're on to the other.

**Undo** and **Redo** step through the changes you make in Unfurl's window (each knob move, preset and A/B flip is one step); your host's automation is never part of it. Cmd-Z and Cmd-Shift-Z (Ctrl-Z and Ctrl-Y on Windows) do the same while Unfurl's window has keyboard focus, but many hosts keep those keys for their own undo, so the buttons are the sure way.

Drag the bottom-right corner to resize the window.

## Tips

- On a mix bus, start with Amount around 30–40 %, Speed Slow and Stereo Linked.
- On a vocal, try a little Presence and Squash with Character around the middle to calm harsh syllables.
- On drums, Squash at a firmer Character tames ringing hits in their own range without pumping the rest.
- If cymbals or the top of a mix seem to lift with each kick or bass note, especially at Speed Fast, check Steady is on.
- If Amount at 100 % seems to do no more than 50 % on drums or a full mix, check Long-term is on (a session from an earlier beta has it off).
- On a lone vocal, bass or drum part, try Target Vocal, Bass or Drums: Universal is shaped for full-range material.
- On a full mix or a master, try Target Full mix: it asks for less top and less sub-bass than Universal does, as released music measures on average.
- To match a mix to a reference you like, Capture the reference, then play your mix with Amount at 100 % and Long-term on, and bring Amount back until it's enough.
- To match a song on disk, drop the file on Unfurl (or click File), then play your mix as above. To match the balance of a handful of songs, drop them all (or their folder) at once. Nothing has to be imported into your session.
- To capture a reference that sits on another track, route that track to Unfurl's sidechain, turn on Sidechain, Capture while both play, then turn Sidechain off. Nothing has to be rerouted through Unfurl's input.
- If Unfurl pulls the low end of a bass-heavy part more than you want, bring Focus low up, or add Weight.
- Use Low latency while recording, and switch to Normal or High for mixing.
- On drums or plucked parts in Normal or High, try Phase Minimum with Look-ahead off if you want nothing ahead of each hit (with Clean on, as in new instances, what is left is more than 110 dB down); the EQ then follows changes later, by the latency.

## What to try

Anything you like, but these are the places a beta most often goes wrong:

- switching Quality and Stereo while playing, and bypassing Unfurl in your host;
- loading and stepping through presets, saving your own, and A/B;
- automating controls, then undoing and redoing your own changes;
- saving a session, closing the host, and opening it again (does it sound the same?);
- several instances at once, different sample rates and buffer sizes, and mono tracks.

## Known limitations

- The installers aren't signed yet, so macOS and Windows warn you the first time (see [Installing](#installing)).
- No AAX (Pro Tools) version yet.
- Your own presets can't be renamed or deleted inside Unfurl yet (do it in the presets folder).
- There's no uninstaller on macOS (see [macOS](#macos) for what to delete).

## Reporting problems

Please reply to the email this beta came with about anything that sounds, looks or behaves wrong. It helps a great deal to include:

- the build line from the bottom left of Unfurl's window (for example *Unfurl 0.1.0 beta, build 57 (abc1234)*), or the installer's file name, which has the build number;
- your host and its version, and your macOS or Windows version;
- which format (AU, VST3, CLAP or the app) and which Quality setting;
- what you did, what you expected and what happened instead;
- if you can, the preset or a saved session that shows it, or a short audio example.
