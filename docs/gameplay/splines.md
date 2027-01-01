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

## Where it is kept

The row holds a handle to its knots in `SplineStore`, a World resource (`docs/ecs/row-lists.md`), which also keeps the curve through
them for each entity. Both go with the component, the entity or the zone. A curve costs about a kilobyte a knot. There is no most
to how many knots a spline has. A knot's place and handles reach at most a million metres along each axis, and its roll a million
degrees (`kSplineKnotReach`): a scene with one past that does not load, and Kyusu refuses it.

A placed prefab that changes the knots replaces them all; one that only changes `closed` keeps them.
