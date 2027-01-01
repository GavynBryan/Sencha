# Splines

Date: 2027-01-01. Status: ticket 1 is built.
Scope: curves a designer draws in a level, things laid out along them, and platforms that travel them.

Written with a second reviewer, whose findings and what became of each are at the end.

## What a player and a designer get

1. A designer draws a curve in Kyusu: clicks to place its points, drags them and their handles, and rolls them to bank it.
2. A lamp, a post or a piece of track is repeated along it, by spacing or by count, and follows when the curve is changed.
3. A platform travels it at a steady speed, speeds up and brakes, waits at stops, and turns back or goes round at the end.
4. Players stand on it and are carried, alone or in a session.
5. A switch, a trigger or a Kairo graph sends it, stops it and hears it arrive.
6. A brush is swept along it, for a corridor, a pipe or a rail.

## The curve

`CubicSpline` (`math/geometry/3d/CubicSpline.h`) joins knots with cubic Beziers and is measured in metres along it, so what
travels it goes at the speed it is given. It knows no entity and no world.

- **Handles** are offsets from their knot. One of no length is a third of the way to the next knot, so knots with no handles are
  joined by straight lines and a corner is simply two handles that disagree.
- **Distance** is kept as a double at 32 stations in each segment, and the place between two is found by correcting twice. So the
  length of a track costs no accuracy; how far it lies from its own origin does, as for any position held in floats.
- **Up** is level at every knot, turned by the knot's roll, and carried between knots by the least turn. What is left over is
  eased in between the two. So a ramp that climbs as it turns stays level from side to side, and a closed curve meets itself.
- **Straight up**, within ten degrees, level means nothing: there it keeps the up it came with. A curve that starts so takes its
  own forward axis for up, and the first knot's roll turns it.
- Level is the curve's own +Y. A curve in a room that stands on its side is turned with the room and needs nothing more. It
  never reads gravity.

## In the world

**The knots are a list on a component.** `Spline` holds a handle to a `ListPool` list (`docs/ecs/row-lists.md`), as entity slots
and equipment do. Its compiled `CubicSpline` is made once in a World resource and read by everything that follows it. Both go
with the entity, so a zone that leaves takes them along.

| Way | Why not |
|---|---|
| A fixed array on the component | every spline pays for the longest one, and there is a longest one |
| An entity for each knot | a knot is not a thing in the world; it would need a transform, an identity and rules for when it is orphaned |
| A data asset | a track belongs to its room, and every variant would be a file |

A prefab placed with a changed curve replaces the whole list. Merging two lists of knots gives a curve nobody drew.

**What travels it is `SplineFollower`**: which spline, how far along, how fast, and what to do at an end. A fixed-step system
moves it before physics and writes its transform. It is a kinematic body, so riders are already carried
(`docs/physics/rigid-bodies.md`, "Kinematic bodies"). Putting it somewhere else at once goes through `PlaceEntity`, or the riders
would be flung.

**Its distance is kept, not worked out from a start tick.** A save holds no absolute tick, a zone with nobody in it does not
run, and a switch can stop it anywhere. The host moves it and its pose is sent, as a dynamic body's is; a client shows it a
little late and its riders are carried there. Kinematic bodies are not sent today, so this is part of ticket 4.

**It is not stopped by what is in its way.** A kinematic body pushes what it meets. One that gives way is ticket 7.

**Tracks end at an opening.** A spline lives in one space, as a joint does. Kyusu warns about one that passes through an
opening. One that carries on through it waits for a level that wants it.

## Tickets

Each is useful by itself, and adds to the one before without opening it again.

| | What | Done when |
|---|---|---|
| 1 | `CubicSpline` | even speed, level, closed, rolled, straight up, no length and kilometres are tested |
| 2 | The `Spline` component, its store and its scene form | it survives a cook, a prefab, a save and a zone leaving |
| 3 | Kyusu: draw, drag, roll, add and remove knots | every edit is undone, snaps to the grid and can be abandoned |
| 4 | `SplineFollower`, and its pose sent to clients | a platform carries a rider round a bend, alone and in a session of two |
| 5 | Stops with names, verbs, events and questions | a switch sends a lift to a floor and a graph hears it arrive |
| 6 | Prefabs repeated along a spline in Kyusu | changing the curve lays them out again in one undo |
| 7 | A follower that gives way: a dynamic body held to the track by a limited force | a crate under it stops it, and it goes on once the crate is gone |
| 8 | A brush swept along a spline | a corridor and a pipe with closed, textured, collidable sides |

Bent beams, camera rails and navigation links can each take a `CubicSpline` later with no change to it.

A straight lift or a turning door needs none of this: a slider or a hinge with a motor does it today
(`docs/physics/rigid-bodies.md`).

## Limits

- Knots: no count is fixed. One follower costs one search and a handful of curve evaluations a tick, whatever the length.
  Measured in ticket 4 with a thousand followers on one spline.
- A platform that brakes downward harder than gravity leaves its riders in the air. The default acceleration stays below it.
- A sharp corner turns a follower that faces its way in one tick, which flings its riders. Kyusu warns; a follower can keep its
  own facing.

## What the reviewer said

| Finding | What became of it |
|---|---|
| `Path` already means files, scene elements and navigation | renamed: `CubicSpline`, `Spline`, `SplineFollower` |
| Knots belong in a `ListPool`, not in rows, entities or an asset | taken |
| A start tick breaks saves, sleeping zones and pausing | taken: distance is kept |
| On a client nothing would move it: its zones run no gameplay, and kinematic bodies are not sent | taken, in ticket 4 |
| A kinematic body cannot be blocked | taken: said plainly, and ticket 7 |
| A closed curve carried by least turns does not meet itself | met by levelling at every knot, rather than by spreading the error along the whole curve, which would leave a climbing bend tipped over |
| Repeat prefabs along a curve before platforms | not taken: platforms come first, as the owner named them first and a track can be seen working |
| One that goes through an opening | refused for now, as above |
