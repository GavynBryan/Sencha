# Ending an entity from gameplay

Status: current (2026-12).

`entity.destroy` (`world/EntityDestruction.h`) ends an entity and everything
parented under it through `Parent`. Native code asks the same thing with
`RequestEntityDestroy(world, entity)`.

| Question | Answer |
|---|---|
| Who may ask | The simulation authority. A client is refused; nothing is predicted. |
| When it happens | After the fixed logic pass and the events it announced, before physics steps (`FramePhase::Simulate`). Every system in the pass, and every response it set off, still sees the entity. |
| What goes | The entity and its descendants, found with `RootAndDescendants` once per pass that asked. |
| Asking twice | Ends it once. A request for an entity that died first is dropped. |
| From the console | `verb entity.destroy entity=...` waits for the next tick that runs; while the world is paused it waits for resume. |

Requests wait in the `PendingEntityDestroys` World resource. A World that never
asks has none, and the frame pays one resource lookup.

## What else follows

- **Zones** remember an authored entity that is gone: `ZoneStateStore` records
  authored minus live, so nothing extra is written.
- **Replication** sends the destroy of every replicated entity that ended. One a
  level placed is replicated when it is authored `Replicated`
  (`docs/gameplay/responses.md`, "What another machine can be told of"). A
  client told that a prefab root ended despawns the whole prefab group it built
  for it (`INetPrefabSpawner::Despawn`), so a root spawned from a prefab needs no
  other path on the authority: the group's other members are all parented under
  its single root.
- **Tests** that drive systems by hand call `DestroyRequestedEntities(world)`
  where their pass ends.
