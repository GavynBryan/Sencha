# Claims

A claim is a set of places a group's members can hold: a role only so many may
take, a token only so many may spend, a signal that something is ready. The
group is a gameplay tag its members carry; the claim is another tag. Nothing
in a claim knows what it means. A squad's flanking role, a hive's two attack
tokens and an "in position" signal are three claims.

| Piece | Where | What it is |
| --- | --- | --- |
| `ClaimBoard` | `logic/Claims.h` | the World's claims: which holder holds a place in which group's claim |
| `claims.hold {group, claim, count = 1, share = 0}` | `logic/ClaimVocabulary.h` | a lease that holds a place while held |
| `claims.count {group, claim}` | | how many places are held |
| `claims.held {holder, group, claim}` | | whether an entity holds one |

- **Capacity.** A claim holds `count` places, or `share` of the group's
  members rounded down if that is more, so a role a quarter of a squad may
  take grows with the squad. `claims.hold` counts as members the live entities
  whose tags hold the group or a tag beneath it.
- **Holders.** A holder is a `LeaseOwner`. Taking a place a holder already
  holds succeeds and takes nothing more. An ability that holds a claim through
  `claims.hold` lets go when it ends, and a holder whose entity ends lets go at
  the next fixed tick.
- **Native use.** A game system that decides for its entities takes and
  releases places on the `ClaimBoard` directly, with the same capacity rule
  (`ClaimCapacity`), and gives them back when its entity ends, as
  `DecisionAgent` does as it is removed. It says itself how many members a
  share is taken from: a decision pass counts its agents of the group
  (`docs/gameplay/decision-agent.md`, "Allies"), whatever tags they carry. A
  share held both ways in one group is measured by both counts, so give an
  ability's own claim a tag of its own.
- **Authority.** Taking a place is refused off the authority; counts read
  whatever the World holds.
