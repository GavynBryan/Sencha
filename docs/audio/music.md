# Music

A music track is a small data asset (type `music.track`) for one piece of music: an opening heard once, a loop that goes
round for as long as it is wanted, or an opening that runs into a loop with no gap. The most important track that is wanted
plays, and one fades into the next.

```json
{
  "type": "music.track",
  "version": 1,
  "data": {
    "opening": "asset://music/keep_opening.ogg#compressed",
    "loop": "asset://music/keep_loop.ogg#compressed",
    "fade_out": 3
  }
}
```

| Member | Meaning | Left out |
| --- | --- | --- |
| `opening` | Heard once. With no loop, the track ends with it. | the track starts with its loop |
| `loop` | Goes round for as long as the track is wanted. | the track plays once |
| `bus` | The bus it plays on. | `Music` |
| `gain` | From 0 to 1. | 1 |
| `fade_in` | Seconds. 0 starts at full volume, for an opening whose first note should be heard whole. | 0 |
| `fade_out` | Seconds to go once it is not wanted. 0 is at once. | 2 |

A track with neither an opening nor a loop is refused. While a track plays, a change to its gain or fades is heard at once. A
change to its recordings or its bus is heard the next time it starts.

**The game's audio settings must have the bus**, and it needs room for two sounds if one track is to fade into another:
`{ "name": "Music", "maxVoices": 2 }` ([buses](runtime.md#buses)). The engine makes no `Music` bus of its own.

## The recordings

Music is an `.ogg` (Ogg Vorbis). A `.wav` is for short sounds and cannot be music: export it as `.ogg` first. Every
`.ogg` can be picked under two names: its own, for a sound definition, and with `#compressed` after it, for a track. A name
that ends in `.sogg` is the cook's own file and is not for picking.

Export an opening and its loop with the same settings: the same sample rate, and both mono or both stereo. The loop starts on
the sample after the opening's last, so cut them where one should run into the other, with no silence at either end. An
`.mp3` adds silence at its ends, so a loop converted from one has a gap.

## Wanting a track

| Way | For | Priority unless it says otherwise |
| --- | --- | --- |
| `MusicSource` component | the music of a place: wanted while it is there and its zone is heard | 0 |
| `audio.music` lease | content: a fight, a boss's second phase, a menu | 1 |
| `HoldDataAsset<MusicTrack>` (`presentation/DataAssetHolds.h`) | code, with a `PresentationOwner` | 0 |

The highest priority wins, so a fight takes over from the level, whose music comes back when the fight ends. Of two with the
same priority the one playing goes on:

- Walking between two rooms with the same track never restarts it.
- Walking between two rooms with different tracks changes nothing until the first room's zone is no longer heard. Give one
  a higher priority to change sooner.
- When neither is playing yet, which one starts is arbitrary. Give them different priorities if it matters.

A track that has played once to its end gives way to the next most important, even while it is still wanted. That is how a
short piece for a victory plays over the level's music and hands back to it. It plays again if everything stops asking for it
and something then asks anew.

A track wanted again while it fades out rises from the volume it has, over its `fade_in`. One that had gone starts from its
beginning.

A request ends when it is let go of, or when whatever made it is destroyed or unloaded. Where nothing can be heard the lease answers
`Unavailable`, and a dedicated server loads no music.

## One into another

The new track starts once its first half second is decoded, and the old one stays as it is until then, so there is no silence
between them. Then the old one fades out over its `fade_out` and the new one in over its `fade_in`. With both times equal the
loudness stays even. With a `fade_in` of 0 the new one starts at full volume over the end of the old.

With room for one on the bus, the next track waits until the last has gone. If the bus replaces its oldest sound when it is
full, the old track is cut instead.

Two tracks are heard at once at most. When a third is ready to start, whichever of the two is further faded out stops at
once. Fades go on while the game is paused.

Volume sliders, [mix states](mix-states.md) and the water's muffling reach music as they do any bus.

## What stops a track from playing

A recording that is missing, that holds nothing that can be decoded or that has more than two channels, an opening and a loop
that do not go together, or a bus that does not exist. The log says which, and the next most important track plays. It is tried
again once everything has stopped asking for it.

## Decoding ahead

For programmers. A track is held compressed, about a tenth of its full size, and is decoded a little ahead of where it is heard:

1. `TrackStream` asks a task thread for the next half second whenever there is room for it.
2. `TrackDecoder` reads the opening, then the loop, as if they were one recording.
3. On the main thread, `DrainAsyncTasks` writes the piece into a `SampleRing`.
4. The device's thread reads the ring through a `StreamReader`, which is one more thing a voice of the [mixer](mixer.md) can play.

| Limit | Value | When exceeded |
| --- | --- | --- |
| Decoded and not yet heard | 4 s a track (`TrackStream::kSecondsAhead`), 0.8 MB for 48 kHz stereo | decoding waits for room |
| Tracks heard at once | 2 (`MusicPlayer::kMostTracks`), and one more may be decoding | the one further faded out stops |
| Nothing decoded in time | | the track fades out in 5 ms, waits where it is, and comes back once more than a quarter second is ready |

The last happens when the main thread stops for longer than what is ready, or when other loading keeps the task threads busy that
long. It is 4 s because a game has one task thread unless it asks for more, and music waits its turn there behind the loading
of zones.
