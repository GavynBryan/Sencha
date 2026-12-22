# Presentation contributions

`PresentationContributions<Key, Contribution>` (`presentation/PresentationContributions.h`)
is the one store for winner-per-key cosmetic state several writers feed at once. Mesh
overrides, post effects, outlines, [mix states](../audio/mix-states.md) and [music](../audio/music.md) hold their contributions in it, so the owner rule and
the holder-death rule exist once. Mesh overrides pick a winner per material slot rather than
per entity, so they apply the tie-break themselves. Mix states pick no winner and have no
`Order`: every state held is in force. The last two are both `DataAssetHolds<Kind>` (`presentation/DataAssetHolds.h`): who
holds which data asset of one kind.

A contribution carries a `PresentationOwner` and, where one wins, an `Order`. `Set` adds or replaces by
owner and hands back what it replaced, so a caller can release what that held. `Resolve`
picks the winner: the highest `Order`, then the owner `PresentationOwnerPrecedes` puts
first, the same way on every machine and in any arrival order. It can take a filter, which
is how a post effect's audience is applied before the winner is chosen.

## Ending a contribution

Nothing survives by accident. A contribution ends when:

- its writer clears it, or everything it wrote (`ClearWriter`): `ClearMeshOverridesOf`,
  `ClearOutlinesOf`, `ClearPostEffectsOf` and `ReleaseDataAssetsOf<Kind>`;
- its holder entity dies (`SweepDeadHolders`), if it named one, unless its kind outlives a
  holder by design, as a post effect's `Session` lifetime does;
- its key goes (`ForgetKey`), as when `MeshOverrides` is removed with its entity.

A contribution with no holder is the writer's to end. `PresentationLifetimeSystem` runs every
sweep once a frame, on wall time, where a window presents; extraction only reads, passing
over what has gone since.

## Presentation never writes simulation state

These stores are World resources local to this machine. Nothing in them is replicated,
saved, or a component, and no fixed-tick system reads them.
