# Music

A `music.track` data asset is a piece of music: an opening heard once, a loop heard for as long as it is wanted, or
an opening that runs into a loop with no gap. Something wants a track, the most important one wanted plays, and one
fades into the next.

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
| `fade_in` | Seconds. 0 starts at full volume, as an opening with a first note should. | 0 |
| `fade_out` | Seconds to go once it is not wanted. 0 is at once. | 2 |

A track with neither an opening nor a loop is refused.

## The recordings

Music is an `.ogg` (Ogg Vorbis). A `.wav` is for short sounds and cannot be music: export it as `.ogg` first. Every `.ogg` in a
content folder appears twice: as itself, for a sound definition, and with `#compressed` after its name, for a track.
Both stay compressed on disk.

An opening and a loop have the same sample rate, and are both mono or both stereo. The join falls on the exact sample, so cut
them where one should run into the other, with no silence at either end. An `.mp3` adds silence at its ends, so a loop
converted from one has a gap.

## Wanting a track

| Way | For |
| --- | --- |
| `MusicSource` component | the music of a place: wanted while it is there and its zone is heard |
| `audio.music` lease | content: a fight, a boss's second phase, a menu |
| `HoldDataAsset<MusicTrack>` (`presentation/DataAssetHolds.h`) | code, with a `PresentationOwner` |

Each has a priority, and the highest wins. A place's is 0 and a lease's is 1 unless they say otherwise, so a fight
takes over from the level, which comes back when the fight ends. Of two that matter as much the one playing goes on, so walking between two rooms
with the same track never restarts it. Nor does walking between two with different tracks of the same priority change it,
until the first room's zone is no longer heard.

A track that has played once to its end gives way to the next most important, even while it is still wanted. That is how a
short piece for a victory plays over the level's music and hands back to it. It plays again once nothing has wanted it for a frame.

A track wanted again while it fades out comes back from where it is. One that had gone starts from its beginning.

A hold ends when its holder dies or is unloaded. The lease is refused where nothing can be heard, and a dedicated server
loads no music.

## One into another

The new track starts only once its first half second is decoded, and the old one stays at full volume until then, so there is no
silence between them. The two fades cross at even loudness. This needs a bus with room for two (`"maxVoices": 2`). On a bus with room for one, the
next track waits until the last has gone.

Two tracks play at once at most. A third cuts the quieter of them short. Fades run on wall time, so music goes on
while the game is paused.

Volume sliders, [mix states](mix-states.md) and the water's muffling reach music as they do any bus.

## Decoding ahead

A track is held compressed, about a tenth of its full size, and is decoded a little ahead of where it is heard:

1. `TrackStream` asks a task thread for the next half second whenever there is room for it.
2. `TrackDecoder` reads the opening, then the loop, as if they were one recording.
3. On the main thread, `DrainAsyncTasks` writes the piece into a `SampleRing`.
4. The device's thread reads the ring through a `StreamReader`, which is one more thing a voice of the [mixer](mixer.md) can play.

| Limit | Value | When exceeded |
| --- | --- | --- |
| Decoded and not yet heard | 4 s a track (`TrackStream::kSecondsAhead`), 0.8 MB for 48 kHz stereo | decoding waits for room |
| Tracks at once | 2 (`MusicPlayer::kMostTracks`) | the quieter is cut short |
| Nothing decoded in time | | the track fades out in 5 ms, waits where it is, and comes back once more than a quarter second is ready |

The last happens when the main thread stops for longer than what is ready, or when other loading keeps the task threads busy that
long. The plan had 2 s ahead. It is 4 because a game has one task thread unless it asks for more, music waits its turn there
behind the loading of zones, and the memory is small.

A recording that is missing, or two that do not go together, stop a track from playing. The log says so once and the next most
important plays.
