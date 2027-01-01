# Boxes and arrows

Some things are read as boxes with labelled arrows between them: the states of a
logic graph, the steps inside one, the states of an enemy. One map shows them all.
It knows boxes, arrows and a pointer, and nothing of what they stand for.

It is split so that everything but the last part tests without a window.

| Part | What it holds |
|---|---|
| `map/BoxMap` | What to show, in plain values: `MapBox` and `MapArrow`, each with its owner's key |
| `map/BoxMapLayout` | Where everything is, in map units: boxes (`BoxColumns`), then arrows (`RouteArrows`, of the shapes in `ArrowRoute`), then labels (`ArrowLabels`) |
| `map/MapView` | Which part is seen, and how large: map units to window pixels and back |
| `map/BoxMapPointer` | A press through to its release, and what it asks for |
| `map/BoxMapCanvas` | These together, on a rectangle of the window |
| `map/MapDrawing`, `presenters/MapSurface` | A picture in window pixels, and the document that shows it |
| `presenters/BoxMapPane` | A canvas and its surface as one workspace's content |

## Using it

A workspace holds a `BoxMapPane`. Every frame it says what is shown by numbers of its own (`Subject`):
another place is framed whole, and the map is asked for again when the map or its marks move on. It
hands the pane its platform events. When a gesture is finished the pane answers with what it asks for
(`MapAsk`), and the workspace does that as one command, or refuses. **The map changes nothing
itself:** a box that was dragged goes back where it was unless its owner puts it there.

`map/BoxNotes` writes what boxes of a document's map have in common: a title that wraps, and what is
wrong with the element or inside it.

Boxes and arrows are named by key. A gesture holds keys, never places in a list, so a
map that changes under a held pointer cannot move the wrong box.

## Where boxes go

A box without a place of its own is put a column after the first box that leads to it,
in the order of the arrows. The first box of the map starts the first group, and each
later one no group has reached starts another below, so the owner's order says what is
read first.
The columns are worked out as if no box had been put by hand, so putting one moves no
other. Boxes are placed and moved in steps of 10 units, and a box drawn at a scale of
one is 200 pixels wide with 11-pixel text.

An arrow leaves from an **outlet**, a named place on a box's right side, and curves into
the left of the other. One without an outlet runs straight from edge to edge, beside any
other between the same two boxes; one back to its own box is a loop on top, or goes round the
box when it leaves from an outlet. However many join the same two boxes, no two lie on each
other: they move closer together. Only two from the same outlet to the same box do.

A straight arrow with other boxes on its way goes around them instead: over or under between
boxes side by side, left or right between one over another, on whichever side it is nearer
clear of every box and of those that went around before it. Where its way out of or into a
box is blocked on both sides, or eight levels on each were not clear, it goes straight through.
One from an outlet keeps its curve.

A label is written on up to four lines of 200 units. Its words are wrapped
(`text/WrapWords`) by widths no letter exceeds, since text is measured only when it is drawn;
a longer word is broken, a number stays with its units,
and a label with no room for all of it ends in an ellipsis. The
labels of arrows that join the same two boxes are stacked. A stack lies on its arrows where they run
together and it is clear of every box and of the stacks before it, as near as that is to two fifths
of the way, or clear of the boxes alone. Where only an earlier stack is in the way it is slid a
quarter of its height up or down, and a single label is put
along the left or the right of its arrow. Where its arrows never run together in a clear place, as when
one goes over a box and the other under it, it is split between those that are apart at two fifths of
the way, or into single labels if none are.
Room is made for labels where their arrows first leave a column or a row, so only boxes put by hand
can leave a stack none; it then lies over them in one piece, and a press there is the box's.

The canvas is given its whole ground and the part of it nothing else lies over
(`MapGround`). It draws and listens on all of it, and frames the map, or brings a box
into view, in the clear part. A framed map is framed again when the clear part changes,
until someone pans or zooms.

## What the hands do

| | |
|---|---|
| Click | Select; with Ctrl or Shift, turn on or off. An arrow's label is part of it where it lies on no box, and where arrows meet the selected one is taken |
| Double click on a box or an arrow | Open it, whatever that is to its owner; two clicks on different things are two clicks |
| Drag a box | Move it, with the others when it is selected |
| Drag from an outlet | Draw an arrow: to a box, or to the ground, which the owner may take as a new box |
| Drag an arrow's end | Lead it elsewhere; on the ground, to nothing; let go where it was, nothing changes |
| Drag over the ground | Select the boxes it touches; arrows are clicked |
| Middle or right drag | Pan |
| Wheel | Zoom about the pointer, from a quarter to twice the size |

Escape, or the window losing focus, ends any of them with nothing asked for. While
something is held no key reaches anything else.

## What is drawn

Only what lies on the ground is drawn, and text that would be under 5 pixels is left
out; on a finer display that is as many more of its pixels. Arrow heads are 10 pixels
long, and all shrink together once 14 units, the shortest end of a loop, have no room
for that. A framed map keeps its text at 9 pixels or more, and one too large for that is
seen from its beginning. The box under the pointer and the selected ones look different,
and a selected arrow's label is lit with it.

A map is laid out again when it is shown and while boxes are dragged. Placing the boxes takes
time in proportion to boxes and arrows. Each arrow and each label is then held against every
box, a label also against the labels before it, and one whose usual place is taken tries up to
450 more along its arrow and beside it, against what is near it.

`MapSurface` takes a `MapDrawing`, not a `BoxMap`: plates and text, lines over those,
and marks over the lines, each in one of five tones. Kyusu's world map is drawn by it
too (`level_editor/src/workspace/WorldMapDrawing`), from zones at their footprint, and is seen
through the same `MapView`; its zones are not a `BoxMap`, and it has its own pointer.
