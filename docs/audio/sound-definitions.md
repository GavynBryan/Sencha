# Sound definitions

A `sound.definition` data asset says how a sound plays: which recordings, how they vary, how far
it carries, and what gives way when there is too much of it. Scenes and content name a
definition, never a recording, so a sound can be changed everywhere at once.

```json
{
  "type": "sound.definition",
  "version": 1,
  "data": {
    "variations": [
      { "clip": "asset://audio/step_1.wav" },
      { "clip": "asset://audio/step_2.wav" },
      { "clip": "asset://audio/step_squeak.wav", "weight": 0.2 }
    ],
    "gain": 0.6, "gain_drop": 0.2,
    "pitch_spread": 1.5,
    "falloff": { "inner": 2, "outer": 25 },
    "shortest_gap": 0.05
  }
}
```

| Member | Meaning | Left out |
| --- | --- | --- |
| `variations` | From 1 to 16 clips with weights. One is picked each time, and never the same one twice running while another could be. | required |
| `start`, `end` | In a variation, beside `clip`: recordings heard once before it and once after, below. | nothing |
| `bus` | The mixer bus it plays on. | `Sfx` |
| `gain`, `gain_drop` | How loud, and how much quieter it may randomly be: 0.2 is up to a fifth. | 1, 0 |
| `pitch`, `pitch_spread` | How high, and how many semitones it may randomly be off either way. | 1, 0 |
| `pitch_follows` | A number the game answers, such as a speed or a share of health, that its pitch follows as it plays, below. | none |
| `starts_anywhere` | A loop begins at a random place in its clip, so several near each other, such as a row of humming doors, are not heard in step. Not with a `start`. | false |
| `actor_time` | Whether it runs on the time of whatever it comes from, below. | false |
| `falloff` | How it fades with distance, below. | heard the same everywhere |
| `priority` | Higher is kept when too much plays at once. | 0 |
| `most_at_once` | How many of this sound may play. One more replaces the oldest, one out of reach before one in reach. | the bus decides |
| `mix_state` | A [mix state](mix-states.md) in force while it plays within reach. For speech, one that lowers the music. | none |
| `shortest_gap` | Asked for again within this many seconds, it does not play. | 0 |

A definition is refused when it has no variations, too many, or none with a weight above zero, or
when its falloff's `inner` is not below its `outer`, or when its `pitch_follows` names no query or ends where it starts.

`most_at_once` never ends a loop: something is holding it. When only loops are playing, the new
sound is refused instead, and so is one out of reach when all of the others are in reach. The old sound
ends only once the new one has started. Leave it out of a loop placed many times in a level: the
first few would hold every place, however far away they are.

## A pitch that follows something

```json
"pitch_follows": { "query": "vehicle.engine_speed", "from": 800, "to": 6000, "semitones": 24 }
"pitch_follows": { "query": "attribute.fraction", "arguments": { "attribute": "Heat" }, "semitones": 7 }
```

`query` is any [authored query](../gameplay/authored-api.md) that answers a number or a yes or no, and `arguments` what it is
given besides who it is asked for. `query <name>` in the console asks one by hand.

| Field | Meaning | When left out |
|---|---|---|
| `from`, `to` | The answers at which the sound is at its own pitch, and all the way there. It moves evenly between them and no further. `from` may be the greater, as for a distance that closes. | 0, 1 |
| `semitones` | How much higher it is all the way there, or lower below zero. | required |

A loop climbs and sinks with the answer while it is held, eased over about a tenth of a second. A sound played once, and a
loop's end clip, keep the pitch they began at. Give one that should be heard to climb a `pitch_spread` smaller than each step up.

The query is asked for the sound's target, or for the `of` that `audio.play` and `audio.loop` take, for a sound at a point.
Where it has no answer the sound starts at its own pitch, and a loop keeps the pitch it has got to, so one sound serves things
that have an attribute and things that do not. A query nobody declares, or an argument it refuses, does the same. The log says so
once, and again after the sound is reloaded or a query or tag is declared. Each loop within reach asks its query once a frame, so
a loop heard from many places at once should follow something cheap: an attribute or a speed, not a trace.

A client is sent the attributes of its own player only, and the speed of its own character, so for anyone else's it hears the
sound at its own pitch. Kyusu's preview of a sound follows nothing.

## Start, loop and end

A rifle fired ten times a second is one sound and not ten: a start, a burst that goes round while the
trigger is held, and a tail. So are an engine, a minigun and a beam.

```json
{ "variations": [ {
    "start": "asset://audio/rifle_start.wav",
    "clip": "asset://audio/rifle_loop.wav",
    "end": "asset://audio/rifle_tail.wav" } ] }
```

Hold it with an `audio.loop` lease for as long as the ability fires. The start runs into the loop with no gap.
When the lease ends, the tail begins in the next block mixed, a few milliseconds later, wherever the
loop had got to. The lease of a holder that dies is ended at the next fixed tick.

The tail goes on following the target, and is treated from then on like any sound played once. It holds
its place on the bus, so a full `Reject` bus refuses the next burst until the tail is over. Give a rifle
`most_at_once` 1 and firing again replaces the last tail instead. Played once instead of looped, the three play one after another.

The three clips of a variation must share a sample rate and all be mono or all stereo, or the sound is refused and the
log says why. Export them from one project and they will be. The tail can cut in anywhere in the
loop, so it fades in over 5 ms while the loop fades out: start it on something softer than a sharp crack.

With no `end`, a loop fades out over 5 ms.

In code, `LetGo` ends a sound this way and `Stop` ends it with no end clip. A looping `AudioSource` is stopped when
its zone unloads. A tail already playing by then is heard to its end.

## Actor time

An actor can be slowed or hastened ([abilitykit.md](../gameplay/abilitykit.md)). A sound with `actor_time` goes with
the time of the entity it targets: at half speed it takes twice as long and is an octave lower, and while that
time stands still it waits, silent. Leave it off for
anything that is not the actor's own doing, such as a voice on the radio. A target with no
`ActorTime`, such as a weapon that is a child of the actor, plays at normal speed. When the target is destroyed, the sound keeps the speed it had.

## Distance and direction

With a `falloff` a sound comes from a place: full loudness within `inner` metres, silent beyond
`outer`. Between them the loudness is the square of the straight line from one to the other, so half way
is a quarter of the level. Hearing works in ratios, and a straight line stays loud for most of the way
and then drops. `DistanceFalloff` (`math/DistanceFalloff.h`) is the same record camera shakes use.

The listener is the view being drawn (`PresentedFrame`), so what is heard agrees with what is seen.
A sound to one side is louder in that ear, but never wholly gone from the other. Within a metre it
moves to the middle, so walking through one does not flip it from side to side. Ahead, behind, above and below
are all the middle.

Without a `falloff` a sound has no place: music, menus and the player's own voice. A clip meant to
come from somewhere should be mono.

Echo does not count yet; see [the audio plan](../plans/audio.md).

## Behind walls

In a level cooked with [acoustics](acoustic-bake.md), a sound with a `falloff` is muffled by what is in its way.
Nothing needs to be set up for it: `SoundPlayer` asks the [acoustic query](acoustic-query.md).

- Through a wall it is quieter and duller, by how thick the wall is. Through metres of it, it is silent.
- When the air leads round, it is also heard by the doorway it comes through, from that side.
- What comes round is as far away as the way round is long, so a sound whose `outer` is 25 is not heard
  round 30 metres of corridor.
- A door in a doorway muffles what comes through it when it has a `SoundBlocker`
  ([doors-and-curtains.md](doors-and-curtains.md)).
- A sound on the far side of a world link is heard at the link, as far off as the way through it is long.
- A sound without a `falloff` is not muffled by anything.

What is in the way can change at once, as when someone steps behind a pillar. The sound follows over about a
tenth of a second. One that starts behind a wall is muffled from its first moment, and when the listener or what plays
it moves over 3 m in one frame, as by a link or a respawn, it is heard at once as it is there.

At most 16 sounds a frame are asked about again (`SoundPlayer::kMostAskedAgain`), in turn, and the others go by
their last answer. With 64 in reach each is asked about every fourth frame, and nothing is dropped. One that has just
started or come near enough is asked at once, over the 16. Timed by hand at `-O2` in nine furnished rooms, with the
listener running: 0.3 ms a frame with 64 sounds or with 200, and 0.6 ms at worst. In a level without acoustics it
is 0.01 ms with 64.

A low pass says how dull the sound is: it takes what the query says of the highs to be so at 4,000 Hz. The lower of
that and the bus's own low pass is the one heard.

## Playing one

`SoundPlayer` (`audio/SoundPlayer.h`) plays definitions. `AudioSource`, `audio.play` and `audio.loop`
all go through it, and code finds it as `AudioSourceRuntime::Sounds` on the World. It belongs to
whatever owns the loaded assets (`RuntimeContent`).

Give it a target to follow, or a point to stay at. When a target is destroyed, the sound finishes
where the target last was. A sound that fades with distance and has neither is refused, and the log
says so.

An ability's cue names what it comes from as `target`, and so does an animation, whose binding gives it `self`
([animation.md](../gameplay/animation.md), "Events").

A sound is out of reach when it is too far away, or so well shut off that less than a thousandth of it is left.
It is still playing. It costs next to nothing to mix, and is heard from where it would
have been when the listener comes near. It does hold one of its bus's places, so give a bus of placed
loops room for all of them. `IsInReach` answers for one sound; captions use it, so a caption lasts while its
sound is in reach, and one the player has turned down keeps its caption.

When no view is drawn, as with the window minimised, the last listener stands.

A definition changed while the game runs is used by the next sound to play. Its falloff, `mix_state` and
`actor_time` also change for those already playing, and what its pitch follows for its loops.
