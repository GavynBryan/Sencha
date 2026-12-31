# Footsteps, landings and impacts by surface

A character's steps and landings, and whatever a shot strikes, are presented with a cue. A `cue.presentation` asset says what
each cue sounds and looks like, and may say it for each kind of surface: a clang on metal, a thud on wood.

## What a surface is made of

A material's `surface` says what the brushes and meshes wearing it are made of, and a collider's `surface` says it for a
body. Both are gameplay tags a project declares, such as `Surface.Metal` and `Surface.Metal.Grate`
([rigid-bodies.md](../physics/rigid-bodies.md), "What it is made of"). A level has to be cooked again to pick up a material's
`surface`.

## One cue, a row for each surface

```json
{
  "type": "cue.presentation",
  "version": 1,
  "data": {
    "cues": [
      {
        "key": "step",
        "cue": "cue.step",
        "by_surface": [
          {
            "surface": "Surface.Metal",
            "once": [
              {
                "verb": "audio.play",
                "arguments": {
                  "sound": { "data": "asset://sounds/step_metal.sdata" },
                  "point": { "port": "point" },
                  "gain": { "port": "strength" }
                }
              }
            ]
          },
          {
            "once": [
              {
                "verb": "audio.play",
                "arguments": {
                  "sound": { "data": "asset://sounds/step_stone.sdata" },
                  "point": { "port": "point" },
                  "gain": { "port": "strength" }
                }
              }
            ]
          }
        ]
      }
    ]
  }
}
```

In each entry the first row that answers to the surface runs, and no other. If several assets present the cue, each
chooses its own row. A row answers to its own tag and to the tags under it, so `Surface.Metal` also answers for
`Surface.Metal.Grate`: put the grate's own row above it. A row with no `surface` answers for everything else, and comes
last. An asset with a row that one above it always answers before is refused. With no such last row, a surface no row names is
silent. Whatever is in the cue's own `once` runs as well, on every surface.

Give each surface's sound several recordings ([sound-definitions.md](sound-definitions.md)), or every step is the same
one.

## Steps and landings

Add `Footfalls` to a character and name its cues. Any may be left out.

| Member | Meaning | Left out |
| --- | --- | --- |
| `step_cue` | Presented at each step. | steps are not presented |
| `full_step_speed` | Metres per second at which a step's `strength` is 1; slower steps are weaker. | 6 |
| `land_cue` | Presented where it lands. | landings are not presented |
| `least_land_speed` | Metres per second into the ground below which coming down is no landing. | 2 |
| `full_land_speed` | Metres per second into the ground at which a landing's `strength` is 1. | 12 |
| `hard_land_cue` | Presented in place of `land_cue` when it lands hard. | every landing is `land_cue` |
| `hard_land_speed` | Metres per second into the ground from which a landing is hard. | 8 |
| `jump_cue` | Presented where it jumps from. A jump an action overrode is none. | jumps are not presented |

Less than a tenth of a second off the ground is never a landing, whatever the speed, so running over a bump is not. In ordinary
gravity a fall of one metre lands at about 4.4 metres per second, two at 6.3 and four at 8.9.

Steps are counted by distance, so the movement profile must have a `stride_length`
([movement.md](../gameplay/movement.md#footfalls)). With none there are landings and no steps.

## Impacts

A projectile's `impact_cue` and an ability's `cue` at a hit need only their
`by_surface` rows: the machine presenting one looks for the surface where it happened. A surface that has gone by then, and a character's body, which is made of nothing in particular, are
answered by the row with no `surface`.

A row can leave a mark as well, a hole in stone and a dent in metal, with `decal.place`
([decals.md](../renderer/decals.md#marks-from-play)).

## What is not there yet

A player hears their own steps, and those of every character their machine simulates. A client does not hear other players,
or enemies the server runs ([deferred.md](../deferred.md), "Strides of characters a machine does not simulate").
