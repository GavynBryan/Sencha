# Splines

A `Spline` (`spline/Spline.h`) is a curve through knots, in its entity's own frame. Move or turn the entity and the curve goes with
it. What it is for, and what comes next, is in `docs/plans/splines.md`.

```json
"Spline": { "closed": true, "knots": [
  { "position": [0, 0, 0],    "leave": [0, 0, -4] },
  { "position": [10, 2, -10], "arrive": [-4, 0, 0], "leave": [4, 0, 0], "roll": 30 },
  { "position": [20, 0, 0] } ] }
```

| Member | Meaning | Left out |
|---|---|---|
| `position` | where the curve passes, in metres from the entity | refused |
| `arrive`, `leave` | its handles, from the knot: the curve comes in from one and goes out towards the other | straight towards the knot on that side |
| `roll` | degrees it is turned about its way, clockwise seen along it | level |
| `closed` | the last knot joins the first | open |

## Reading one

`SplineCurveOf(world, entity)` is the curve, a `CubicSpline`: `At(metres)` gives the place, the way and the up there, and
`Length()` how far it goes. A metre along it is a metre wherever it is. The answer is in the entity's own frame.

The pointer is good until that spline is set again or its entity goes. Ask each tick and keep the distance, not the pointer.

## Changing one

`SetSpline` replaces the knots and makes the curve again. Writing the component's row does neither. Nothing sends a change to
clients: a spline is the same everywhere because the level says it.

Kyusu's Spline tool draws one and its points are dragged where they stand (`docs/editor/level-design.md`, "Splines"). Its rows list
the same values, with verbs to add, move and remove points.

## Following one

A `SplineFollower` (`spline/SplineFollower.h`) moves its entity along a spline: a lift, a tram, a lamp on patrol. Give a
platform a Collider and a **Kinematic** Rigid Body, and it carries who stands on it and pushes what it meets
(`docs/physics/rigid-bodies.md`, "Kinematic bodies"). Nothing stops it.

```json
"SplineFollower": { "spline": "00000000000000a1", "speed": 3, "acceleration": 2, "at_end": "turn_back", "facing": "along" }
```

| Member | Meaning | Left out |
|---|---|---|
| `spline` | the entity whose spline it travels | it stays where it is |
| `speed` | metres a second, whatever scale the spline's entity has | 2 |
| `acceleration` | metres a second gained or lost each second; zero is at once | 3 |
| `at_end` | `stop`, `turn_back`, or `start_again` from the other end. A closed spline is gone round whatever this says | `turn_back` |
| `facing` | `own`, turned as it was placed, or `along`, its front the way the spline goes and banked with its roll | `own` |
| `distance` | metres along the spline in the spline's own frame: where it starts, and then where it is | 0 |
| `backwards` | goes towards the first point | no |
| `moving` | off, it brakes and stands until it is started or sent to a stop | yes |

It brakes in time to stand still exactly at the end. Code may write any of these while it runs. A new `distance` moves it there in
one tick, which flings its riders; set `PutOn` to zero as well and it is placed there. It is placed, not moved, when play starts,
when it is given another spline or its spline is changed or placed elsewhere, and when it starts again from the other end. Who
stood on it is left behind, so a spline that is set again every tick carries nobody. A follower that goes through a portal together
with its spline is placed once more on the next tick.

`SplineFollowSystem` moves it in the fixed step, before the physics step. A spline that moves takes it along, and one carried by
another follower may be a tick late. One attached to the
follower itself is not followed. While its spline is not loaded it stands still, and then goes on from the same distance. A save
keeps its distance and its speed, the stop it is on its way to and what is left of a wait.

One that brakes on its way down harder than gravity leaves its riders in the air. One that faces along a spline turns all at once
at a sharp corner, which flings them: round the corner with the point's handles. Kyusu warns of that, and of a follower that would
not move.

**In a session** the host moves it and sends clients its pose, as it does a crate's (`docs/physics/rigid-bodies.md`, "Bodies on a
client"). A client shows it a little behind the host. A client's own player on a moving one is corrected again and again and does not ride
smoothly yet (`docs/deferred.md`, "A client's own player on moving ground"). A follower that is part of a prefab spawned during
play moves on the host alone, since only a prefab's root can be sent: place it in the level, or make it the root.

## Stops

`SplineStops` (`spline/SplineStops.h`), on the spline's own entity, names places on it: the floors of a lift, the stations of a
tram. Any number of followers can use them.

```json
"SplineStops": { "stops": [{ "key": "ground", "position": [0, 0, 0] }, { "key": "roof", "position": [0, 12, 0], "wait": 4 }] }
```

A stop is where the curve passes nearest `position`, which is in the spline's own frame; the first such place if there are two.
Changing the curve leaves a stop beside the point it was given, and not at the distance it had. `wait` is how many seconds a
follower on its own way stands there. At zero, or with none, it passes by, but can still be sent there. A placed prefab changes
one stop by its key and keeps the others.

What a switch, a response or a graph says to a follower, and hears from it:

| | What |
|---|---|
| `spline.go_to_stop` | sends it to one stop, past any other, and there it stays. An open spline it travels straight there; round a closed one it goes on the way it was going |
| `spline.start` | lets it go its own way, `backwards` or not |
| `spline.halt` | brakes it where it is |
| `spline.arrived` | announced at the follower when it comes to stand at a stop, or at an end. It names the stop |
| `spline.is_at_stop` | whether it stands at a stop, which a condition asks to tell one floor from another |
| `spline.distance` | how far along it is |

A lift that waits to be called has `moving` off. Called back on its way, it brakes, turns and comes back. Sent where it stands
already, it arrives at once, so a graph that waits for it does not wait for ever. One that comes upon a stop too fast to brake for it
(it was started just before, or the stop was moved) passes it by; one sent there turns back for it, or goes once more round. If the
stop it was sent to is gone, it brakes and waits for a stop of that name. Two stops at one place are one to whoever waits there, and
Kyusu warns of them.

On a spline scaled more one way than another, a follower counts on the shortest its metres are anywhere. It never comes upon a stop
too fast, and brakes more gently where they are longer.

`TravelRoute` and `TravelToStop` (`spline/SplineJourney.h`) decide all of this from plain values. Where a stop is along the curve is
looked up again only once either changes (`SplineStopStore::PlacesOf`), and a follower looks at each stop of its spline every tick.
In a session the host runs them: on a client the questions answer what the level said.

## Where it is kept

The row holds a handle to its knots in `SplineStore`, a World resource (`docs/ecs/row-lists.md`), which also keeps the curve through
them for each entity. Both go with the component, the entity or the zone. A curve costs about a kilobyte a knot. There is no most
to how many knots a spline has. A knot's place and handles reach at most a million metres along each axis, and its roll a million
degrees (`kSplineKnotReach`): a scene with one past that does not load, and Kyusu refuses it.

A placed prefab that changes the knots replaces them all; one that only changes `closed` keeps them.
