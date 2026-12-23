# The mixer

`AudioMixer` (`engine/src/audio/mix/`) turns sounds into one stereo stream at 48 kHz. It is
private to the engine: `AudioService` is what the rest of the engine talks to.

It knows nothing of devices, files, buses, entities or distance. Whoever drives it decides
which voice plays what, and works out one gain, pan, pitch and cutoff for each. That is why
what it does to a sound can be tested on the samples, with no sound device.

## What each piece does

| Piece | Job |
| --- | --- |
| `SoundClips` | The clips one sound is made of: a start, a body and an end, of which only the body has to be there. |
| `ClipReader` | Reads them at any speed as if they were one recording, with no seam where one ends and the next begins, or where a loop comes round. Clips of any sample rate play at their own pitch. |
| `SampleRing` | Carries samples from whoever decodes them to the device's thread. |
| `StreamReader` | Reads a `SampleRing` at any speed. When it runs dry it fades out, waits, and fades back in ([music.md](music.md)). |
| `LinearRamp` | Slides a level to its new value, so no change clicks. |
| `LowPassFilter` | Dulls a sound: muffled by a wall, or by water. |
| `RingingTail` | Turns what goes in into a wash that dies away, as a room does. |
| `EchoTap` | Gives it back once, later and quieter. |
| `RoomEffect` | The two together, with the level and low pass they are heard at. |
| `PeakLimiter` | Keeps the sum of everything under full scale. |
| `AudioMixer` | Holds the voices, mixes them, and says when each has ended. |
| `ThreadedMixer` | Lets the main thread and the device's thread share an `AudioMixer`. |
| `AudioDevice` (`engine/src/audio/`) | Opens the default output and asks `ThreadedMixer` for sound. |

## Rules for whoever drives it

- The clips stay alive until `IsSounding` is false. `Stop` does not end a voice at once: it
  fades over 5 ms first.
- `Start` refuses a voice that is still sounding, a clip with more than two channels, an
  empty one, and a start or end whose sample rate or channel count is not the body's.
- `LetGo` goes to the end clip from wherever the sound is, even from its start clip. The end fades in over
  5 ms while what it interrupts fades out, because a loop is let go at any point in its wave. With no
  end clip it is `Stop`. A sound already in its end clip stays where it is.
- Gain, pan and cutoff glide over 10 ms. Pitch changes at once, because a jump in speed is not
  a click. Pitch is held between 0 and 8, and gain between 0 and 16.
- A new sound starts at full level. Fading it in would soften the front of every shot.
- A sound at pitch 0 stands still, silent, and never ends. It goes on from there when its pitch does. A setting that is not a number falls back
  to a harmless one.
- A voice at gain 0 is not read. It moves on through its clip, so it ends when it should and comes
  back where it would have been. That is how `AudioService` silences what there is no room for.
- `Render` takes no lock and allocates nothing. How the stream is cut into blocks does not
  change it.

## Ringing and echo

There is one room, `RoomSound`, measured round the listener ([ringing.md](ringing.md)), and each voice has a `RoomShare`: how loud the room hears it, apart from its gain. A
voice at gain 0 with a share is still read, so a shot too far off to hear can be heard ringing.

`RingingTail` sends sound round eight delays of 30 to 65 ms that feed one another. At every pass each keeps the
share that makes low sounds fall 60 dB in `RingSeconds`, and sounds at 4 kHz in `RingHighShare` of that. Four short delays
before them smear a click over a few hundredths of a second, so that no single repeat stands out.

- The delays never change length. A change of room changes only how much is kept at each pass, so nothing clicks or bends
  in pitch, and what was ringing in the last room dies as the new one says.
- What goes round is mixed so that its energy stays the same, and then only ever turned down. It cannot grow.
- `RingLevel` is what all of the ringing comes to, however long it lasts. It counts for what comes in from then on.
- `EchoTap` fades from one delay to another over 30 ms. Echoes past 1 s are held to 1 s. The echo rings too.
- Stopping or pausing a sound leaves what is already ringing. Only the level of the bus takes that away.
- With nothing left to hear, 140 dB down for as long as the delays remember, `RingingTail` stops working.

A room that rings costs 0.04 ms for 512 frames at the median, and a silent one 0.003 ms, measured alone at `-O2`.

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
sample was worked out from its neighbours (measured before sounds had starts and ends; measured again
side by side after, 64 voices cost no more at the median):

| Voices | Mono, median | Stereo, median | Stereo, 99th percentile |
| --- | --- | --- | --- |
| 0 | 0.06 ms | 0.06 ms | 0.15 ms |
| 16, filtered | 0.19 ms | 0.28 ms | 0.46 ms |
| 64 | 0.44 ms | 0.80 ms | 1.18 ms |
| 64, filtered | 0.56 ms | 0.95 ms | 1.50 ms |

256 sounds playing with none heard took 0.07 ms, and with 64 heard (mono, unfiltered) 0.52 ms.

Telling clips and streams apart, once a frame of each voice, costs about 4% on mono voices and nothing measurable on stereo
ones: 64 mono voices went from 0.33 ms to 0.34 ms at the median, side by side.

A low pass empties itself once what it holds is far below hearing. Without that, a room that had rung cost 12 to 50
times as much in the silence after, on numbers too small for the processor to be quick with. It adds 3% to 64
muffled voices: 0.325 ms to 0.333 ms at the median, side by side.

## Two threads

The device asks for sound on a thread of the driver's own, whenever it needs some. Mixing there
means a sound starts in the next block the device asks for. Mixing on the main thread would mean
keeping enough sound ready to cover the slowest frame, and every shot would be that late.

The two threads never wait for each other. Each voice has a `SharedVoice`:

- The main thread writes what the voice should be doing now: play, pause or stop, whether it has been let go,
  and its settings. The device reads whatever is there. Only the latest matters, so there is no queue,
  nothing overflows, and a stop cannot be lost.
- `StartCount` goes up by one when the main thread hands over a sound. The device sets `LastEnded`
  to the same number when it has read the last of it. Whoever the numbers say has the voice is the
  only one to touch its clips.

A sound still being decoded is a `SampleRing` in place of clips. The main thread goes on writing it while the device reads:
`Written` says how far there are samples, and `GivenBack` how far there is room again.

A voice is used again once it has ended and its owner has called `Stop`. The clip is shared, so a
zone may unload while the last few milliseconds of its sounds fade out. Only the main thread
lets go of a clip, usually in `AudioService::Tick`, so the device never frees one. The engine's own
code takes no lock and allocates nothing there. Handing the result to SDL
(`SDL_PutAudioStreamData`) happens under SDL's lock on that stream, and SDL may allocate in it.

A sound stopped before the device saw it is never heard, and one let go before then is heard from its end clip, with no more than 5 ms of what came before it. One paused before then waits at its
first sample.

## How many voices

Each bus has voices of its own, twice as many as the sounds it allows: it can be full while as
many replaced sounds fade out. If more are replaced before those have faded, the new sound is not
played and the old one plays on. The log says when that starts, and when it ends how many were
lost. A burst on one bus never takes a voice from another.
