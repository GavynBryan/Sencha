# Target aim

`TargetAim` is how well a deciding entity turns its look to its target. The look is what its
abilities fire along and what `AimFacing` turns its body to, so an enemy with this component
aims, and one without it does not turn at all.

Code: `engine/include/logic/decision/TargetAim.h`, `TargetAimSystem.h`.
Tests: `test/runtime/TargetAimTests.cpp`; the throw itself in `test/math_geometry/ThrowAngleTests.cpp`.

## Giving it to an enemy

Put `TargetAim` on the enemy's prefab, beside `AimOrigin` and its senses. It brings
`DecisionAgent` (`decision-agent.md`), which holds its target; `ObservationMemory`, which
holds where that was last seen; and `LookOrientation`, which it turns.

| Field | What it does |
|---|---|
| `turn_rate` | radians it turns in a second; Kyusu shows degrees |
| `error`, `error_settle_seconds` | how far off it aims at first sight, and how long the target must stay in view for that to be gone |
| `lead` | how much of the target's movement it allows for: 1 aims where the target will be, 0 where it is |
| `projectile` | the projectile it aims for. Its speed says how far to lead and its gravity how high to aim. Empty aims straight |
| `fire_delay_seconds` | time between the look being held and the shot leaving, led by as well |
| `held_by` | while the entity has this gameplay tag, or one beneath it, its look stays still |

An ability with a windup grants the `held_by` tag for its last moments, so a player who
moves then is missed. An ability that freezes its enemy grants it too: a game that stops
an enemy deciding has not stopped it aiming.

It turns in the entity's own time (`ActorTime`), so one that runs slow turns slowly, and one whose time is stopped
keeps its look with no tag at all.

## Where it looks

The first of these that applies:

1. The point a crossing between floors has fixed its line to.
2. Its target, from memory: where it will be when the shot lands, walked forward along
   the ground and stopped at walls and ledges (`physics/MotionPrediction.h`), plus the
   error it still has.
3. The way it is moving.
4. Where it already looks.

Before any of them it faces the way it was placed. A placed character waits for its mover
to bind, since until then its own rotation is not the way it faces.

A target beyond a falling projectile's reach gets the throw that goes furthest that way.

Everything is worked out in the entity's own gravity, as `LookOrientation` is
(`docs/physics/rigid-bodies.md`, "An entity's own gravity"), and the target's motion in the
target's.

## Running it

The game calls `RegisterTargetAim(schedule, logging)` after `RegisterPhysics`, in a
game that registers perception too, and orders the
system that runs `DecisionAgents` before `TargetAimSystem`, so a look turns to the target chosen
that tick. It runs on the authority only. The cost is one ground walk (at most eight casts)
per aiming enemy a tick, and nothing for one whose target stands still. A `projectile` that is
not a projectile prefab logs one warning and is aimed straight.
