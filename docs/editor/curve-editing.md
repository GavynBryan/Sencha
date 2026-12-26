# Curves authored as keys

Some data is a curve over a unit span written as keys: a particle's size,
opacity and colour over its life today. The editor edits every such curve one
way, split in two so the math tests without a window.

## The math: `curves/KeyedCurve`

`editor/common/src/curves/KeyedCurve.h` holds plain values: `CurveKey` (a place
and a value), `ColorStop` (a place and a linear colour) and `CurveFrame` (the
window rectangle a curve is drawn in and the values it spans bottom to top).

- A window point maps to a place and a value, held to the span and the frame
  (`CurveKeyAt`), and back (`CurvePointOf`).
- A press finds the nearest key within a radius (`CurveKeyNear`); a stop is found
  by where along the band it sits (`ColorStopNear`).
- `InsertKey` puts a key in order and refuses one off the span, one within
  `kCurveKeyGap` of another, or one past the curve's capacity, and says where
  it went, so an owner inserts its stored key at that place
  (`InsertDataArrayElement`). `IsRemovableKey` refuses a curve's last key, and
  the owner removes the stored key (`DeleteDataArrayElement`). `MoveKey` and `MoveCurveKey` hold a dragged key
  between its neighbours, `kCurveKeyGap` clear of each, and on the span, and a
  value to the frame, so a drag can never reorder keys or put two at one place.

What a curve evaluates to between its keys is its owner's: the math never
interpolates. An owner draws its curve from the evaluation its runtime uses, so a
view cannot disagree with what plays (for particles, the baked lifetime table,
`docs/editor/particle-workspace.md`, "Curves").

## The presentation: `presenters/CurveLanes`

`CurveLanes` stacks curves on a content surface (`editor/ui/curve_lanes.rml`):
a scalar curve's values as a line across its frame, a colour curve's colours as a
band, and each curve's keys as dots, the picked one marked. It is display only;
the workspace takes the pointer, maps it with the math above, and edits its
document through its own begin, preview, commit and cancel.

## Next consumers

Looked at for this shape: `math/ResponseCurve.h` (a parametric response, not
keys: a lane could draw it, with its low and high as the only handles),
`presentation/EffectTiming.h`'s `EffectEnvelope` (attack, hold and release
durations, not keys), and the UI's gradient decorator (`engine/src/ui/rml/RmlGradient`),
whose stops are a `ColorStop` list. A new keyed curve adds its owner's reading
and writing of its keys and its evaluation; the math and the lanes take it as
they are.
