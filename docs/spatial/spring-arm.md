# Spring arm

A spring arm answers one question: something is held this far out, that way; where
does it end up? It sweeps what it holds along the way, stops it short of what is in
the way, takes it through a world link, and lets it back out smoothly. It has no
weight and moves nothing. Whoever asks puts something there.

Code: `engine/include/spatial/arm/SpringArm.h`. Tests: `test/spatial/SpringArmTests.cpp`.

## Asking

`SpringArm::Extend` takes the physics queries, the world's active links, the local
collision sets, a `SpringArmReach` and the seconds since the last answer.

| `SpringArmReach` | |
|---|---|
| `Origin`, `Direction`, `Length` | From where, which way (a unit vector) and how far |
| `Rotation` | How the end is turned at the origin |
| `Shape` | What is at the end: a point when absent |
| `Filter` | What may stop it |
| `Entry` | Which apertures it goes through (`LinkEntry`): a camera's is a line of sight |
| `ReturnTime` | Seconds in which it covers about two thirds of the way back out; zero for at once |

`SpringArmEnd` has the end's position and rotation in the space it lies in, the length
it has, what stopped it, and the link it passes. Everything about links and the walls
round them is the linked sweep's (`docs/zone/links.md`, "Queries through a link"). It
passes one link, as every query does.

## Its length

It shortens at once, or its end would be in a wall for a frame. What it lost comes back over
`ReturnTime`, the same whatever the frame rate. A longer or shorter `Length` asked for is taken at
once, so a game that zooms does its own easing. Only the length is smoothed. A place
smoothed in space would cut across the world as the arm starts or stops passing a link.

Whoever asks brings the clock. A camera asks each frame from where its subject is drawn.

## At an aperture

An end goes through once there is `RoomPastExit` (1 cm) for it past the plane. With a
wall closer behind the exit than that it stays on the near side. Once through it stays
through while there is any room at all, so a wall that comes and goes by millimetres
does not have it change sides.

## Who uses it

- The platformer's orbit camera (`docs/gameplay/camera.md`).
