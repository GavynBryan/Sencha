# Spans

A `Span` (`span/Span.h`) is a mesh stretched between two ends each frame: a
contact line from its tip back to its thrower, a beam from a muzzle to what it
struck. Its mesh spans `mesh_length` metres along +Z, centred on its origin;
placing it scales that length to the distance between the ends and leaves its
width alone.

Where it runs is `SpanEnds`, set by whatever owns the entity. Each end is one of:

| Anchor | The end is |
|---|---|
| `Point` | a point in the world |
| `Entity` | a point in an entity's own frame, where that entity is drawn |
| `Aim` | a point right, up and forward of an entity's aim origin (`AimPointOf`), carried onto where that entity is drawn |

`PlaceSpans` runs once a frame, after attachments are placed and before the
presentation sweep, so a span is drawn where its ends are drawn that same frame,
with nothing a frame behind. It reads poses as they are drawn
(`PresentationPoseOf`), including a body still turning upright after a tilted
link. A span with a parent is placed in its parent's drawn frame; one without is
placed in the world.

A span never ends its entity: whatever made it does (a contact line, the beam
pool). A span whose end is not set, is fixed to an entity that is gone, or is
shorter than 5 cm is hidden -- its length scaled to nothing -- and is drawn
again once its ends are back. A span with no `SpanEnds` is left where it was
authored.

Its ends are straight: a span does not pass through a world link. One whose
ends lie either side of an aperture's front is drawn to the aperture and no
further (`SpanReachBeforeLinks`), whatever made it, so it never runs on through
the wall behind; nothing of it is drawn on the far side (`docs/deferred.md`, "A
span through a world link").
