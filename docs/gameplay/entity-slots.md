# Entity slots

`EntitySlots` (`logic/EntitySlots.h`) is the other entities an entity's logic
works with, each under a name. A lever has a slot `gate`; its response opens
`{"slot": "gate"}` and never says which gate.

```json
"EntitySlots": { "slots": [
  { "key": "gate",  "entities": ["41:7"] },
  { "key": "lamps", "entities": ["41:8", "41:9"] } ] }
```

Two things read them:

- a response, as a value (`{"slot": "gate"}`) and as where it listens
  (`"from": {"slot": "lamps"}`): `responses.md`;
- a logic graph, whose own slots are filled from those of the same name:
  `logic-graphs.md`.

## Why not name the entity in the response

A response is kept as the text it was authored in, shared by every entity
authored alike. An id inside it stays the id of whatever it was copied from, so
two copies of a prefab would both open the first one's gate. A slot is a
reference of the entity's own (`PersistableRef`), and those follow a copy:

- a placement renames the ones that name another member of the same prefab
  (`docs/editor/scene-composition.md`);
- a spawn resolves them among the entities it is spawning.

An entity outside the copy is named as it was. A placement fills or changes one
slot by its key and leaves the others:
`"slots": { "gate": { "entities": ["52:1"] } }`.

## What a slot gives

| The slot holds | A value reads | A binding hears |
|---|---|---|
| one entity that is here | that entity | what happens at it |
| one whose zone is not loaded | not here yet: the command is refused, a condition on it is not known | nothing, until it comes |
| one that ended, or nothing, or there is no such slot | gone | nothing |
| several | nothing: there is no one entity to give | what happens at any of them |

A response captures its slots when it is admitted, so one that runs after its
own entity ended still finds its gate.

## Where they are kept

The component's row holds a handle to a list in `EntitySlotStore`, a World
resource (`docs/ecs/row-lists.md`). Change a slot with `SetEntitySlots`. The store
also keeps, for each entity, who has it in a slot. An event is announced at one
entity, so finding who hears it that way costs the number of holders of that
entity and not the number of listeners in the level.

A saved slot is written under the id its entity carries now.

## Filling them in Kyusu

An entity given a logic graph gets the component too, with a row for each slot
the graph declares, in its order. A slot that asks for a component offers only
entities that have it, and one the graph cannot run without says **Needs an
entity**. A response's own slots are added by name with **Add slot**; renaming
one does not change the responses that read it.

An entity is picked from a list of every loaded zone's, or by clicking it in a
view (`docs/editor/level-design.md`, "Pointing at an entity"). In a list slot the
last row adds one, an entity is in it once, and clearing a row takes it out.

## Limits

16 slots, each with at most 16 entities. More is refused when it is read, which
the cook reports.
