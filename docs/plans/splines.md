# Splines

Date: 2027-01-01. Status: tickets 1 to 5 are built, but for a client's own player on a moving platform (`docs/deferred.md`).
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
- **Distance** is kept as a double at 32 stations between each two knots, and the place between two stations is searched for. So the
  length of a track costs no accuracy; how far it lies from its own origin does, as for any position held in floats.
- **Up** is level at every knot, turned by the knot's roll, and carried between knots by the least turn. What is left over is
  eased in between the two. So a ramp that climbs as it turns stays level from side to side, and a closed curve meets itself.
- **Upside down** counts as level too, when that is how the curve comes to the knot. So a loop keeps its up to the inside with no
  roll given, and a knot's roll is counted from there. A track that bends up and back over itself, like a C, ends upside down by
  the same rule; a platform on it keeps its own facing, or its upper knots are rolled half a turn.
- **Roll** is turned exactly, however many turns. A closed curve takes the shorter way from its last knot back to its first, so a
  barrel roll belongs between two others. Two knots on one place with different rolls turn it there at once.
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

The knots are in the entity's own frame, so a spline is moved, turned and instanced as anything else is. They are written only
through the store, which is how it knows to compile the curve again.

A prefab placed with a changed curve replaces the whole list. Merging two lists of knots gives a curve nobody drew.

**Stops are not part of the knots.** They are a keyed list on a component of their own, each a name and a point in the spline's
frame; the stop is where the curve passes nearest, and the first such place if there are two. So adding or dragging a knot moves no stop along, a placed prefab can change
one stop, and ticket 5 opens neither the knots' form nor the knot tool.

**What travels it is `SplineFollower`**: which spline (a `PersistableRef`, kept through saves, prefabs and zones), how far along, how fast, and what to do at an end. A fixed-step system
moves it before physics and writes its transform. It is a kinematic body, so riders are already carried
(`docs/physics/rigid-bodies.md`, "Kinematic bodies"). Putting it somewhere else at once goes through `PlaceEntity`, or the riders
would be flung.

**Its distance is kept, not worked out from a start tick.** A save holds no absolute tick, a zone with nobody in it does not
run, and a switch can stop it anywhere. The host moves it and its pose is sent, as a dynamic body's is; a client shows it a
little late and its riders are carried there (`SharedMotion`). A client's zones
do run gameplay, so the system moves only what is simulated here (`IsSimulatedHere`).

**It is not stopped by what is in its way.** A kinematic body pushes what it meets. One that gives way is ticket 7.

**Tracks end at an opening.** A spline lives in one space, as a joint does. Kyusu warns about one that passes through an
opening. One that carries on through it waits for a level that wants it.

## Tickets

Each is useful by itself, and adds to the one before without opening it again.

| | What | Done when |
|---|---|---|
| 1 | `CubicSpline` | even speed, level, closed, rolled, straight up, no length and kilometres are tested |
| 2 | The `Spline` component, its store and its scene form ([splines.md](../gameplay/splines.md)) | it survives a cook, a prefab, a save and a zone leaving |
| 3 | Kyusu: draw, drag, roll, add and remove knots | every edit is undone, snaps to the grid and can be abandoned |
| 4 | `SplineFollower`, and its pose sent to clients | a platform carries a rider round a bend, alone and in a session of two (the client's own player is 4b) |
| 4b | A client's own player on moving ground | two programs: riding a lift and a turning platform, a client is corrected by less than a centimetre |
| 5 | Stops with names, verbs, events and questions | a switch sends a lift to a floor and a graph hears it arrive |
| 6 | Prefabs repeated along a spline in Kyusu | changing the curve lays them out again in one undo |
| 7 | A follower that gives way: a dynamic body held to the track by a limited force | a crate under it stops it, and it goes on once the crate is gone |
| 8 | A brush swept along a spline | a corridor and a pipe with closed, textured, collidable sides |

Bent beams, camera rails and navigation links can each take a `CubicSpline` later with no change to it.

A straight lift or a turning door needs none of this: a slider or a hinge with a motor does it today
(`docs/physics/rigid-bodies.md`).

## Limits

- Knots: no count is fixed. One follower costs one search and a handful of curve evaluations a tick, whatever the length.
  A thousand on one spline take 15 ms a tick in a Debug build, on one of 4 knots and on one of 400. No optimised build was measured.
- A platform that brakes downward harder than gravity leaves its riders in the air. The default acceleration stays below it.
- A sharp corner turns a follower that faces its way in one tick, which flings its riders. Kyusu warns of one where
  a follower faces along it; a follower can keep its own facing.

## What the reviewer said

| Finding | What became of it |
|---|---|
| `Path` already means files, scene elements and navigation | renamed: `CubicSpline`, `Spline`, `SplineFollower` |
| Knots belong in a `ListPool`, not in rows, entities or an asset | taken |
| A start tick breaks saves, sleeping zones and pausing | taken: distance is kept |
| On a client nothing would move it: its zones run no gameplay, and kinematic bodies are not sent | half right, and in ticket 4: kinematic bodies are not sent, but a client's zones do run gameplay (`NetZoneStreaming`), so the system must leave them to the host |
| A kinematic body cannot be blocked | taken: said plainly, and ticket 7 |
| A closed curve carried by least turns does not meet itself | met by levelling at every knot, rather than by spreading the error along the whole curve, which would leave a climbing bend tipped over |
| Repeat prefabs along a curve before platforms | not taken: platforms come first, as the owner named them first and a track can be seen working |
| One that goes through an opening | refused for now, as above |
| From the review of ticket 1: a loop turned left or right by how its numbers rounded | a knot reached upside down stays so, and half a turn always goes one way |
| From the same: where a stop lives would open the knots again | stops are a list of their own |
