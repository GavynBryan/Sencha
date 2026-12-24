# Audio

Date: 2026-12-21. Status: approved 2026-12-21. Stage 1 is built.
Scope: mixing, positioned sound, music, how sound carries through a level, and what
characters hear.

Written with a second reviewer over three rounds. Code was read at `7a2fcf844`. Every
number marked *est.* is an estimate nobody has measured. The last section lists what
neither reviewer confirmed.

## What a player and a designer get

1. A sound comes from where it is: left, right, nearer, further.
2. A wall, a floor or a closed door muffles it. Downstairs in a thick bunker is barely
   audible; the next room is somewhat audible, and seems to come from the doorway.
3. A big hard room rings, a long hallway echoes, a carpeted room is dead.
4. Underwater, everything is dull and distorted.
5. Held automatic fire is one continuous sound with a start and a tail. The tail begins
   the moment the trigger is released.
6. Music plays once, loops, or plays an opening and then loops another part with no gap.
   One track fades into another.
7. Repeated sounds vary. Fifty footsteps are not one file fifty times.
8. When too much plays at once, the least important sounds go first. The output never
   clips, and no sound starts or stops with a click.
9. Speech lowers music and effects under it, then lets them back.
10. Slowed or hastened time changes the sounds that belong to it, and leaves the menu
    and music alone unless told otherwise.
11. Volume sliders per category. The game goes quiet when unfocused, if the player asks.
    Unplugging headphones does not end the sound.
12. Other players' sounds are heard, once each.
13. Enemies hear through the same walls and doors as the player, know what kind of sound
    it was, and react as the game decides.
14. A designer who disagrees with the engine can overrule it, and can ask "why can I not
    hear this?" and be shown the answer.

## What existed before stage 1

- `AudioService` plays clips on named buses with volume, mute and voice limits. `Pan` is
  stored and never applied. There is no position, distance, pitch, filter or effect.
- `AudioSource`, the `audio.play` verb, the `audio.loop` lease, and captions.
- `.sclip` is uncompressed and wholly resident. Vorbis is decoded only at cook.
- Hearing is built (`HearingSensor`, `perception.stimulus`). It measures straight-line
  distance, passes through walls, and does not say what was heard.
- Loss Function has no audio files. It stages hearing stimuli for landings, fast
  movement, impacts and CTX shots.

## The invariants

- **One answer to "how does sound get from here to there".** The player's ears and a
  character's ears ask the same query.
- **One mixer.** Every audible sample passes through it.
- **What a sound is, how it sounds, and what it means are three facts with three
  owners.** A tag names it. A sound definition plays it. The game interprets it.

## Ownership

| Piece | Owner | Knows nothing of |
| --- | --- | --- |
| Mixing arithmetic: voices, pitch, filters, buses, limiter (`AudioMixer`) | `audio/` | devices, files, entities |
| What the main thread and the device's thread share (`ThreadedMixer`) | `audio/` | devices, files, entities |
| The device (`AudioDevice`) | `audio/` | entities, sounds |
| Which sounds get a real voice (`VoiceScheduler`) | `audio/` | mixing arithmetic |
| How a sound plays (`sound.definition`, data) | `audio/` | AI |
| Temporary mix changes (`mix.state`, data) | `audio/`, on `PresentationContributions` | why they were asked for |
| Tracks (`music.track`, data) and decoding ahead | `audio/` | the game's reasons |
| Openings, rooms and losses for a zone (baked) | cook, beside the navigation and probe bakes | audio playback |
| Position to position: distance, loss, direction (`AcousticQuery`) | `spatial/acoustic/` | audio, perception |
| What was heard, and its kind | `perception/` | how anyone reacts |
| How a character reacts to a kind | the game | |

`AcousticQuery` sits below both audio and perception, so a dedicated server uses it
without holding a sound.

## Decisions

### 1. The engine mixes, and mixing runs on the device's thread

SDL already calls back on a thread of its own. The mixer runs there. Mixing on the main
thread would need enough buffered sound to cover the longest frame, which is delay a
player hears on every shot.

`CLAUDE.md` allows two lanes and no third. The owner approved this exception, and stage 3
wrote it into that file with the code it governs: the device callback is an IO boundary,
not a place to put work. Its rules are that it takes no lock, allocates nothing, reads no entity and no file, and
talks to the main thread only by:

- one shared slot per voice, holding the latest of what it should be doing: play, pause or
  stop, and its settings (gain, direction, filter). There is no queue to overflow, so a
  stop cannot be lost;
- a number in that slot saying the voice has finished reading its clip, so none is freed early.

`AudioMixer::Render` is a plain function from state to samples. Tests call it directly.

### 2. No third-party spatial audio library yet

Steam Audio is Apache-2.0 and capable. It brings its own scene, baker and probe data
beside ours, and its documentation says baked paths assume static geometry, which fights
doors, streamed zones and portals. We write the small part we need.

What we give up is headphone processing that places a sound above or below you. Muffling
by floors carries most of that. See "Deferred".

### 3. A sound definition replaces a raw clip

`sound.definition` is a data asset: clip variations with weights, pitch and gain ranges,
bus, how it falls off with distance, how many may play at once, the shortest gap between
repeats, priority, caption, which clock it follows, and optionally start, loop and end
clips. `AudioSource`, `audio.play`, `audio.loop` and cues name a definition. A bare clip
reference goes away (pre-1.0, no dual path).

Falloff reuses `ResponseCurve`.

As built ([sound-definitions.md](../audio/sound-definitions.md)): gain and pitch vary by how far
they may stray, not between two ends. The caption stays on the placement, because one sound can
matter in one place and be decoration in another. Whether it loops stays with whoever plays it. Start and end
clips belong to a variation, so each loop has the tail recorded with it. The clock is a yes or no:
normal speed, or the target's own.

### 4. The rifle is a loop, not ten shots a second

The CTX fires about ten times a second. Its definition has a start, a loop and an end.
The existing `audio.loop` lease holds it for as long as the ability's firing phase does.
Releasing the lease starts the end clip on the next mixed block. This is an ordinary
capability of a definition: a minigun spin-up, an engine and a beam use it unchanged.

### 5. Buses are data, and mix changes are contributions

Buses form a tree authored as data, each with gain, a low-pass filter and one optional
effect, which comes with ringing in stage 16. `mix.state` names a temporary change to buses with fade times. Whoever wants one
holds a contribution, and `PresentationContributions` already settles competing holders
and holders that die. Underwater, pause, slow motion, speech over music, and a hard cut
to silence are all states, not features.

Underwater reads the submerged state `FluidViewSystem` works out. It does not query
fluid a second time.

### 6. Music keeps the compressed file and decodes ahead

`IAssetContent::Read` reads a whole asset. A track stays compressed in memory and is
decoded about two seconds ahead on `AsyncTaskQueue`. No file streaming is needed.
`music.track` has an optional opening, an optional loop, and fade times. The mixer joins
opening to loop at the exact sample.

This needs a compressed audio format beside `.sclip`, and moves stb_vorbis from cook-only
to the runtime.

As built: the format is the `.ogg` itself. It is decoded 4 s ahead, because music shares one task thread with the
loading of zones.

### 7. The level bake finds rooms and openings itself

Kyusu has no authored rooms, so the bake works from geometry:

1. Divide the zone's air into small cells (0.4 m *est.*). Two neighbouring cells join
   only if the segment between them is clear in `TriangleBvh`, so a wall thinner than a cell
   still separates.
2. Group cells into nodes that can broadly see each other. Where two nodes meet is an
   **opening** with a size and a place.
3. Keep the cells in a compact form, so a position finds its node, and a straight line
   can be asked how much wall it passes through and of what.

How long a place rings, how dull and with what echo was to be baked for each node too. As built it is measured
from the same surfaces as the listener walks ([ringing.md](../audio/ringing.md)). An echo's delay changes with every
step along a corridor, so one baked for a node is wrong nearly everywhere in it, and a baked room that lies in two
zones would ring as if open where they meet. It takes 0.09 ms a frame, and only while walking.

It follows the probe bake: same cook graph step pattern, same neighbour handling at zone
edges, same serial and parallel equality.

### 8. Two ways to arrive, added together

For a source and a listener:

- **Around:** the cheapest route through openings, by metres plus a cost for each bend.
- **Through:** the straight line, with the decibels lost to the solid it crosses, plus
  the loss of any blocked opening it crosses.

They are never compared inside one search. Spreading loss is logarithmic and wall loss
is not a distance, so a single summed cost picks the wrong route at range. Each way gives
a level for low, middle and high frequencies. Levels add as energy, and direction is the
average of the two weighted by energy. Nothing switches, so nothing snaps. When the two
directions disagree strongly, the sound widens.

Loss is in decibels. Walls are not extra metres: that hides quiet sounds and barely
touches loud ones.

A position in a doubtful cell (against a wall, partly solid) checks its candidate nodes
with short segments and takes the nearest it can see. A sound inside solid with no maker
to fall back on is a cook warning.

### 9. There is no door

An entity whose body changes how sound carries has a `SoundBlocker`, which holds how many
decibels it stops when it wholly covers an opening. A blast door stops nearly all, a
curtain little.

- The acoustic bake leaves such bodies out, so the doorway is baked as an opening even
  when the door starts shut.
- At run time, when one moves past a threshold, the openings it touches are measured
  again: an 8 by 8 grid of short rays across the opening, one bit each. Two leaves in one
  doorway fall out of that for free.
- Loss follows the energy that gets through:
  `-10 log10(open + (1 - open) * 10^(-blocker_db / 10))`. A 30 dB door one tenth open
  loses 10 dB, which is how a door ajar behaves.

No open or closed state is stored, so nothing can disagree with what is on screen. A door
torn from its hinges, a crate in a vent and a stuck shutter need no rule.

It is separate from `NavigationGeometry`: a curtain stops sound and not a character, a
low barricade the reverse. Both follow the same opt-in pattern.

Rays against the physics world take any collider, where the pure shape test takes only
boxes, spheres and capsules, so a door with a mesh for a collider is measured too. Brushes
never move: they are all cooked into the level, and a door is an entity.

Limit, stated in the docs: a blocker in open space, touching no opening, muffles nothing.

The route between zones (`docs/deferred.md`, "Routing around a closed gate") can later
read the same 64 bits. It must ask whether a character-sized gap is clear, not how much
is open: a dock four fifths blocked stops a character and not a sound.

### 10. What was heard is a tag; what it means is the game's

Gameplay tags are the right name for a kind of sound, because they nest: an enemy that
reacts to `sound.gunshot` reacts to `sound.gunshot.rifle`.

`PerceptionStimulus` and `Observation` gain `Kind`. The tag says only what the sound was.
How a character reacts is the game's to decide, because a guard and a deaf brute differ over
one gunshot, and a friendly shot differs from a hostile one. No reaction is part of this plan,
in the engine or in a game.

The game reads kinds from the tick's `PerceptionFrame`. `ObservationMemory` keeps one
entry per subject, so a later footstep would overwrite a gunshot there.

How far enemies hear a thing stays on the stimulus and not in the sound definition. A
server would otherwise load every sound, and a sound mixed louder for the player would
quietly make enemies sharper.

### 11. Enemy hearing keeps its tuning

A stimulus still has a radius: how far it carries in open air. With acoustics it is heard
when `metres * 10^(loss_db / 20) <= radius * sensitivity`. In the open that is today's
rule, so the values Loss Function has stand.

### 12. The designer has the last word

- `acoustic.materials`: per surface tag, how much it absorbs and how much it stops.
- `AcousticVolume`: a box, with priority, that overrides ringing and echo inside it and
  adds or removes loss across its edge. Built as two components, `AcousticRoom` and `AcousticEdge`, on a sensor
  collider: each is there or not, so neither needs a switch for the half it does not use, and Kyusu already draws
  brushes and colliders that are sensors.
- `SoundBlocker` on anything that moves.

Kyusu answers two questions with the existing debug lines:

- **Why can I not hear this?** Pick a sound and a listener. See the route around, the
  line through, each loss with its cause, and whether a given enemy would hear it.
- **What does this sound like from here?** Hear any source or definition from the
  viewport camera, through the real mixer and the real bake.

## Limits

All *est.* Each gets a test at its boundary, a counter, and an entry in
`docs/audio/runtime.md`. Repeating failures use `RepeatedFailureLog`.

| Limit | Value | When exceeded |
| --- | --- | --- |
| Sounds mixed at once | 64 | the lowest priority goes silent, then the quietest; it keeps its place in time, and returns if room appears. Built |
| Sounds tracked | the sum of the buses' limits | a full bus refuses, or replaces the oldest of its least important |
| Music decoded ahead | 4 s, 2 tracks. Built | a short fade to silence, then resumes |
| Sounds asked again what is in their way | 16 a frame. Built | the rest go by their last answer, and are asked next |
| Nodes per zone | 8,192 | the cook fails and names the zone |
| Reach of one listener walk | 150 m or 1,024 nodes. Built | beyond it, only the straight line counts |
| Enemy hearing | 8 walks and 128 questions a tick, the loudest sounds first. Built | the rest use straight-line distance, and the scan reports `Partial` |
| Openings measured again | 32 a tick, 4 the first time. Built | the rest wait for the next tick, longest waiting first |

## Stages

One pull request each. Each is tested without a window or a sound device.

**Enemies know what they heard**

1. `Kind` on stimulus and observation. Built.

**A real mixer**

2. `AudioMixer`: pitch, pan, filter, click-free fades, limiter. Clips keep the rate they
   were made at; the mixer converts as it plays. Built.
3. `ThreadedMixer` and `AudioDevice` replace the stream per voice. A server holds no
   clip cache. Built.
4. Positioned sound, in two parts. `VoiceScheduler`: past 64 sounds, the least important play
   unheard. Built. Then `sound.definition`, listener and distance. Built.
5. Start, loop and end; sounds that follow an actor's own clock. Built. *The CTX sounds right* waits for
   its recordings.
6. Bus tree, category sliders, silence when unfocused, `mix.state` and speech over music. Built in two parts.
7. Underwater. Built: `submerged_mix` on a fluid volume. Muffled there, and wavering since stage 16.

**Music**

8. `music.track`, compressed clips, opening into loop, crossfade. Built ([music.md](../audio/music.md)).

**The world makes noise**

9. Surface tags on physics hits. Built ([rigid-bodies.md](../physics/rigid-bodies.md), "What it is made of").
10. Landings and footsteps by surface, and impact cues that know what was struck. Built
    ([footsteps-and-impacts.md](../audio/footsteps-and-impacts.md)).
11. Sounds the server starts reach every player once. Built ([responses.md](../gameplay/responses.md),
    "Authority and the network").

**Sound knows the level**

12. The bake: nodes, openings, wall loss. Kyusu draws them. Built ([acoustic-bake.md](../audio/acoustic-bake.md)).
    Cells are large in open air and small at surfaces, so a zone can be kilometres across.
13. `AcousticQuery` within and across zones ([acoustic-query.md](../audio/acoustic-query.md)), and then "Why
    can I not hear this?". Built: Kyusu's **Listen From Here** answers the second.
14. The player hears it: muffled through walls, arriving by doorways. Built
    ([sound-definitions.md](../audio/sound-definitions.md), "Behind walls").
15. `SoundBlocker` ([doors-and-curtains.md](../audio/doors-and-curtains.md)). Built. A door that moves every tick
    would keep others waiting for ever in entity order, so the longest waiting goes first. The bake found openings
    only at the ends of a long passage, so the cook now makes one wherever a flat blocker is placed.
16. Ringing and hallway echo, as the one effect a bus may have, in two parts. Ringing and echo: built
    ([ringing.md](../audio/ringing.md)). Then a `waver` in the pitch of what is under water
    ([mix-states.md](../audio/mix-states.md)), which is how requirement 4's distortion is met. Built.
17. `acoustic.materials` ([acoustic-materials.md](../audio/acoustic-materials.md)): built. Then acoustic volumes
    ([acoustic-volumes.md](../audio/acoustic-volumes.md)): built. Then hearing from the viewport: built, for
    placed sources. A definition by itself is heard by giving it to a placed source.
18. Through portals ("Sight and hearing through a link", the hearing half). Built: a world link
    is one more opening of the walk, whose far side is moved.
19. Enemies hear through the same query ([perception.md](perception.md), "What is in the way"), and Kyusu says how far a
    sound has to carry for a given enemy to hear it. Built. It was to be 16 walks a tick. Asking for each ear turned out
    to cost more than the walks, so that has a limit too, and there are 8 walks. They bound how many, not how
    long: [perception.md](perception.md) has the times.

Stages 9 to 11 do not wait for 8, and 12 does not wait for 9 except for surface tags,
where it treats everything as one material until they exist.

## Settled by the owner, 2026-12-21

- The mixer runs on the sound device's thread, under the rules in decision 1.
- Sources name a sound definition, and the scene form changes with no second path.
- Music comes before walls and echo.

Open: where the sound files come from. Loss Function has none. Stage 5 needs a CTX start,
loop and tail to be judged by ear; its tests do not.

## Checks every stage passes

- `docs/code-checks.md`: layering, the complexity ratchet, special cases, the function
  catalogue (duplicates), cognitive complexity. No new baseline entries.
- A cold reader with no context can follow it.
- `spatial/acoustic/` includes nothing from `audio/` or `perception/`, checked by the
  layering script.
- Stages 12 to 19: serial and parallel results are equal, in the bake and at run time.

Tests that must exist, because each names a way this goes wrong:

- A 5 cm wall inside one cell: a sound swept across it changes rooms exactly at the wall.
- A listener walking past a doorway: level and direction never jump.
- Two half-doors: both shut is shut, one open is half open.
- A brush-built door opens an opening.
- Releasing the CTX mid-loop starts the tail in the next block.
- A clip unloaded while playing is not freed until the mixer lets go.
- A server run opens no clip.

## Changes to formats and interfaces

- `AudioSource` names a sound definition, not a clip. Its scene form changes.
- A compressed clip format is added; `.sclip` keeps its form.
- Baked acoustics are a new cooked file per zone.
- Surface tags on materials and colliders change both forms.
- Module ABI rises where installed headers change.

The CubeDemo and AudioTest scenes migrate in stage 4.

## Superseded

`docs/audio/runtime.md` says occlusion is almost certainly never needed and that mixer
features have no customer. This plan is that customer. The document changes with the
stage that makes each statement false.

## Deferred

Entries go in `docs/deferred.md` when the stage beside them lands.

| What | Trigger |
| --- | --- |
| Headphone processing for above and below | playtesters on headphones cannot tell upstairs from downstairs after stage 14 |
| Ringing in three separate frequency bands | designers cannot make two rooms differ with length, dullness and echo |
| A moving blocker in open space | a level with large moving cover where shots plainly pass through |
| Pitch shift from speed, and delay by distance | fast vehicles or rockets that sound wrong without it |
| Reading music from disk in pieces | compressed tracks resident at once matter to the memory budget |

## Where the reviewers differ

- **Hallway echo.** The second reviewer would start with ringing alone and add a distinct
  echo later. The owner asked for hallway echo by name, and ringing alone does not make
  one, so stage 16 has a single echo as well.
- **Measuring a door.** The second reviewer would accept only simple shapes. Rays against
  the physics world cost more while a door moves and work for doors built from brushes.
- **The straight line through a shut door.** The second reviewer's rule counts wall only.
  Standing face to face with a shut door would then lose nothing, so the line also takes
  the loss of openings it crosses.

## Not yet verified

- Cost of the query and the bake on the target machine. The mixer alone, outside the engine,
  took 0.95 ms of every 10.67 ms for 64 filtered stereo voices on the development machine.
- How many nodes a real level gives, and whether 0.4 m cells are right.
- How much a compressed track weighs for the music this game will have.
