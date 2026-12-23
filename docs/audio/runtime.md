# Playing sound

How a scene, content or code makes a sound, and who owns what. The arithmetic is in
[mixer.md](mixer.md), captions in [captions-and-dialogue.md](captions-and-dialogue.md), and what
is still to come in [the audio plan](../plans/audio.md). What a sound is, and how it fades with
distance, is in [sound-definitions.md](sound-definitions.md).

## Three ways to play one

| Way | For | Where |
| --- | --- | --- |
| `AudioSource` component | something in a room that hums, drips or plays once | `audio/AudioSourceComponent.h` |
| `audio.play` verb, `audio.loop` lease | content: an ability, a response, a cue | `audio/AudioVerbs.h` |
| `SoundPlayer::Play` | code | `audio/SoundPlayer.h` |

All three name a sound definition, and end in `AudioService`. Music is a track instead, which something wants ([music.md](music.md)). It belongs to `Engine` (`Engine::Audio()`), is used from the main
thread only, and plays nothing when there is no device. The buses are there either way.

## Buses

`EngineAudioConfig` lists the buses a game has. Each has a volume, a mute, and a limit on how many
sounds it plays at once. A full bus either refuses the next sound (`Reject`) or replaces one of
its own (`StealOldest`): the oldest of its least important, one that is silent first. It never does so for
something less important still, nor gives up a sound that can be heard for one that cannot, such as one out of reach. Looping ambience belongs on a `Reject` bus with room to spare: under `StealOldest`
two loops can keep replacing each other. Sounds that replace each other faster than they fade are
refused instead ([mixer.md](mixer.md), "How many voices"). `Engine` is built in, plays one sound and
refuses others.

A bus may name a `parent`, one listed before it. A bus's volume, mute and low pass count for every bus under it:
volumes multiply, a mute silences, and the lowest `lowPassHz` wins, so nothing under a muffled bus is clearer
than it. `ComputeBusLevels` (`engine/src/audio/BusLevels.h`) works this out. The limit on how many sounds play covers only those played on that bus itself, so `World` below needs just one. A parent
that is not there is logged at startup, and the bus is under none.

`"rings": true` puts a bus, and those under it, in the room the listener is in: its ringing and echo are added to them
([ringing.md](ringing.md)). What comes back takes the volume, mute and low pass of the bus that rings, so
muting it silences what is already ringing. A sound without a place rings as well, so leave the interface, music and wind
or rain beds off it. There is one room, so one bus can
ring: a second is logged at startup and does not.

```json
"audio": { "buses": [
    { "name": "World", "maxVoices": 1, "sliderLabel": "Effects" },
    { "name": "Sfx", "maxVoices": 32, "parent": "World", "rings": true, "stealPolicy": "StealOldest" },
    { "name": "Ambience", "maxVoices": 64, "parent": "World" },
    { "name": "Music", "maxVoices": 2, "sliderLabel": "Music" }
] }
```

## Changing the mix for a while

Music that drops under speech, or a world muffled under water, is a [mix state](mix-states.md): something holds it,
and the mix goes back by itself. `SetBusVolume` and `SetBusMuted` are for the game's own standing mix.

## The player's volumes

The player's volumes multiply over the game's mix and never write it. The master is over every bus. A bus with a
`sliderLabel` gets a slider of its own in the [options menu](../gameplay/options.md)'s `audio` section, under that label, which covers the buses under it too. Its
setting is `audio.bus_volume.` and the bus's name in lower case, with `_` between words. Two buses whose names
come out the same cannot both have one: the second gets no slider, and the log says so.
Renaming a bus forgets what players had set for it.

`audio.mute_unfocused`, off unless the player turns it on, silences everything while the window is not the one
in use. Sounds keep time.

## When too much plays at once

At most 64 sounds are heard at once (`AudioService::kMostSoundsHeard`), besides those fading out. Past that, the least important go
silent: lowest priority first, then quietest. A silent sound keeps its place in time, and is heard
again from where it would have been at the first `Tick` with room. A sound below a thousandth of full
level, muted, paused or at pitch 0 takes none of the 64, whatever its priority.

A sound already being heard counts as a quarter louder than it is, so two of nearly the same
loudness do not swap every frame. The log says when sounds start being crowded out and, once none
has been for 60 frames, how many were. `IsHeard` answers for one sound.

What is in the way of a sound is asked again for 16 of them a frame ([sound-definitions.md](sound-definitions.md),
"Behind walls"). The rest wait their turn and drop nothing, so nothing is counted or logged. The same goes for the
openings that doors move in, 32 a tick ([doors-and-curtains.md](doors-and-curtains.md)).

How many may play at all is the sum of the buses' limits. Silent ones are
nearly free ([mixer.md](mixer.md), "Cost"), so a bus can allow far more than will be heard.

## Sources in a scene

`AudioSystem` runs each rendered frame, never on the fixed tick, over zones whose participation
includes audio.

| Source | What happens |
| --- | --- |
| Active, looping | Plays while its zone is active. Leaving stops it, and returning starts it afresh. |
| Active, not looping | Plays once in the component's life. Returning does not play it again. If it is refused at that moment, it is never heard: its bus is full, or its sound is limited (`shortest_gap`, `most_at_once`). |
| `play_on_active` off | Silent until something turns it on. Turned off again, it plays its end clip, or fades out without one. |
| Its sound names a bus that is not there | Silent. The log says so once, and how many were refused when it stops. |
| Its sound has a falloff | Comes from where the entity is, and follows it. |

A preloaded neighbour is silent because its zone is not active yet, not because of a check.

A mono clip in the middle plays at 0.71 of its level on each side, so it is as loud there as at either
end; a stereo clip in the middle plays as it is.

## Clips

A clip is uncompressed samples (`AudioClip`), held by `AudioClipCache`. A WAV is cooked to samples (`.sclip`). An OGG
stays compressed on disk and is decoded when it loads. A loaded sound definition holds its clips. Clips of any sample rate play correctly. A sound shares its clip, so a clip the
cache has let go of lives until the sound using it has faded.

A process with nothing to present holds no clips and opens no device: a dedicated server has no
`AudioClipCache`, no `CompressedClipCache`, no `SoundPlayer` and no `MusicPlayer`, `AssetSystem::HasStore` says so, and scenes naming sounds load without them.
