# The mixer

`AudioMixer` (`engine/src/audio/mix/`) turns sounds into one stereo stream at 48 kHz. It is
private to the engine: `AudioService` is what the rest of the engine talks to. It does not use
the mixer yet; the audio plan's next stage puts it on the device.

It knows nothing of devices, files, buses, entities or distance. Whoever drives it decides
which voice plays what, and works out one gain, pan, pitch and cutoff for each. That is why
what it does to a sound can be tested on the samples, with no sound device.

## What each piece does

| Piece | Job |
| --- | --- |
| `ClipReader` | Reads a clip at any speed. Clips of any sample rate play at their own pitch. A loop's end runs into its start with no seam. |
| `LinearRamp` | Slides a level to its new value, so no change clicks. |
| `LowPassFilter` | Dulls a sound: muffled by a wall, or by water. |
| `PeakLimiter` | Keeps the sum of everything under full scale. |
| `AudioMixer` | Holds the voices, mixes them, and says when each has ended. |

## Rules for whoever drives it

- The clip stays alive until `IsSounding` is false. `Stop` does not end a voice at once: it
  fades over 5 ms first.
- `Start` refuses a voice that is still sounding, a clip with more than two channels, and an
  empty one.
- Gain, pan and cutoff glide over 10 ms. Pitch changes at once, because a jump in speed is not
  a click. Pitch is held between 0 and 8, and gain between 0 and 16.
- A new sound starts at full level. Fading it in would soften the front of every shot.
- A sound at pitch 0 never moves on, so it never ends. A setting that is not a number falls back
  to a harmless one.
- `Render` takes no lock and allocates nothing. How the stream is cut into blocks does not
  change it.

## The limiter

When the mix would pass 0.98 of full scale, the limiter turns all of it down before the peak
arrives, and lets it back over about 80 ms. Seeing the peak coming costs 63 frames, 1.3 ms, of
delay on everything. A mix with no peak in the last moment passes through unchanged.

It works in three steps, on the last 64 frames:

1. Find a safe gain: low enough for the newest frame, or still climbing back from an earlier one.
2. Take the lowest safe gain in the window. A peak now holds the gain down for 64 frames.
3. Average the last 64 of those. The average slides instead of dropping.

A peak comes out 63 frames after it went in. By then all 64 values in the average come from
step 2 with that peak in view, so none is too high for it.

It is a guard and not a loudness tool. A game that leans on it all the time will hear quiet
sounds dip under loud ones.

## Cost

Work grows with the voices sounding, and a stereo clip costs nearly twice a mono one. Measured on
the owner's desktop, one thread, `-O2`, with other builds running, for a block of 512 frames
(10.7 ms of sound). Every clip looped, was made at 44.1 kHz and played at pitch 1.1, so each
sample was worked out from its neighbours:

| Voices | Mono, median | Stereo, median | Stereo, 99th percentile |
| --- | --- | --- | --- |
| 0 | 0.06 ms | 0.06 ms | 0.15 ms |
| 16, filtered | 0.19 ms | 0.28 ms | 0.46 ms |
| 64 | 0.44 ms | 0.80 ms | 1.18 ms |
| 64, filtered | 0.56 ms | 0.95 ms | 1.50 ms |
