# Beams

A beam is a mesh stretched from a socket to where it is told it ends: a rail's
tracer, a held ray. It never traces for itself; whatever fired says where it
ends. Both verbs are cosmetic (`BeamOperations`, `beam/BeamVerbs.h`): each
machine that presents shows its own, from the cue presentation that names them,
and a machine that presents nothing answers `unavailable`.

| Verb | Shows |
|---|---|
| `vfx.beam {from, point, mesh, material, socket, offset, without_socket, width = 0.0625, seconds = 0.125, fade = 0, start_stays = false, draw_in = 0}` | a beam to a point for `seconds`, narrowing away over the last `fade` of them |
| `vfx.beam_hold {from, mesh, material, end_follows = point, point, end_target, range = 30, socket, offset, without_socket, width = 0.0625, end_effect, attack = 0, release = 0, bend = 0}` | a beam while held, widening over `attack` and narrowing over `release` once let go |

The mesh is one metre long along +Z, centred, and one metre across; the beam
scales its length to the distance and its width to `width`. It starts at
`from`'s socket, or its origin, `offset` metres from it in the socket's space,
and follows it as it is drawn, so a beam from a rifle's muzzle stays on the
muzzle however the rifle moves between ticks. A body with a `SocketStandIn`
(`docs/gameplay/attachments.md`) starts it at the view model's muzzle. A `from` with no
such socket shows no beam, unless `without_socket` says how many metres from its origin to start.

With `start_stays` it does not follow: both ends stay in the world where they were first drawn, as the line a shot
burned through the air does while the rifle that fired it moves on. Over the last `draw_in` seconds the start runs to the end,
slowly at first and then fast, so the line shrinks into what it struck. Two beams on one line with different `draw_in`
leave a bright core with a longer tail. Both last no longer than `seconds`.

A held beam's end follows `point`, the entity `end_target` where it is drawn,
or `aim`: `range` metres along the aim of `from`. `end_effect` is a particle
effect held at the end, following it. `vfx.beam_hold` declares an update step
(`SENCHA_UPDATES`): a cue presentation that holds it hands it new arguments when
what it reads of the ability's record changes, such as where the latest cue of its pulse was given, and the
beam moves its end, start, mesh or effect in place, with no restart of the beam
or of its end effect. Acquired again for the same holder, as a late joiner's or
a replay's first sight is, it changes in place too, so there is never a second
beam for one hold. It is held on `from` (`SENCHA_TARGET`): a client told of a held
beam (`docs/architecture/lasting-facts.md`) shows it once `from` is there.

With a `bend` a held beam is a curve: it leaves its start towards what `from` aims at now, `bend` of the way there, and
comes round to its end. It is for a beam whose end trails the aim, such as one that strikes along
`aim.turned_toward`: it lags as the player turns, and is straight once the aim is on its end, at any distance. The curve
is `CubicBezier::Bent` (`math/geometry/3d/CubicBezier.h`), drawn in `kBentBeamPieces` (8) straight pieces, fewer when it is
shorter than 0.8 m. It is only drawn so: what fired strikes along its own straight line. The two are furthest apart half
way, by `bend` / 2 of how far the aim is from the end there, so keep `bend` small where that would show. A client sees
another player's aim a little ahead of their muzzle, so their beam bends a little more than their own machine draws it.

## Where they are kept

`BeamState` is a World resource on every runtime World; beams are refused
(`unavailable`) unless attachments are installed, which only a machine that
presents does. Each beam is an empty attachment at its start, the mesh, or the eight of a bent one, mounted
on it with a `Span` (`docs/gameplay/spans.md`), and for an end effect an empty
attachment mounted on it too, placed each frame where the span is drawn to. All
three are attachments of `from`, so they go where it goes: into another
partition with it, and out with it. The beam owns them and ends them; the span
never does. The end effect is held by the end itself, so one beam ending never
ends another's effect, even for the same holder.
`PlaceBeams` runs each frame after attachments are placed and before spans are,
so all three are drawn where this frame draws them.

A beam ends when its time is up, when it is let go and its release has run,
when its holder or `from` is gone (a death, a zone unloading, a disconnect),
and with the attachments its holder held. At most `kMostBeams` (32) show at
once on one machine; a new one past that is refused (`queue_full`) and counted
in `Overflowed`.

A beam that passes a world link is drawn to the aperture,
not on through (`docs/deferred.md`, "A span through a world link"). A `from`
that is gone, or names nothing, makes nothing: `vfx.beam` is refused, and
`vfx.beam_hold` answers that what it is on is not here (`UnresolvedReference`),
which a presenter waits out.
