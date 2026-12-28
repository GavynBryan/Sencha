# Navigation runtime

Status: **current architecture** (2026-10). The navigation module lives in
`engine/include/navigation/` and `engine/src/navigation/`; the cook side is in
`cook/src/assets/cook/Navigation*.cpp` and the Kyusu glue in
`level/src/cook/DocumentNavigationCook.cpp`. Tests are in
`test/navigation/`, `test/level_cook/NavigationDocumentCookTests.cpp`, and
`test/core/NavigationAllocationTests.cpp`. The plan that produced it, and the
work still ahead, is `docs/plans/navigation-core.md`; navigation agents (the
"Agents" section) came from `docs/plans/navigation-agent.md`.

Navigation answers where an agent can travel, what the trip costs, and which
special traversals a route needs. It does not decide why an agent wants to go
somewhere, and it does not perform traversals: a route names each link crossing
and its traversal kind, and gameplay performs it through movement and abilities.

## Backend and firewall

Recast builds tiles and Detour stores and queries them. Both are compiled from
pinned sources into `sencha_navigation_thirdparty`, linked PRIVATE, and confined
to `engine/src/navigation/` by `cmake/CheckConfinement.cmake` (ctest
`navigation_isolation`). Public headers expose only Sencha types; cook code
reaches the builder through `NavTileBuild.h`.

Sencha owns the path search. Detour supplies polygon adjacency, projection,
nav-raycast, and corner extraction; the A* and Dijkstra over that graph, and the
navigation-link edges, are Sencha's (`NavSearch.cpp`). Detour's own
off-mesh connections are not used: they only reach the same or an adjacent tile,
and they would have to be re-baked into every rebuilt tile.

## Data path

1. **Source geometry.** `CollectStaticCollisionGeometry` (the one static-collision
   triangle source) gives the zone's collision-cell triangles in world space:
   what collides, not what is drawn (`docs/editor/level-design.md`, "Cleanup
   and collision"). The collision bake reads the same triangles per cell.
2. **Settings.** The project's single `navigation.settings` data asset lists build
   profiles (agent radius, height, slope, climb, voxel size, tile size) and the
   authored area names. Only the cook reads it. `NavigationSettingsSchema()`
   checks its shape; `IsValidNavBuildProfile` owns the build-profile ranges.
3. **Cook.** `CookZoneNavigation` builds every profile's tiles on a
   world-anchored grid, checks that the zone's `NavLink` anchors reach walkable
   space, and returns the `NavigationFile` with `CookDiagnostic` records naming
   the link or settings at fault. The document cook's `navigation` step encodes
   it to `<scene stem>/navigation.snav`, which the cooked scene names by asset
   reference; any error fails the cook. Identical input gives identical bytes.
4. **Load.** `StageSidecars` reads and decodes the file the scene names, on the task
   thread that parsed the scene, and `LoadedLevel` calls `AttachZoneNavigation` while the zone is still hidden.
   That builds a `ZoneNavigation` -- a Detour mesh per profile, the link table, and
   link state -- and registers it as a zone resource, so it dies with the zone.
   Names bind to gameplay tags there; an unregistered traversal, area, or profile
   name is a diagnostic and leaves the named thing unusable.

The `.snav` file is self-describing (`NavigationFile.h`): profiles with their
parameters, area names in index order, the zone's static triangles with each
tile's triangle list, each profile's tiles, and the links. The runtime needs
nothing else.

### What a world scene does not have

A world scene is in no zone, so nothing would find navigation baked for it, and the world
cook bakes none. Two things follow for a designer:

- a floor or an obstacle in the world scene is unknown to the zones' navigation. Put what
  characters walk on, or around, in the zone they do it in. A primitive collider with
  `NavigationGeometry` is seen in any zone it stands in, whichever scene it came from;
- a navigation link in a world scene is never used. The cook warns about one.

## Module layout

Public headers hold the vocabulary (`NavigationTypes.h`), the file format
(`NavigationFile.h`), the zone resource (`ZoneNavigation.h`), queries
(`NavigationQuery.h`), and the system. Everything touching Detour or Recast is a
private header in `engine/src/navigation/`:

| Part | Owns |
|---|---|
| `NavTileBuilder` | one tile from triangles: voxelize, mark areas, build polygons, encode |
| `NavTileMesh` | a profile's Detour mesh and the anchor-attachment tolerance rule |
| `ZoneNavigation` | a zone's meshes, link table, link endpoints and edges per profile |
| `NavQueryPlan` | one request compiled against one zone: area costs, usable traversal kinds |
| `NavSearch` | the A* and Dijkstra over polygons and link edges |
| `NavigationQuery.cpp` | endpoint checks, route assembly into walk legs and traversals |
| `NavGeometryTracker` | which tagged colliders were added, moved, reshaped, or removed |
| `NavTileRebuilder` | the dirty-tile set and budgeted, ordered rebuild and publication |
| `NavLinkStateSync` | folding `NavLinkState` components into each zone's link state |
| `NavigationSystem` | the composition of the last three, bound to the schedule and cvars |

The `.snav` codec (`NavigationFile.cpp`) writes records through the
`core/serialization/Serialize.h` vocabulary inside `BinaryFormat.h` chunks.

## Identity and staleness

- `NavLinkId` is the only stable identity: authored, minted by the editor, cooked,
  and used by routes, `NavLinkState`, and caller-held avoidance lists.
- `NavLocation` and `NavRegion` are runtime references `{zone, generation,
  profile, polygon}`. They are never serialized.
- A zone's navigation generation changes only when it is loaded, so a reference
  made before an unload and reload is `StaleLocation`. References never key on
  `StoragePartitionId`, so a reused partition slot cannot alias another zone.
- A rebuilt tile gets a new Detour tile salt. References into that tile go stale;
  references into every other tile stay valid.
- A route records the tiles it passes over (with their revisions) and the links it
  crosses (with theirs). `NavValidateRoute` reports the first dependency that
  changed; nothing else invalidates it.

## Queries

`NavigationQuery.h` holds the operations. Each has a form taking a
`ZoneNavigation` and a form on `NavigationQuery`, which finds the zone by
`ZoneId` among resident zones (dormant ones included) and returns
`ZoneUnavailable` otherwise. Game code gets one from
`Schedule().Get<NavigationSystem>()->Queries()`.

| Operation | Answers |
|---|---|
| `ProjectPoint` | nearest walkable point within extents |
| `NavRaycast` | whether walkable surface continues in a line -- not line of sight |
| `NavDistanceToEdge` | how far walkable surface extends around a location, up to a radius: half a corridor's width at its middle |
| `Reachable`, `TravelCost` | whether a route exists, and its cost, without assembling it |
| `FindRoute` | walk legs (corners) and `Traverse` steps, one per link crossing |
| `CollectReachable` | regions reachable within a cost budget, with entry costs, cheapest first |
| `ClosestPointInRegion`, `RegionBounds` | positions inside a region; the caller decides sampling |
| `ValidateRoute` | whether a stored route still holds |
| `NavCheckReach`, `CheckReach` | whether one point reaches another once both project, within a tolerance of the second; or that the first is off navigation |

`NavAgentQueryRequest` builds the request an agent plans with, without its ends:
its zone, its profile, and the traversal kinds it may use.

Every query takes a caller-owned `NavQueryContext` (node pool, open list, corridor
scratch, sized once) and never allocates after warm-up. There is no lock: give
each worker its own context and query the same zone concurrently. A search that
runs out of nodes returns `SearchLimitReached`; a full output buffer returns
`OutputCapacityReached`. Endpoints in different zones return
`CrossZoneUnsupported`; cross-zone planning is a separate layer above this one
("Through docks").

Costs are measured between the midpoints of the polygon edges a search crosses,
weighted by area cost: an estimate to rank by, not seconds and not the exact
shortest distance. Ties break on polygon reference, so results are identical for
identical navigation, link state, policy, and inputs, on any thread.

### Requests and policy

A `NavQueryRequest` names the zone and the build profile (a gameplay tag) and
carries the agent's policy and transient constraints:

- `NavQueryPolicy`: per-area costs, forbidden areas, and per-traversal-kind cost
  multipliers and addends. Authored as `navigation.policy` data assets, whose
  schema (`NavigationPolicySchema()`) is registered for the Data Editor, and bound
  to tags with `BindNavigationPolicy`. Changing a policy reroutes without any
  rebuild:

  ```json
  { "type": "navigation.policy", "version": 1,
    "data": {
      "area_costs": [ { "area": "navigation.area.water", "cost": 1.4 } ],
      "forbidden_areas": [ "navigation.area.hazard" ],
      "traversal_costs": [ { "kind": "navigation.traversal.jump",
                             "multiplier": 2.0, "add": 1.0 } ] } }
  ```
- `Capabilities`: the traversal kinds the agent can perform. A link is usable when
  its kind is one of them or below one in the tag hierarchy.
- `AvoidLinks` and `LinkCostOverrides`: the agent's own memory -- a jump that just
  failed, a lift it distrusts. Navigation reads them for the query and keeps
  nothing.

A heuristic search is used only when it is admissible: a usable link cheaper than
walking its own span (a teleport) makes the search fall back to Dijkstra.

## Tooling access

`navigation/NavMeshSnapshot.h` hands a tool one profile's walkable
surface as plain data: polygon outlines with their `NavRegion` and area tag,
portals (the stretch of edge two polygons share, clamped at tile seams as the
search clamps it), and borders (edges where walkable surface ends). Polygons
come in tile-coordinate order, so two snapshots of one mesh are identical.

It is for tools that draw or measure the mesh, such as Kyusu's level analysis
and the planned navigation overlay. It allocates in proportion to the mesh,
holds no state, and adds nothing to `.snav`. It is part of the navigation
module, because reading the mesh means naming Detour's types, and those stay
behind `engine/src/navigation/`. Questions about travel (reachable,
cost, route) stay with the queries: a snapshot's regions lead back into them,
and no tool searches the snapshot's graph itself.

## Link state

`NavLinkState { Link, Enabled, CostScale }` is ordinary gameplay data on whatever
entity decides it. `NavigationSystem` applies every such component to its link
once per fixed tick, in `PostFixed`, so state written during tick T is seen by
every query in tick T+1 regardless of system order. Several entities naming one
link combine order-independently: enabled only if all enable it, the largest
scale wins. A link no entity names is enabled at its authored cost. The
component is not replicated (clients do not compute authoritative routes), and
save integration waits for the save system.

## Runtime geometry

An entity tagged `NavigationGeometry` with a primitive `Collider` and a
`WorldTransform` changes walkable space: it can create a walkable surface (a
bridge deck) or remove one (a crate in a corridor). `NavigationSystem`, in
`PostFixed` before link state:

1. compares the tagged colliders with the last tick's, and dirties the tiles in
   every resident zone that an added, removed, reshaped, or moved collider
   touches. A collider has moved once any point of it, by a shift, a turn or a
   change of scale, has gone `nav.rebuild.move_threshold` from where it last
   counted; less than that accumulates rather than being forgotten;
2. rebuilds up to `nav.rebuild.tiles_per_tick` dirty tiles from the tile's cooked
   triangles plus the contributors overlapping it, in parallel with one output
   slot per tile;
3. publishes them one at a time in (zone, profile, tile) order and re-projects
   link endpoints in the profiles that changed, bumping the revisions of links
   whose endpoints moved.

The serial path (no worker threads) is the reference and the parallel path
produces the same tiles. Tiles over the budget wait for later ticks in the same
order. Navigation therefore reflects a geometry change one tick after it happens.
A zone that streams in after a contributor exists has the contributor applied to
its cooked tiles on the next tick.

Collider meshes (a `Collider` referencing a cooked shape) do not contribute yet --
there is no backend-neutral copy of their triangles at runtime -- and are counted
in `LastRebuildStats().SkippedMeshContributors` instead of being ignored.
The tag is opt-in, so an ordinary body that moves never rebuilds navigation, and cooked
static geometry never carries it. A prefab may author it, as a door that agents walk
around while it is shut does; destroying the entity opens the way. The cook leaves
placed colliders out of the zone's own tiles, so nothing is counted twice.

## Agents

A navigation agent is an entity that can be sent somewhere and walks there by
itself. `NavAgent` (authored: a build profile name and an optional
`navigation.policy` asset) brings two derived components: `NavAgentRequest`,
its current order, and `NavAgentProgress`, what has become of it.
`NavAgentSystem` does the rest. A game opts in with `RegisterNavigationAgents`
after `RegisterMovementSystems`; an engine that registers it with no agents
does no work.

### Orders

`RequestNavigation` (a point, or an entity to approach or follow) and
`CancelNavigation` are the only ones to give an order, by writing
`NavAgentRequest`; the follower adds how it ended. Each order gets a
fresh per-agent `NavRequestId`, and `NavAgentProgress::Request` names the order
its other fields describe. `ReadLatestNavigation(world, agent)` answers for whatever order the
agent has, and `ReadNavigation(world, agent, id)` for one
order: `Superseded` once another replaced it, so an old order's outcome is never
read as a new one's. Content does the same through the `navigation.move_to`,
`navigation.approach` and `navigation.stop` verbs and the `navigation.phase`,
`navigation.failure`, `navigation.remaining` and `navigation.order_over` queries;
the last is true while no order is under way: arrived, failed, cancelled or never given. An
order counts from the moment it is given, before navigation has taken it up, so an ability
may give one and ask `order_over` on the same tick.

`Phase` is `Planning`, `Moving`, `Traversing` or `Holding` (following an entity
it has reached) while the order is live, and `Arrived`, `Failed` or `Cancelled`
once it is over; a terminal phase stays until the next order. `Failure` says why
an order failed, and `LastQuery` keeps the last search's own status apart from
it: a crossing that fails with no way round is `TraversalFailed` with
`LastQuery = NoPath`.

An order that ends by itself is announced at its agent: `navigation.arrived`, or
`navigation.failed` with the reason (`navigation/NavigationEvents.h`). Both name the entity it
was sent to, if one. One that is stopped or replaced announces nothing, since whoever did it
knows. A following order goes on after it reaches its subject, so it announces only its failure.
An order that is over stays over, with how it ended: neither a load nor a relocation
gives it again.

A save keeps the order (`docs/gameplay/saves.md`, "Characters and actors"):
its kind, point, target, whether it follows, its arrive radius, speed
scale and how it ended, all run-time fields, and not its id. The follower takes up a loaded
order as a new one, whatever it was doing, and gives it the next id (`IsTakenUp`,
`NextOrderId`); its route is planned again. A loaded entity target
not resident yet (a body lands frames after its zone) is awaited in
`PendingReferences`, and while it is, the sweep and the planner hold the order
in `Planning` instead of ending it as `TargetLost`. A new order forgets what
the load left waiting.

A relocated agent's standing order is requested again with a fresh id, a point order's
point mapped, so the route is planned where it arrived
(`docs/gameplay/relocation.md`).

### Who writes `MovementIntent`

An agent's intent producer is chosen by its state. An entity tagged
`movement.controlled` is steered by input, and an order on it fails with
`TakenOverByInput`. Otherwise an agent with a live order is steered by
`NavAgentSystem`; when the order ends, the follower writes zero intent once and
stops, because nothing resets intent each tick. Traversal executors write only
the intent the follower lends them.

### One tick

`NavAgentSystem` runs in FixedLogic, on the authority only, ordered as a
movement producer (`OrderBeforeMovement`) and after the game's decision
systems (`OrderBeforeNavigation`, in their own `Order`). It reads last tick's transforms and facts
and the navigation PostFixed published, in three passes:

1. **Sweep.** Take up new orders; fail orders whose agent is now controlled,
   zone-less, or whose target is gone; validate each standing route with
   `NavValidateRoute`.
2. **Plan.** Take up to `nav.agent.plans_per_tick` (16) entries from the
   planning queue, gather each into a self-contained `NavPlanInput` on the
   owner thread, plan them as one `JobSystem::ParallelFor` (each worker its own
   `NavQueryContext`, each plan its own staging route), and commit in queue
   order by swapping the staging route into the agent's route slot. Below
   `nav.agent.parallel_min_batch` plans, or with no workers, the same
   `PlanRoute` runs inline; that is the serial reference.
3. **Follow.** Advance each agent along its route and write its intent; cross
   links through executors; watch for deviation and for being stuck.

Nothing changes a `ZoneNavigation` during FixedLogic (tiles and link state
change in PostFixed, zones attach in the async commit and go in residency), so
the planning batch reads navigation that cannot move under it. A job reads only
its input and writes only its output, its staging route and its worker's
context.

### The planning queue

`NavPlanQueue` holds at most one entry per agent, ordered by an order tick and
then `EntityId`, so its order never depends on chunk layout. A **blocking**
entry (a new order, an invalidated route, deviation, being stuck, a failed
crossing: the agent stands still meanwhile) is ordered at the tick it is queued.
A **refresh** (a moving target, with the route still valid and still walked) is
ordered `nav.agent.refresh_defer_ticks` later, so it yields to blocking work
queued after it but is never starved. A new order replaces the agent's entry at
the back; a further trigger for the same order keeps its place.

How many plans run each tick never depends on the worker count, so serial and
parallel runs plan the same agents on the same ticks and produce the same
outcome (`test/navigation/NavAgentDeterminismTests.cpp`). A host with no
workers pays the serial cost of the same budget.

### Following

The path-following rules are pure functions in `NavRouteFollowing.h`:

- **Corners.** An agent passes a corner within `nav.agent.corner_radius`, or
  once it has crossed the plane that bisects the turn there while staying
  within `nav.agent.deviation` of the next segment. Farther than that from the
  segment it is following, it is **deviated**: it stops and replans from where
  it is, which covers knockbacks and teleports.
- **Arrival.** A point is reached at the route's end (the point projected onto
  the mesh); an entity by standing near it. The last leg brakes within the
  distance free-locomotion friction needs to stop the agent.
- **Stuck.** Progress is measured over windows of the agent's own time
  (`ActorTime`), counting only ticks its motion was its own
  (`MotionRequest::PlanarOverridden` false): being carried or held by an ability
  is never being stuck. A window short of `nav.agent.stuck_progress` of what the
  steering asked for replans; `nav.agent.stuck_repaths` of those in a row fail
  the order.
- **Invalid routes are never walked.** A route whose tiles or links changed is
  dropped on the tick the change is visible; only an agent mid-crossing finishes
  its crossing first, unless the crossed link itself changed.

### Crossing links

A route's `Traverse` step is carried out by the executor registered for the
link's traversal kind, or its nearest registered ancestor, in the World's
`NavTraversalExecutors` (`RegisterNavTraversal`). An executor is a pair of
function pointers: `Step`, called each tick until it reports `Succeeded` or
`Failed`, and `Abort`, called when the order is replaced or ended mid-crossing.
The follower enforces `nav.agent.traversal_timeout`.

An agent may plan through a link only when one of its own gameplay tags is the
link's kind or an ancestor of it, and an executor resolves for that kind; a
crossing nobody can carry out is never planned, so no agent walks off a ledge
waiting for one. A failed crossing puts its link on the agent's avoid-list for
`nav.agent.avoid_seconds` and replans. The engine ships `NavTraverseByWalking`
(drops and gaps a step crosses) and `NavTraverseByJumping`, and registers
neither.

`kNavCrossByAbility` carries a crossing out with an ability: the row for the
link's kind in the agent's `navigation.policy` names it as `ability`, and a game
registers the executor for that kind. It requests the ability, publishes the
crossing in `NavAbilityCrossings` for the `navigation.crossing_*` queries to
read, and is over once the ability has ended and the agent stands: succeeded
within the landing radius of the exit, failed anywhere else, as a failed crossing
always is. An abort cancels the ability.

A link may name a point it hangs from (`anchored`, `anchor_offset`), which a
rope needs and a jump does not. `NavAnchoredRelease` says where a rope from the
entry to the anchor lets go to drop onto the exit; the cook refuses a link whose
rope passes too far from above its exit (`nav.link.anchor_misses_exit`) and an
anchored link that runs both ways (`nav.link.anchor_bidirectional`). A link must
cost at least its span: one cheaper than the distance it covers reads as a
teleport, and turns the search into Dijkstra.

### Through a world link

A world link whose two apertures stand in one zone (`docs/zone/links.md`) is a
route within that zone. The world cook gives the zone one navigation link for
each direction an upright link lets a traveller go (`WorldLinkNavLinks`,
`assets/cook/WorldLinkNavigation.h`): its entry is `kNavWorldLinkStandOff`
(1 m) in front of the aperture it enters, on the level of the aperture's lowest
edge, its exit the same in front of the other (`NavWorldLinkAnchor`), its kind
`navigation.traversal.world_link` (`kNavWorldLinkTraversal`) and its cost the
2 m walked to the plane and on from it. Its id is derived from the link id and
the side entered (`NavWorldLinkId`), so it is the same every cook. Such a link is cheaper than its
span, so a request that may cross one searches without the distance heuristic
(above). The cook checks it as an authored link, except that an anchor off
walkable space is a warning and leaves the link out of that profile, since no
one placed it. The links join the zone's document fingerprint through its
navigation inputs, so a same-zone link's edit restales that zone's navigation
and a link between zones restales none.

`RegisterNavigationAgents` registers the kind's tag and its executor,
`kNavCrossThroughLink`: the engine emits these links, and walking into the
aperture is the only way across. An agent plans through one only when it holds
the kind, as for any kind, so a profile denies it by leaving it out. The
executor finds the aperture the step enters by its link id, steers through it,
and is done once the agent's `RelocationSerial` changes: the character crossing (`docs/zone/links.md`,
"Character traversal") relocated it. The relocation gives its order again with
a fresh id and a point order's point where it was, since the point names a
place in the world (`docs/gameplay/relocation.md`), so the route is planned
again from the far side.

A link between two zones gives no navigation link: a route across zones waits
for the cross-zone planner (`docs/deferred.md`, "Navigation agents",
"Cross-zone orders through links"), and the link's frames are in the manifest for it.

Kyusu's `nav.reachable` builds the focused level's navigation
with what its world's same-zone links give it
(`WorldDocument::WorldLinkNavLinksOf`), and a scenario holds the kind unless it
denies it, since a player walks a link as it walks a dock.

### Through docks

An order whose target is in another zone is answered by the zone rule spawns
use (`ZonePartitionOf`, `zone/ZonePlacement.h`): the target's own zone
partition, else the zone of the streaming focus that follows it, else the zone
whose bounds hold it. So a player in the persistent partition is in the zone
their focus is in, and a point is in the innermost resident zone whose bounds
hold it.

- An agent without `CrossesZones` never goes through a dock.
  - A point order into another zone ends `DestinationInOtherZone`, and the
    game's decisions turn it back.
  - An order to an entity in another zone is routed to the mouth of the first
    dock toward it, on the agent's own side, by the same search as below.
    There the agent holds, in `NavAgentPhase::HeldAtZoneEdge`, so a melee
    character comes up to the doorway and its content can tell it is as close
    as it may get. It replans when the entity comes back into its zone, or
    goes to another zone. A follower that holds there is not `Arrived`.
- An agent with `CrossesZones` is routed through the dock graph, for a point
  order as for an entity order
  (`navigation/DockNavigation.h`). `FirstDockToward` (`zone/DockRoute.h`), the
  one route search zone hunts share (`docs/zone/hunting.md`), finds the first
  dock on a way through the fewest docks, each gone through a way it allows
  and never on into a third graph, by the same rule zone demand expands by
  (`ZoneGraphMayExpand`). Demand's own walk differs only in what it is for: it
  also walks links and spends a hop budget per graph, where a route walks
  docks alone (a link between zones waits for the cross-zone planner, "Through a
  world link") with no budget,
  and wants the first dock back from its goal. Gates are not read
  (`docs/deferred.md`, "Routing around a closed gate"). The route then ends at
  that dock's mouth on the agent's zone (`NavApertureMouth` on the dock's
  frame), and the slot remembers a point beyond it, `NavDockArrival`: the
  dock's landing on the next zone's surface for the agent's own profile and
  policy, or a step past the plane when that zone has no navigation.
  At the mouth the agent walks on toward that point. The membership step
  (`docs/zone/membership.md`) moves it into the next zone once it is through
  the plane, and the sweep's zone check replans it on that zone's mesh. A way
  with no dock fails `NoPath`.
- A dock whose zone beyond is not ready refuses the crossing and puts the
  agent back; it pushes until the stuck rule fails the order `Stuck`.

Both take an `ApertureFrame`, a dock's (`DockEndpoint::Frame`) or a link
aperture's. `NavApertureMouth` is the middle of the part of the polygon nearest
the opening's middle that lies within 0.75 m of its rectangle and a metre from
its plane: either side for a dock, in front only for a link aperture
(`NavApertureSides`). `NavApertureLanding` projects the opening's middle a metre
along its normal onto the floor up to 20 m below. Both read the resident
navigation, so nothing is cooked for them; the editor's `world.reachable` and
`world.bypasses` ask the same two functions for docks and links. They run when an agent with a cross-zone order plans, and
allocate (the polygons near the dock and their clipped outlines).

### Route storage

Routes live in the system's route slots, not in components: a slot is taken on
an order and released when it ends, and `NavAgentProgress::RouteSlot` is honoured
only while the slot's owner is that entity. When the world's structure changes,
slots whose owner died or lost `NavAgent` are freed, zeroing a live owner's
intent. Steady state allocates nothing in the follower; with workers, the one
allocation a tick is `JobSystem`'s per-batch control block
(`test/core/NavigationAllocationTests.cpp`).

### Inspecting agents

`nav.agent.debug.draw` draws every agent's remaining route and destination, and
the selected agent's over the scene with its wish direction. The "Navigation
agents" debug panel lists agents with their phase and failure; selecting one
shows its order, route cursor, crossing, last search and stuck window
(`NavAgentSystem::Inspect`). `nav.agent.list`, `nav.agent.goto <agent> <x> <y>
<z>` (or `me`), `nav.agent.follow` and `nav.agent.stop` drive agents by hand.

Measured costs, and why planning is batched rather than run in the background,
are in `docs/plans/navigation-agent.md` and
`docs/plans/evidence/navigation-route-cost/`.

## Diagnostics

- Cook: `DocumentCookResult::Diagnostics` (rule, severity, and the `NavLinkId` or
  settings at fault).
- Load: `ZoneNavigation::Diagnostics()`, logged by `LoadedLevel`.
- Query: an optional `NavQueryDiagnostics` out-parameter reporting status, cost,
  nodes visited, exhaustion, constraint counts, and links traversed.
- Runtime: `NavigationSystem::LastLinkStateStats()` and `LastRebuildStats()`, and
  the "Navigation" debug-overlay panel listing each zone's profiles, tiles, links,
  and binding problems. There is no in-world drawing yet.
