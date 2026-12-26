# Contact lines

A contact line is a straight line from an entity out to a tip, that strikes
characters touching it: a harpoon's chain, a whip, a tripwire thrown across a
gap. It is the thrower's, not a thing flying on its own. A projectile only finds
what the tip meets on the way out; the line owns the tip from then on.

| Piece | Owns |
|---|---|
| `ContactLine` (`line/ContactLine.h`) | how far it strikes, what a strike does, how fast it comes home, authored on a prefab root |
| `Span` (`docs/gameplay/spans.md`) | a mesh of that prefab stretched along the line each frame |
| `ContactLineState` | the authority's working state: tip, stage, what it has struck |
| `ContactLineSystem` (`line/ContactLineSystem.h`) | throwing, the stages, strikes, cuts, and the verbs and queries below |

## Authoring one

A line is two prefabs named by whatever throws it: a line prefab whose root
carries `ContactLine`, with whatever draws it beneath the root, and an ordinary
projectile prefab that carries no mesh. The root stands at the tip, facing out
along the line, so a barb is a child placed just behind the origin. A child with a
`Span` is run from the tip back to where the thrower aims from, its offset
included: its mesh spans `mesh_length` metres along +Z, centred. The line owns
it and ends it with the prefab.

| Field | Meaning |
|---|---|
| `radius` | metres around the line that strike a character |
| `effect`, `kind` | the effect a strike applies, and the tag its `projectile.hit` carries |
| `ignores` | a tag whose carriers it never strikes |
| `max_length` | metres the throw goes before it ends |
| `rehit_seconds` | how long a struck character must stay off the line to be struck again; zero, never |
| `leash_slack`, `leash_speed` | how far past where it stood the thrower may stray from a line left stuck, and how fast it is drawn back |
| `anchor_seconds` | how long the tip stays stuck before it comes away by itself |
| `retract_speed` | how fast the tip comes home; zero ends the line at once |
| `anchor_cue`, `cut_cue` | cues appended to the thrower's log where it sticks and where it is cut |

## Stages

| Stage | The tip | The line strikes |
|---|---|---|
| Extending | follows the projectile | everything but the last metre behind the tip |
| Anchored | stays where the projectile met level geometry | its whole length |
| Retracting | moves home at `retract_speed` | nothing |

The tip falls the way its thrower does, if its projectile falls at all (`projectiles.md`, "Which way it falls").
The projectile's stop says which comes next (`ProjectileStops`, written by
`ProjectileSystem` each tick). Level geometry anchors the line: a body nothing
moves or hurts. Anything else, or running out of time, starts it home.

## One event per deployment

A character is struck at most once while a line is out, and never by both tip
and line. The two have no shared list; geometry does the work. In flight the line
stops a metre behind the tip, more than a tick's travel, so the tip reaches what
is ahead of it first and anything the line touches is already behind the tip. A
tip that strikes starts the line home the same tick, disarming it.

A line's strike is delivered as a projectile's is (`StrikeDelivery`,
`docs/gameplay/strikes.md`), pushing away from the line.

A discrete test is enough for the line. At 60 Hz it catches anything crossing it
slower than about 50 m/s; a faster crossing is missed, which favours the player.

## What ends one

Something solid standing across it for two ticks in a row cuts it, and while
anything is across it, it strikes nothing. `line.cut` ends every line an entity
has out, where it is. Its instigator ending ends it. Letting go of the lease
starts it home; nothing else depends on a line being let go.

## From content

| Name | Kind | Does |
|---|---|---|
| `line.extend {instigator, line, projectile, at?, keep?, offset?}` | lease, completes | throws a line, at a point or along the aim; complete once it has started home or ended |
| `line.cut {instigator}` | verb | ends every line the instigator has out |
| `line.retract {instigator}` | verb | draws home every kept line it has let go of, stuck or still in the air |
| `line.anchored {instigator}` | query | whether it is holding a line anchored |
| `line.anchored_within {instigator, point, distance}` | query | whether it is holding one anchored that close to a point |
| `line.anchor {instigator}` | query | where the line it is holding is anchored |

A throw is committed: letting go while it flies changes nothing until it stops,
when it stays if `keep` was given and comes home if not. `line.cut` and `line.retract`
end a throw in the air along with its line, so no tip goes on without one. Something solid
across the line cuts it only once it is out, since in flight the tip has just
come that way.

`keep` on `line.extend` leaves an anchored line in place when the lease is let
go: nothing holds it now, and it stays until `anchor_seconds` runs out or
`line.retract` draws it home. Until then `leash_slack` keeps its instigator on a
leash (`docs/gameplay/movement.md`, "Held motion"). A character has two leashes; a
third stuck line stays where it is and holds nobody back.

`offset` is where the line runs from, in metres right, up and forward of the aim
origin: a hand, a belt. How many lines a creature may have out, which hand throws
and which line makes room are its game's to say. `CollectContactLines` lists every
line that is out and `RetractContactLine` draws one home.

A line does not go through a link. One whose tip goes through alone comes home,
and one whose thrower goes through is drawn home on the far side; either way the
tip ends with it. It runs in the zone its thrower stands in. Its root can be past an opening they
are not (`docs/zone/links.md`, "Which side a shot starts on"):

- **Coming out,** with a hand still in a doorway they have come out of, the line begins at that
  opening. Its tip sets out there, and the wall around the opening neither stops nor cuts it.
- **Thrown on through the opening,** it is cut there at once: the throw is accepted, no projectile
  flies, `cut_cue` plays at the opening, and `line.extend` completes.
- **Out already, with the root moved** so that the line no longer passes the opening, it runs through
  the wall there, which cuts it as any wall does.

A phase can hold `line.extend` for the whole activation with `"scope":
"activation"`, so a line can stay out while later phases reel in on it.

## Not yet

A line lives on the authority alone: it is not replicated, so a client draws
none (`docs/deferred.md`). It cannot wrap round a corner, and it cannot be shot.

A line is never restored. `line.extend` marks nothing `KeptWithZone`, and
`ContactLineState` has no saved form, so a save leaves it out, a zone that
unloads takes it with its partition and comes back without it, and a late joiner
is never sent one. Its spans' ends are set once, when it is thrown; a line that
came back some other way would draw nothing until it set them again.
