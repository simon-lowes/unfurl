# Real recordings

Four short excerpts of real recordings, so the scorecard's figures are not only measured on
synthetic material (`target.real.*`, `level.real.*`, `movement.real.*`; see
`../README.md`). Used only by the measurement harness and its tests, never shipped.

## Source and licence

All four come from the song "No More Mr Nice Guy" (track 2 of the album *Extraordinary*,
music by Tom McKenzie) in **AlbumDB**:

> McKenzie, T., Moliner, E., and Wright, A. (2026). A multitrack dataset of a ten-song album
> with stereo and immersive 7.1.4 masters. In proc. AES 160th Convention, Copenhagen.
> Dataset: [doi:10.5281/zenodo.19683001](https://doi.org/10.5281/zenodo.19683001).

Licensed under [Creative Commons Attribution 4.0](https://creativecommons.org/licenses/by/4.0/)
(CC BY 4.0). Recorded in `NOTICE.md`.

## What was changed

Each file is 77.0 s to 89.0 s of the song (verse into chorus, where voice, bass and drums all
play), resampled from 44.1 to 48 kHz (polyphase, 160/147), mixed to mono, with 5 ms fades at
each end, peak-normalised to -3 dBFS and saved as 16-bit PCM WAV:

| File | From |
|---|---|
| `real_vocal.wav` | `stems_raw/.../vox_lead.wav`: the raw lead vocal, unprocessed |
| `real_drums.wav` | `stems_raw/.../drums_kick.wav`, `drums_snare.wav`, `drums_toms.wav` and `drums_overheads.wav` summed at their recorded levels: the raw kit, unprocessed |
| `real_bass.wav` | `stems_raw/.../bass.wav`: the raw bass, unprocessed |
| `real_mix.wav` | `masters_stereo/02 - No More Mr Nice Guy.wav`: the released stereo master |

The raw stems are what a tone shaper usually meets on a channel: no EQ, compression or
effects. The master is a finished mix, close to a balanced target already. Levels don't
matter to the figures (the engine compares shape, not level, and loudness independence is
measured separately).
