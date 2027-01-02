# Game-module ABI history

`SENCHA_GAME_ABI_VERSION` (engine/include/app/ModuleExport.h) is bumped on a
deliberate break of the game-module contract or registration surface. Most skew
is caught automatically by the ABI fingerprint, a hash of every header the SDK
installs, the engine's public compile definitions and the component code generator
(cmake/HashModuleAbi.cmake), plus the build-identity record in GameModuleAbi.h; the
integer remains the human-meaningful "intended break" marker. This is what each version changed.

## v3

Added the GameModuleAbi handshake and the EditorVisual hint on
IComponentSerializer.

## v4

The module factory returns a Game (retiring the IGameModule/GameModuleContext
side-contract); serializer registration is the Game::OnRegisterComponents hook.
(09-module-abi-hardening.md.)

## v5

Added the IsRemovable hint on IComponentSerializer (a new trailing vtable slot).

## v6

Removed Engine::Driver, Engine::ActiveRenderProfileMode, and the
EngineFramePhases.h registration free function, and made the frame-phase
accessors (Timing, Instrumentation, the profiling latch/publish pair) private;
IRenderFeature lost the unreachable Contribute slot; JobSystem became the
concrete pool and IWindow was removed.

## v7

The process-global component serializer registry is gone -- each host owns one
and the scene save/load functions take it explicitly, so a module that reached
for the default registry no longer links. Game::OnRegisterComponents is
unchanged; the registry it receives is now the engine's own.

## v8

Added the Game::OnRegisterDataAssetTypes / OnUnregisterDataAssetTypes pair, so a
module can register structured data subtypes and their authoring schemas.

## v9

The fixed-tick, physics, post-fixed, render-extract, audio, and end-frame
contexts no longer carry an InputFrame. Simulation reads resolved actions from
InputActionState; PreSimulate (where the mapper runs) and FrameUpdate (editor
and debug tooling) still expose the raw device frame.

## v10

Participant lifecycle/control moved out of net into its own SDK domain, the old
NetPlayer and NetParticipant surface was removed, and Engine now exposes typed
participant outcomes through the session projection owner.

## v11

The render feature contract went neutral -- RenderPhase, IRenderFeature, and the
new RenderFeatureServices / RenderFrame types moved to graphics/RenderFeature.h,
and Setup/OnDraw take those instead of the backend RendererServices /
FrameContext (still reachable through their Backend pointers). The fingerprint
now covers graphics/*.h, the neutral shelf.

## v12

GpuFrameScratch allocations name their consumer -- the Allocate family takes a
ScratchTag, so one slice's budget can be attributed per feature instead of only
in aggregate.

## v13

Engine owns SceneSpawnService and exposes it as Spawns() -- runtime scene
spawning over the cooked .smap pipeline; games wire their asset stack via
ConnectAssets in OnStart. Engine gained a member, so accessor offsets moved.

## v14

Added Game::OnRegisterVocabulary (a new trailing vtable slot), so a module
declares its gameplay tags, attributes, abilities, and locomotion modes into any
World -- the runtime's, and each of the editor's authoring documents.

## v15

The engine owns the process's content. Engine gained a RuntimeContent member (so
accessor offsets moved) and exposes it as Content(); it composes the asset
stack, mounts RuntimeConfig::ContentRoots, publishes the world's asset
resources, and connects the spawn services and render pipeline itself. A module
no longer builds a RuntimeAssets, and Game::OnRegisterDataAssetTypes is now
called by the runtime rather than only by the data editor.

## v16

The engine loads levels. Engine gained a LoadedLevel member (so accessor offsets
moved) and exposes it as Level(); map, world, zone, zones, scene.spawn and
scene.despawn are engine console commands, and ConsoleService::SetMapHandler is
gone -- `+map` loads through the engine rather than calling back into a game. A
game learns that a level arrived from the zone-residency changes the load
publishes.

## v17

Participant admission is session-gated.
SessionParticipantProjection::AdmitLocal, AdmitSimulated and RequestBody take
whether a session is active and add replication state only then;
Engine::ProjectSessionStart stamps retroactively when a process starts hosting.
SetLocalControlSubject publishes identity only and no longer adds or removes
LocalLookControl -- a game that wants that rule composes it.

## v18

The engine has no camera policy and no local streaming policy. CameraRig,
CameraRigMode, ComputeCameraPose, CameraFollowSystem, RegisterCameraSystem and
the authored CameraSeat (CSET) are gone; CameraExclusion is the one runtime
camera component, read by extraction, and FirstAuthoredCamera is the one query.
NetZoneStreaming::Update no longer takes a local control subject; a game sets
the partition's primary focus itself.

## v19

RegisterCameraComponents(World&) is gone -- the engine schema gives every world
storage for its components, so the call registered nothing. Render extraction
and presentation-domain transform propagation take the frame's interpolation
alpha: a camera with pose history, or one parented to an entity with it, is
drawn from the blend the meshes are.

## v20

App/BodySpawns owns a prefab body request from the ask until its group is handed
to the participant lifecycle or cleaned up; games install it as their body
policy instead of keeping the book themselves.
SceneSpawnService::IsDespawnRequested reports an ended request before the pump,
and AsyncTaskQueue::Stop ends the cross-frame lane. The engine stops that lane
right after Game::OnShutdown returns, so a module may not submit async work from
its shutdown hook or later.

## v21

The authored UI layer reaches modules. Engine::Ui() hands back a UiService, and
a game opens screens, publishes presentation values and drains semantic actions
through it; the engine drives update, extraction and rendering, and the ui/
headers join the ABI fingerprint because a module holds those handles and values
by value. A screen holds asset leases, so it lives inside the content stack's
span: the engine shuts the UI down right after Game::OnShutdown returns, and a
module must not hold a screen past its own shutdown hook.

## v22

The authored UI facade settles. UiRow carries an Editable flag, so a row says
whether the document should offer a control for its value -- which changes the
type's layout, and a module passes rows by value. UiService::DrainActions takes
a screen, so a host with more than one authored controller stops having them
swallow each other's actions; the no-argument form stays for a host that owns
every screen. With the control vocabulary and two real surfaces built on it, the
facade is frozen: it changes from here under the ordinary rules rather than a
stage at a time.

## v23

The application shell. Engine carries the saved settings store, so its size
changes and a module holding an Engine& has to be rebuilt; EngineRuntimeConfig
loses ExitOnEscape and TogglePauseOnF1, whose raw scancode handlers the shell's
rebindable Back action replaces, which changes EngineConfig's layout and a
module receives one by reference in every lifecycle context. RuntimeFrameLoop
gains a suspension flag separate from the timescale, and InputContextDefinition
a shell flag, both of which a module sees by value through the headers it
already includes. In the same bump: EngineRuntimeConfig gains ApplicationShell
and EngineConsoleConfig gains SettingsRoot, so a host declares its posture and
where settings may live; EngineDebugConfig loses DebugUi, which nothing read;
and UiRow carries control metadata (Control, Min, Max, Step, Choices) beside
Editable, so a row can name the slider or drop-down a document offers for it.

## v24

RuntimeContent's source watching is SourceReloadRoots, the one watcher the
editors use too, so its members change layout and a host that mounts more roots
adds them to RuntimeContent::SourceReload(). In the same bump:
PlatformEventContext carries the event's WindowId and RuntimeFrameLoop gains the
other-presentation flag, for rendering to more than one window; graphics/vulkan
and platform headers join the fingerprint, since a module reaches their members
through Graphics() and Platform().

## v25

**Authored UI for editors that present through it entirely.** Generated-texture
uploads and releases leave the per-surface UiDrawFrame and are handed over once
by `UiService::TakeTextureChanges`, moved into the renderer's one
`UiTextureResidency` (`Queue(UiTextureChanges&&)`) that RendererServices names;
render/ui headers join the fingerprint because a module receives those frames by
reference. A surface names the platform window it lives on
(`SetSurfaceWindow`/`GetSurfaceWindow`), its frames carry that window, capture
can be asked per window (`Capture(window)`), and UiRenderFeature draws one
window's surfaces; the engine offers every window's events to the UI. A surface
names the layer it draws in (`SetSurfaceLayer`/`GetSurfaceLayer`) and its frames
carry it.

**Host images.** UiTextureRef gains the Host kind: a document names `host:NAME`
(`kUiHostImageScheme`), the host registers it with
`UiService::SetHostImage`/`RemoveHostImage` and publishes the pixels through
`UiTextureResidency::PublishHostImage`.

**Rows.** UiRow gains Key, Depth, Icon, Selected, Expanded, Mixed, Disabled,
Parts and Verbs (`std::vector<UiRowVerb>`; `UiRowVerb` is Key, Label, Removes).
`UiRow::Control` is a control's name, a `std::string`, rather than an enum: the
runtime names the three its own pages offer (`UiRowControls::Text`, `Range`,
`Choice`) and binds any other as written, so a host adds a control in its own
documents without growing this header.

**UiService measurement, scrolling and input.** `MeasureElement` takes the box
area to measure (`UiBoxArea`, Content by default); `MeasureScroll` and
`ScrollIntoView` are new; `EndPointerGesture(window)` ends the UI's side of a
pointer gesture. `ui/UiKeys.h` is new: `UiKey`, `UiKeyFromEvent` and
`UiKeyCodeFromEvent` read back the keys a document reports.

**Pointer gestures.** `PlatformEventRouter::AddConsumer` takes a third,
defaulted `GestureEnded` callback, and the router gains
`HandGestureToApplication`, `ReleasesMissedBefore`, `HasGesture` and
`ApplicationHasGesture`; its header now includes SDL_events.h.
`WindowFrameProbe` gains `PointerHeld`.

**Component metadata.** `IComponentSerializer` gains the `Placement()` virtual,
declared before the destructor, so the destructor's vtable slots moved.
`ComponentPlacementFacts`/`ComponentPlacement<T>` are new
(core/metadata/ComponentPlacement.h), as are `SENCHA_PLACEABLE` and
`SENCHA_PLACE_ICON`. `RuntimeField` gains `DisplayAngles`.

**Asset references.** AssetRef carries the asset's Id beside its path, and
AssetRef, AssetId and StrongId join the fingerprint, since a reference reaches a
module inside authored values.

**Asset kinds a module registers.** `IAssetStager` has one virtual,
`LoadStaged(record, source, const AssetPathsById&)`: every staging is handed
where assets named by id are now (`LoadStagedResolving` is gone).
`AssetKindRegistration::Commit` returns `AssetCommitOutcome` (the lease, or the
dependency that refused it), as does `AssetSystem::Commit`.
`AssetSystem::RetryStandIns` takes the async task queue, and `StageReload` and
`PathsById` are new. `RegisterAssetKind` takes a stand-in only for a loader that
can reload.

## v26

**A body can be assigned as well as asked for.** `Engine::AssignParticipantBody`
binds an entity the game already has, through the same validation and session
projection as `RequestParticipantBody`, and never destroys a refused entity.
`ParticipantBodyStatus` gains `InvalidBody` and `BodyInUse`; a `ProvideBody`
answer that is a participant or another participant's body is refused rather
than rebound. `ParticipantWithBody` names the participant holding a body.

**A spawned group can live as long as its root.** `SceneSpawnService::RequestSpawn`
takes a `SceneSpawnLifetime`; `OwnedByRoot` needs exactly one root record and
despawns the rest of the group at the pump after its root dies. `Root(id)` names
the single root a group was published with.

`app/BodySpawns` is replaced by `participant_spawn/ParticipantBodySpawns`. It
holds pending requests only, hands a landed body over through
`AssignParticipantBody`, and leaves group lifetime to `OwnedByRoot`, so games no
longer bind `ReapBody` to it. `participant/`, `participant_spawn/`,
`runtime/spawn/`, `world/scene/SceneInstanceGroup.h`, and the math headers
`Transform3f` is built from join the fingerprint.

## v27

**Spatial queries and perception.** `Engine` holds a `CandidateEvaluator`
(`TryCandidates`) and the perception query bindings, so its layout moved.
`PhysicsQueries::Raycast` gains a filtered overload taking `PhysicsQueryFilter`.
`spatial/candidates/`, `spatial/sight/`, `perception/` and `debug/DebugLines.h`
join the module-facing headers.

**Engine components.** `SightSensor` and `SightTarget` join the engine's
component set, after the animation components, which moves no existing
component's dense index or wire key.

**Entity order.** `EntityId` gains a defaulted three-way comparison (index, then
generation). Its layout is unchanged.

**Engine vocabulary.** `InstallEngineVocabulary(World&)` declares the engine's
verbs and the `perception.*` queries; a host that called `DeclareEngineVerbs`
alone sees no perception queries.

## v28

AbilityKit 2 (`docs/plans/abilitykit-2.md`); this entry gathers every stage of
that epic, which bumped the version once.

**Effects.** `ApplyEffect` takes the `FixedSimTime` it is applied on and an
optional `LeaseOwner`; `TickEffects` drops its delta (one call is one tick's
lifetime pass); `RemoveEffect` and `RemoveEffectsOwnedBy` are new.
`ActiveEffect` counts whole ticks and records its owner, application sequence and
granted tags. `CheckEffectCosts` (`effects/EffectCost.h`) is new.
`EffectRegistry::Register` refuses a definition granting more than
`kEffectGrantedTagCapacity` tags.

**Abilities.** `TryActivateAbility` and `ProcessAbilityActivations` take a
`FixedSimTime`.

**Physics queries.** `SweepShape` and `OverlapShape` gain filtered overloads
taking `PhysicsQueryFilter`, as `Raycast` did in v27.

**Input edges.** `InputFrame` logs button transitions in order
(`TransitionLog`, `SetButton`, `ClearTransitions`) in place of its six edge vectors;
`ConsumeKeyPressed` is gone. `InputActionFlags` gains `Interrupted`;
`InputActionView` and `InputActionTickRecord` carry the pass's ordered
`InputActionEdge` list. `InputEdgeLatch` is replaced by `InputMotionLatch` and
`InputEdgeAttribution`, and `AccumulateInputFrame` by `AttributeInputFrame`.
`NetCommandRecord` and `PawnCommandTick` carry edges; net protocol 7.

**Content vocabulary.** `DataFieldKind::StableKey` is appended (with
`IsValidStableKey`). `gameplay.attribute_declarations` and `effect.definition` are
engine data subtypes; `EffectRegistry::Define` is new.
`assets/runtime/ContentTagDeclarations.h` is now `ContentVocabulary.h`, adding
`DeclareContentVocabulary`, `RefreshContentVocabulary` and
`ReleaseContentVocabulary`.

**Catalogs.** `VerbDefinition` gains `Kind` (`VerbKind::Instant` or `Lease`),
`Scope` and `Prediction` (`authored/AuthoredClassification.h`), all part of the
contract. `VerbInvocation` carries `Owner` (`ecs/LeaseOwner.h`, which replaces
`EffectOwner`) and `Step`; `VerbInvocationSource` carries `Scope`.
`VerbAdmission` appends `ScopeMismatch` and `KindMismatch`, and `VerbTraceEvent`
appends `Released`. `VerbDispatcher::AcquireLease` and `ReleaseLease` are new.
`AnimEventScope` is now `AuthoredScope`, with the same values.
`InstallEngineVocabulary` also declares every engine domain's verbs and leases
and the physics queries.
`ApplyEffect` takes a scale, recorded on `ActiveEffect`. `AnimRequest::Owner` and
`AnimRequestDesc::Owner` are `LeaseOwner`s, which moves the replication table
hash (the record's local size; the wire record is unchanged). `Engine`'s members
changed.

**Phased abilities.** The single-shot kit is gone: `AbilitySet`,
`AbilityActivation`, `AbilityActivationQueue`, `AbilityActivationSystem`,
`AbilityAnimation`, `AbilityAnimationLeases`, `TryActivateAbility`,
`ProcessAbilityActivations` and `AbilityRegistry::Register`. Abilities are the
`ability.definition` data subtype (`AbilityDeclaration`, `CompileAbilityDeclaration`,
`ResolveAbilityDeclaration`, `AbilityDefinition`); `AbilityRegistry` names them by
asset path (`Reserve`, `Define`, `Undefine`, `Revision`, `Generation`). New
components `AbilityGrants`, `ActiveAbilities`, `AbilityLocals` (kit),
`ActorTime` (time) and `AimOrigin` (controller); new resources
`AbilityGrantEntries`, `AbilityRequestQueue`, `AbilityTrace` and
`InputActionVocabulary`. `AbilitySystem` and `ActorTimeSystem` replace the
activation system, and `RegisterAbilityKitSystems` takes an `AbilityHost` and is
called by the engine for every host, not by games. `ability.activate`,
`ability.cancel`, `ability.grant` and `ability.revoke` join the engine vocabulary.
`VerbTraceRing` is built on `core/containers/BoundedRing.h`.
`CompileAuthoredConstant` and `ParseVerbBindingArgument` are public. Scenes name `AbilityGrants` (chunk `ABGR`) where they named
`AbilitySet`. `EffectDeclaration` gains `GrantedAbilities`; `AbilityEffectGrants`,
`DeclareEffectGrants`, `ParseAbilityGrantEntries` and `AbilityGrantEntriesSchema`
are new.

**Actor time.** `ActorTimeLeases` (time) with `AcquireActorTimeLease`,
`ReleaseActorTimeLeases`, `PruneActorTimeHistory`, `ActorScaleAt` and
`ActorScaleLimits`; `ActorTicksAdvanced`, `ActorTicksSince`; `ActorTimeSystem` takes a
console and `AdvanceActorTime` a tick. The `time.scale` lease joins the engine
vocabulary. `EffectDefinition` and `ActiveEffect` gain a `TimeDomain`, and
`EffectDefinition` a `TimeScale`. `ActorTimeDilated` (time) is new, `CharacterMovement` derives
`ActorTime`, and `StepScaledCharacterTick` and `DilatedCharacterStepSystem` are new;
the bulk movement queries and the character drive exclude dilated characters.
`AnimPlayback` gains `TimeScale`, `RetimedTick` and `RetimedSeconds`, with
`RetimeAnimPlayback` and `RestartAnimPlayback`; `ActorScaleOnTick` and
`ActorScaleValue` (time) are new; a root-motion sample's velocity is per second of
actor time. `AuthoredPredictionName`, `EffectiveAbilityBinding` and `abilities/AbilityValueNames.h`
(the port, local-type and hit-field names) are new. `EngineVocabularyBindings` (`app/EngineVocabularyBindings.h`) is new and holds
the engine's domain operations and their bindings, the perception query bindings
among them, in place of `Engine`'s own members;
`AbilityEndReasonName` and `AbilityRefusalName` are defined.

**Held motion.** `movement/components/HeldMotion.h` (`MotionBursts`, `TetherSession`,
`LocomotionModeLease`) joins `CharacterMovement`'s derived set, so every character's
archetype gains them; `LocomotionModeId` moved to `movement/LocomotionModeId.h`.
`StepHeldMotion`, `HeldMotionSystem` and the `movement.burst`, `movement.tether` and
`movement.mode` leases (`MovementVerbs.h`) are new, and the replay kernel resumes the
burst and tether slots.

**Ability presentation.** `AbilityCueLog` (`sencha.ability_cue_log`) and
`AbilityPresentationState` (`sencha.ability_presentation_state`) join the
`AbilityGrants` derived set; `AbilityRecord` gains `LastPoint`, `LastNormal` and
`LastTarget`, and `AbilityOp` gains `Pulsed`. The `cue.presentation` data type
(`CuePresentationData.h`), `CuePresentationLibrary`, `AbilityPresentationSystem` and
`AbilityHost::Presents` are new, as are the `audio.play` verb and `audio.loop` lease
(`audio/AudioVerbs.h`), which join the engine vocabulary.

**Presentation layers.** `AnimRigLayer` and `AnimBoundLayer` gain `Presentation`;
`AnimPresentationRequests` (`sencha.anim_presentation_requests`) joins
`AnimationComponents`, composed under the new `AnimRigPart::Presentation`;
`AnimLayerRequests` and the `anim.present` verb (`AnimRequestOperations::Present`)
are new; `CollectAnimEvents` takes the presentation set beside the simulation's.

**Completion and lost targets.** `VerbDefinition` gains `Completes` (part of the
contract), `LeaseStep` gains `Probe`, and `VerbDispatcher::LeaseHolds` is new;
`movement.burst` and `movement.tether` complete. `AbilityTransitionTrigger` gains
`Complete` and `AbilityConditionKind` gains `TargetLost`.

**Ability replication.** `ActiveAbilities` and `AbilityCueLog` replicate through
codecs (`ActiveAbilitiesWire.h`, `AbilityCueLogWire.h`, precisions in
`AbilityWirePrecision.h`), which moves the replication table hash.
`ActiveAbilities` derives `AbilityCueLog` and `AbilityPresentationState`.
`AbilityRegistry` gains `WireKey` and `FindByWireKey`; `Fnv1a32` and `NameWireKey`
join `core/hash/Fnv1a.h`, which the tag registry and `AnimStableKey` now use; and
`WireTag`/`LocalTag` (`gameplay_tags/GameplayTagWire.h`) are what codecs translate
tags with.

**Received impulses.** `AnimRequest` gains the local-only `Received` and
`Observed`; `NoteAnimImpulsesObserved` and `kAnimReceivedImpulseTicks` are new.

**Owner state and shared tags.** `GameplayTagContainer`, `AttributeSet`,
`AbilityGrants` and `ActorTimeLeases` replicate through codecs
(`GameplayTagContainerWire.h`, `AttributeSetWire.h`, `AbilityGrantsWire.h`,
`ActorTimeLeasesWire.h`), moving the replication table hash.
`GameplayTagRegistry::SetReplicatedToAll`/`IsReplicatedToAll`,
`AttributeRegistry::WireKey`/`FindByWireKey` and
`AbilityGrantEntries::FindByWireKey` are new; `GameplayTagDeclarations` gains
`ReplicatedToAll`, read from an optional `replicate_to_all` list.

**Activation identity.** `AbilityRecord` gains `Identity` and
`AbilityActivationIdentity` is new; lease owner keys, `AbilityCueEntry::Activation`
and `AbilityPresentationState`'s shown records use it instead of `Sequence`, and the
record's wire form no longer carries `Sequence`.

**Prediction journal.** `PredictionJournal<T>` (`prediction/PredictionJournal.h`)
holds a client's guesses until the authority decides them; `AnimRequestJournal`
keeps its guesses in one.

**Ability prediction.** `AbilityRecord` gains `Predicted`; `AbilityPredictedCues`
joins the kit's components and `ActiveAbilities`' derived set;
`AbilityPredictionJournal`, `AbilityLeaseOwner`, `ReleaseAbilityLeases`
(`AbilityLeases.h`), `IsAbilityRecordShadowed` and `AbilityCueOccurrence` are new;
`AbilityPresentationState` gains the guessed-cue memory and departed records; the
ability pass runs on a client for its predicted pawn.

**Review of the merged kit.** `ActiveAbilities`, `AbilityLocals` and
`AbilityPresentationState` hold `kAbilitySlotCapacity` records: the authority's
`kAbilityRecordCapacity`, then `kAbilityGuessCapacity` guess slots
(`AbilityCapacity.h`). `AbilityActivationIdentity` takes the grant's id, which the
record's wire form now carries; `AbilityCueEntry` gains `Ordinal`, which the cue
log's wire form carries and `AbilityCueOccurrence` hashes with the target. The
replication table hash moves. `AbilityGrantEntries` rebuilds when the tag registry
grows, and a binding whose context names an unregistered tag is unbound.
`AbilityRefusal` appends `PredictionFull`; `AbilityPredictionJournal::Track` and
`Full` are new, and `Note` only updates guesses the journal already tracks.

**Engine teardown.** `Engine` declares its `BackRouter` before the pause menu and
options page that lease consumers from it, so they hand their leases back to a
live router at shutdown; a windowed host with a pause menu aborted on exit
("pure virtual method called"). The member order is part of the layout.

## v29

A render feature batch commits whole or not at all.
`Renderer::CommitStagedFeatures` takes no failed-id list: a Setup that returns
false withdraws every feature of the batch already set up, last first, so false
means nothing staged in it is registered. `Renderer::AddFeature` takes a
`FeatureRegistration` in place of a `RenderFeatureScope`, and commits that one
feature alone, leaving anything another host staged untouched; a named feature
is checked against the registered ids and its dependencies as a staged one is.

## v30

Navigation agents (`docs/plans/navigation-agent.md`); this entry gathers every
stage of that plan, which bumps the version once.

**Movement.** `MotionRequest` gains `PlanarOverridden`, set by `ComposeMotion`
when an action, root motion or held motion replaced the locomotion mode's
planar velocity. A dilated character's step now writes its last composed
request back to the component.

**World.** `RuntimeWorld::ZoneOf` names the zone whose partition holds an
entity. `ParseEntityText` (`ecs/EntityText.h`) reads what `AppendEntityText`
writes.

**Navigation.** `kNavMaxTraversalKinds` names the per-zone cap on distinct
traversal kinds (64, unchanged).

**Navigation agents.** `NavAgent` (authored: build profile name and policy
asset), with derived `NavAgentRequest` and `NavAgentProgress`, joins
`NavigationComponents`. `RequestNavigation`, `CancelNavigation` and
`ReadNavigation` (`navigation/NavAgentRequests.h`) are the request API;
`navigation/NavRouteFollowing.h` holds the path-following geometry.
`NavAgentSystem` (`navigation/NavAgentSystem.h`), registered by
`RegisterNavigationAgents`, follows them; `NavPlanQueue` and `NavRoutePlanner`
(`navigation/NavRoutePlanning.h`) are its queue and planning batch.
`navigation/NavTraversal.h` adds the traversal executor table
(`NavTraversalExecutors`, `RegisterNavTraversal`) and the engine's walking and
jumping executors.
`navigation/NavigationVerbs.h` declares the `navigation.move_to`,
`navigation.approach` and `navigation.stop` verbs and the `navigation.phase`,
`navigation.failure` and `navigation.remaining` queries; `EngineVocabularyBindings`
gains `BindNavigation`. `NavPlanarDirection` joins the path-following geometry,
and the navigation enums gain `EnumSchema`s.

## v31

Triggers, since generalized into responses in v32 (`docs/gameplay/responses.md`).

**Physics.** `CollisionShape` gains `Center` and `Orientation`, its primitive's
pose in its body's frame, and an equality operator. `Collider` gains a scene
schema (`collider`, chunk `COLL`); its cooked-mesh handle is not persisted.
`physics/CollisionShapeSchema.h` holds the shape's schema.

**Serialization.** `IWriteArchive` and `IReadArchive` gain `Subtree`, a value
whose shape no schema fixes, written whole; new vtable slots.

**Metadata.** `EditorVisual` gains `Kind::VolumeTint` and its `Fill` and `Edge`
colours.

**Logic.** `Trigger` (`logic/Trigger.h`) joins `LogicComponents`, declared in
`logic/LogicRegistration.h` (formerly `VerbRelayRegistration.h`), with its
sequence store (`logic/TriggerSequences.h`, `logic/VerbSequence*.h`),
`TriggerSystem` and the `trigger.*` verbs.

**Movement.** `movement.launch` joins the engine vocabulary.
`StepScaledCharacterTick` takes the tick's `CharacterTickContributions`.

**Gameplay tags.** `GameplayTagQueryNames` and `ResolveTagQuery` move to
`gameplay_tags/GameplayTagQueryNames.h`; `AbilityTagQueryDecl` names it.
`EntityMatches` (`gameplay_tags/EntityMatch.h`) is the entity condition
abilities and sequences share.

**Authored.** `MatchAuthoredArguments` (`authored/AuthoredArgumentMatch.h`)
pairs a call's authored arguments with the ones declared; ability, candidate
and sequence query calls compile through it. `DataEditorHint::Widget` gains
`"direction"`.

## v32

Responses (`docs/gameplay/responses.md`): an entity's authored answers to the
occurrences delivered at it, generalized from v31's triggers.

**Logic.** `Trigger`, `TriggerActivation`, `TriggerCooldownScope`,
`TriggerSystem`, `TriggerSequences`, `TriggerSerializer` and
`TriggerOperations` are removed. `Responses` (`logic/Responses.h`, scene key
`responses`, chunk `RSPN`) takes `Trigger`'s place in `LogicComponents`: a
content key into the World's `ResponseDefinitions` (`logic/ResponseSet.h`) and
two state masks. `ResponsesSystem` (`logic/ResponsesSystem.h`) replaces
`TriggerSystem`, with `Deliver<E>(subject, occurrence)` for native producers
and `logic.responses.*` cvars in place of `logic.trigger.*`.
`ResponseOperations` (`logic/ResponseVerbs.h`) declares `responses.enable` and
`responses.disable` in place of `trigger.enable` and `trigger.disable`, and
keeps `trigger.interact`; `EngineVocabularyBindings::Triggers` becomes
`Responses`. `TriggerInteractions` becomes `SensorInteractions`, whose requests
carry the tick they were made in.

**Sequences.** `SequencePort` carries the `DataFieldKind` and vector length of
the field it reads in place of `SequencePortKind`, which is removed.
`SequenceConditionKind` gains `Tag`. `VerbSequenceStore::Intern` takes the event
whose payload a sequence reads; `Revalidate` reads compile stamps once per pass,
which now include the event catalog; `PortsFor` builds a sequence's ports.

**Authored.** `AuthoredEventDefinition` gains `Instigator`, which takes part in
the event's contract. The engine declares the `sensor.*` events.

**Gameplay tags.** `GameplayTagQuery::Matches` gains a single-tag overload.

**Zone state.** `ZoneStateStore` gains per-entity component state records.

**Physics.** A body's shape takes its entity's scale when the body is built
(`ScaledCollisionShape`, `physics/CollisionShape.h`): an authored collider is
in its entity's frame, as its mesh is. A trigger volume's cooked box is fitted
unscaled accordingly.

## v33

Projectiles (`docs/gameplay/projectiles.md`): launched prefabs the authority flies
and every machine draws.

**Projectile.** New `ProjectileComponents`, registered with the engine's:
`Projectile` (`projectile/Projectile.h`, scene key `Projectile`, chunk `PROJ`),
authored on a prefab root;
`ProjectileFlight` (`projectile/ProjectileState.h`), replicated through a codec
for its instigator; and the authority-only `ProjectileMotion`, whose lifetime
keeps the `ProjectileCount` resource. `ProjectileSystem`
(`projectile/ProjectileSystem.h`) is registered by the engine after the game's
systems when the game registered physics, ordered after `AbilitySystem` and
before `AttributeResolveSystem`. The engine declares `projectile.launch`
(`projectile/ProjectileVerbs.h`) and the `projectile.hit` event
(`projectile/ProjectileHit.h`).

**Physics.** `PhysicsWorld::GetGravity`.

**Net.** `ReplicationInterpolation::PresentedAuthorityTick`, the authority tick a
mirrored entity is drawn at, which `ReplicationInterpolationSystem` now reads.
`NetPrefabSpawner` no longer takes the `RuntimeWorld` it never used: it builds
into whichever World `Instantiate` is handed, as its schema describes it.

## v34

Reversible mesh overrides (`docs/renderer/mesh-overrides.md`) and the owner
identity cosmetic changes are held by.

**Components.** `MeshOverrides` (`render/MeshOverrides.h`, runtime only) joins
`RenderComponents`. Every generated component companion now includes
`math/MathSchemas.h`, so a component's math members flatten the same in every
translation unit; the generator's output changed, which moves the fingerprint.

**ECS.** `ChunkView::TryRead<T>()` reads a column a query does not filter on,
empty where the chunk lacks it.

**Presentation.** `PresentationWriterId`, `PresentationOwner`,
`PresentationOwnerPrecedes`, `PresentationWriters` and
`RegisterPresentationWriter` (`presentation/PresentationOwner.h`) are new.

**Render.** `SetMeshOverride`, `ClearMeshOverride`, `ComposeMeshOverrides`,
`ApplyMeshOverrides`, `MeshOverrideContributions` and `MeshOverrideSystem` are
new; `ResolveSectionSlot` (`render/SectionMaterial.h`) is the slot rule
`ResolveSectionMaterial` now uses.

## v35

Attachments (`docs/gameplay/attachments.md`): entities worn at named rig
sockets or at an entity's origin.

**Components.** `AttachmentSet` and `Attachment` (`attach/AttachmentComponents.h`,
runtime only) are a new `AttachmentComponents` set; `PresentedWith`
(`render/PresentedWith.h`) joins `RenderComponents`.

**Attach.** `AttachToSocket`, `AttachToOrigin`, `Detach`, `DestroyAttachment`,
`DestroyAttachmentsOf`, `CreateMeshAttachment`, `UpdateMeshAttachment`,
`FindAttachment`, `ForEachAttachment`, `InstallAttachments`,
`AttachmentsInstalled` and `PlaceAttachments` (`attach/Attachment.h`) are new.

**Registration.** `SystemRegisterContext` gains `Presents`.

**ECS, assets and math.** `World::ReplaceComponent<T>` (the new value's `OnAdd`
before the old value's `OnRemove`), `AssetStoreTable::FindList`,
`Transform3d::FromMat4` and `Quat::FromPitchYawRollDegrees` are new;
`CameraRenderData::Excludes` is the camera exclusion rule extraction applies.

## v36

`presentation.attach` (`attach/AttachmentVerbs.h`): a cosmetic lease holding a
static mesh at a socket of its target, so an ability phase can show a prop from
content alone. `EngineVocabularyBindings` gains the `AttachmentOperations`
provider. `kAbilityMaxPhasePresents` and `kAbilityMaxSustainedPresentations`
(`abilities/AbilityCapacity.h`) bound what a sustained presentation's lease key
can name: an ability compile refuses a phase with more presents, and a cue
presentation declaration reports a cue sustaining more.

## v37

Camera presentation effects (`docs/gameplay/camera.md`, "Camera shake and
field-of-view scale").

**Components.** `CameraSubject` (`camera/CameraSubject.h`, runtime only) joins
`CameraComponents`: whose view a camera presents. `SetCameraSubject` sets it.

**Camera.** `camera.shake` profiles (`CameraShakeProfile`,
`CompileCameraShakeProfile`, `RegisterCameraShakeData`), the World resources
`CameraShakeState` and `CameraFovScaleState`, the shared `CameraEnvelope`,
`CameraEffectClock`, `CameraEffectTiming`, `CameraViewSubject` and
`CameraViewIsOwnedBy`, and `PresentCameraEffects`, which render extraction runs
for the camera it draws. The engine declares `camera.shake`,
`camera.shake.hold`, `camera.fov_scale` and `camera.fov_scale.hold`.

**App.** `EngineVocabularyBindings` holds the camera operations.

**Authored.** `MakeCosmeticVerb` (`authored/VerbRegistry.h`) and
`VerbDispatcher::GetDataAssets`.

**Core.** `SplitMix64` (`core/hash/SplitMix64.h`).

## v38

A targeted Use (`docs/gameplay/responses.md`, "Use").

**Logic.** `logic/InteractUse.h`: the `interact.use` verb and occurrence
(`InteractUse`, `InteractUseOperations`, `DeclareInteractUseVocabulary`) and the
read-only `FindUseCandidate`. `ResponsesSystem::Availability`, with
`ResponseReadiness` and `ResponseAvailability`, answers whether a subject's
responses would answer an occurrence without delivering it. `trigger.interact`
and `sensor.interact` are unchanged.

**App.** `EngineVocabularyBindings::BindInteraction` holds the use operations.

## v39

The frame's presented view, published once and shared by overlays and render
extraction (`docs/gameplay/camera.md`, "The presented frame").

**App.** A `PresentationUpdate(PresentationUpdateContext&)` schedule phase
(`EngineSchedule::RunPresentationUpdate`) runs after every FrameUpdate system
and before UI layout, with the published `PresentedFrame` in its context.
`RunPresentationPhase` (`app/PresentationPhase.h`) is that step: it publishes
the frame, then runs the phase. The fingerprint now covers
`camera/PresentedFrame.h`, `camera/PresentedView.h`,
`render/CameraProjection.h` and `time/FrameClock.h`, which reach a module
through the frame contexts.

**Camera.** `camera/PresentedFrame.h`: the `PresentedFrame` snapshot,
`ResolvePresentedFrame` (read-only), `PublishPresentedFrame`,
`EnsurePresentedFrame`, `TryPresentedFrame` and `ProjectWorldPoint`;
`PresentedFrame::Publication` counts publications, so a frame resolved again
after overlays laid out against it shows.
`PresentCameraEffects` measures shake falloff from the camera's drawn pose.

**Render.** `ProjectWorldPointToViewport`, `ViewportRect`, `ViewportPlacement`
and `ViewportProjection` in `render/CameraProjection.h`.
`CameraRenderDataSystem::Build(const PresentedFrame&, ...)`; the active-camera
overload now resolves through it.

**World.** `PresentationPoseOf` composes an entity's local transform onto its
parent's drawn pose instead of returning its WorldTransform, so it is right
before presentation propagation runs as well as after it.

## v40

The presentation layer: an HDR scene target, a post-processing phase, and outlines.

**Frame.** `RenderPhase` gains `Post` and `Output` and renumbers `ApplicationUi` and
`DevelopmentOverlay`. `MainColor` features record into a per-presentation scene target rather
than the swapchain scope, so a host registering its own owes an `OutputRenderFeature(params)` for
that presentation; `DefaultRenderPipeline::AddMeshRenderFeature` registers one.
`DebugLineRenderFeature` records in `Output`. `FrameContext` gains `SceneColorBindless`,
`SceneExtent` and `ScenePost` (`ScenePostState`). `RenderTargetDesc` gains `Lifetime`,
`RenderTargetView` gains `ColorAccess`, and `GpuScope` gains `PhasePost` and `PhaseOutput`. New:
`FullscreenPass`, `OutputTransformPass`, `SceneScopeFormats`, `kSceneColorFormat`,
`RenderTargetAccess`, `RenderTargetLifetime`, `FormatNeedsShaderEncode` and
`VulkanQueueService::RequiresSecondQueue`.

**Tone mapping.** The scene target is `RGBA16F` holding linear scene-referred light, and exposure
and the shoulder move into `OutputTransformPass`. `RenderLightSet` loses `Exposure`, `TonemapKnee`
and `TonemapEnabled`, now `OutputTransformParams`, filled by `ApplyOutputTransformCVars`.
`SkyGradientParams` and `SkyPushConstants` lose their output fields, and `MeshViewUniforms` replaces
`StyleParams` and `TonemapEnabled` with `DiffuseWrap` and `MinAmbient`. A game's emissive values
render as before except on blended surfaces, which now blend in linear light before the transform.

**Post effects.** `Game::OnRegisterPostEffects(PostEffectCatalog&)` is a new trailing vtable slot,
and `Engine::PostEffects()` reaches the catalog. New: `PostEffectContributions` with `SetPostEffect`,
`ClearPostEffect` and `ClearPostEffectsOf`, `PostEffectFrame`, `PostEffectChain` and
`PostRenderFeature`. `presentation/PresentationContributions.h` is the store post effects, outlines
and mesh overrides share, so `MeshOverrideContributions::ByEntity` is now one. The SDK installs
`SenchaShaders.cmake` and `post_effect.glsli`, and sets `SENCHA_SHADER_INCLUDE_DIR`.

**Outlines.** New: `render/outline/OutlineContributions.h` (`RegisterOutlineStyle`, `SetOutline`,
`ClearOutline`, `ClearOutlinesOf`, `IsOutlined`, `OutlineFrame`, `ExtractOutlines`),
`OutlineRenderFeature`, `OutlineMaskTargets` and `MeshForwardPass::DrawOutlineMask`.
`MeshViewUniforms::DebugViewPad0` becomes `OutlineStyleSlot`, and `RenderExtractionSystem::Extract`
takes an optional `OutlineFrame`.

**Fingerprint.** `render/post/`, `render/outline/` and `presentation/` headers join the
fingerprint, since `Engine` holds the catalog by value ahead of members a module reaches through
inline accessors, and a module builds effect, outline and owner values. `post_effect.glsli` joins
too: a module compiles its push block into its own SPIR-V. A game includes
`render/outline/OutlineContributions.h` for the outline calls and `OutlineStyles.h` comes with it;
`OutlineFrame` and `ExtractOutlines` are in `OutlineFrame.h`, which only a renderer needs, and the
chain's per-frame list is `render/post/PostEffectFrame.h`.

`OutlineStyleDesc::WidthDp` is in density-independent pixels, scaled by the display at
extraction through the new `RenderExtractContext::PixelsPerDp`; `ExtractOutlines` takes that
scale. `PresentationLifetimeSystem` replaces `PostEffectLifetimeSystem`, and outline
extraction takes a `const World&`.

## v41

**Material shaders.** `Game::OnRegisterMaterialShaders(MaterialShaderCatalog&)` is a new trailing
vtable slot, and `Engine::MaterialShaders()` reaches the catalog, which `Engine` holds by value.
`PostEffectCatalog` derives from the new `render/ShaderCatalog.h`. `Material` gains `Shader` and
`ShaderParams`, and `MeshPushConstants` grows from 80 to 112 bytes with `Params`. The SDK installs
`mesh_view.glsli` and `mesh_material.glsli`, which join the fingerprint with both catalog headers.

**Time and blending.** `PresentationTime`, `PresentedFrame` and `CameraRenderData` gain the
presented moment (`SimulationSeconds`, `TimeSeconds`), which reaches `ViewPositionTime.w`.
Blended surfaces composite premultiplied, so their emission is no longer scaled by alpha.

**Bloom.** `PostEffectDesc` and `PostEffectType` gain `Kind`, and the engine registers
`sencha.bloom`. `ShaderCatalog` leaves the empty-shader check to each catalog, since a bloom
type has none.

**Presentation settings.** `LoadedLevel::Manifest()` reaches the loaded world's manifest, which
gains `Presentation`, as `GraphRecord` does. `PresentationSettingsSystem` joins the engine's
systems. Cooked scenes move to `.smap` version 2 for the optional `PRES` section, so every
level recooks; `WriteCookedScene` takes the scene's layer. See
[presentation-settings.md](../renderer/presentation-settings.md).

## v42

Mechanisms for enemies that sense, remember, choose and strike, for
naming where a strike lands, and for answering the effects that land.

**Perception.** `ObservationMemory` (component, `OBSM`) and
`ObservationMemorySystem`, which `RegisterPerception` now schedules after
`PerceptionSystem`. `HearingSensor` (component), `PerceptionStimuli` and the
`perception.stimulus` verb; `PerceptionSystem::LastStimuli` and `LastHeard`.
`PerceptionComponentRegistration.h` registers the two new components, and
`PerceptionVocabulary.h` gains the memory queries and `PerceptionSenses::Hearing`.

**Selection.** `logic/selection/`: `SelectionTableDesc`, `SelectionTable`,
`SelectionTableData` (`selection.table`) and `SelectionEvaluator`.
`math/SeededPick.h`, `authored/AuthoredQueryCall.h` and
`gameplay_tags/GameplayTagQueryNames.h` are shared by the table and candidates.

**Candidates and navigation.** `NavDistanceToEdge` and
`ZoneNavigation::DistanceToEdge` with `NavEdgeDistanceResult`, behind the new
`escape_routes` and `edge_distance` measures; `CandidateRun::CandidateFlood`.

**Physics.** Every `CharacterVirtual` carries an inner body on the
`CharacterBody` layer, which queries strike and nothing collides with;
`CharacterMoverConfig::Owner` names the entity it answers for.
`PhysicsQueryFilter::IncludeCharacters` (default true) and `RaycastShape`.
`HitRegion` (component) and `HitRegionResolver`.

**Projectiles.** `ProjectileHit::Region`, the sixth `projectile.hit` payload
value. `Projectile::HitScaleQuery` (`hit_scale_query`) scales a strike's
effects; `ProjectileSystem::Services::Queries` answers it. Characters are
struck through their bodies, so `SweepCharacters` is gone.

**Effects and reactions.** `ApplyEffect` takes a trailing `EffectSource`, and
`EffectDefinition` gains `Kinds`. `EffectApplicationLog` records what each
application changed. `effect.apply` gains optional `instigator` and `from`
arguments. `EffectReactions` (component, `EFRX`), `effect.reaction_profile`,
`ReactToEffect` and `EffectReactionSystem`, which every host registers.
`movement.impulse` and `MovementOperations::Impulse`.

**Groups.** `ObservationMemoryEntry::Facing`, `ObservationMemory::Prefer`, `ObservationSharing`
(component, `OBSS`) and `PerceptionSenses::Shared`. `ClaimBoard`,
`claims.hold`, `claims.count` and `claims.held`. The `crowding` candidate
measure and `CandidateRun::ProjectNav`.

**Worn lights.** `PointLightComponent::PacksFirst`, a runtime-only field outside
the scene chunk. `LightAttachmentSpec`, `CreateLightAttachment`,
`attach/AttachedLight.h` (`AttachedLightState`, a World resource on every
`RuntimeWorld`) and the `presentation.light` lease. `CameraEffectClock::At`.

**Storage.** `Archetype::RowsFitChunk`, and a row too large for a chunk is fatal
in every build. `AbilityGrants` and `ActiveAbilities` no longer derive
`AbilityPredictedCues`; `AbilitySystem` adds it to the actor a client predicts.
`EngineSchedule` can time its systems (`SetTimingEnabled`, `CollectTimings`) and
host work (`ScheduleFrameWorkScope`).

## v43

**Lines and tethers.** `ContactLine` gains `max_length`, `leash_slack`,
`rehit_seconds`, `slots` and `slot_spacing`, and `ContactLineState` what they need;
prefabs carrying one must be recooked. `ProjectileLaunch` gains `MaxDistance`.

**ECS chunk storage.** `Chunk::Data` is now a pointer to a block taken from a
`ChunkBlockPool`, null while the chunk is empty. `World(std::shared_ptr<ChunkBlockPool>)`
shares a pool between Worlds; `Archetype::Blocks` must be set before a standalone
archetype makes a chunk. A pool keeps at most the larger of 64 blocks and a quarter
of those in use.

**Pooled activations.** `ActiveAbilities::Records` became `Slots`, a handle each;
records and locals live in the `AbilityActivations` World resource. The
`AbilityLocals` component is gone, and `AbilityRecordLocals` stays. Read through
`AbilityActivations::Record`, `IsAbilityLive` or `AbilityRecordsOf`.
`IsAbilityRecordShadowed` takes the activations. `ReplicationWireContext::Receiving`
is the writable World where a snapshot is applied. The wire is unchanged; the
replication table hash moved with `ActiveAbilities`' local size.

**Staggered sight.** `perception.sight.scan_interval_ticks`, `SightStats::HeldScans`,
`PerceptionFrame::AddHeld` and `LastScanRows`, and `ObservationPreference`.

**Pose storage.** `AnimPoseState::Layers` moved to `AnimPosePool::Slot::LayerStates`,
sized to the rig. A layer's own pose is kept only with `AnimPosePool::RetainLayerPoses`.

**Ability requests.** `AbilityRequestQueue::Push` no longer refuses and returns
nothing; `kAbilityRequestCapacity` became `kAbilityDormantRequestCapacity`, which
bounds only requests waiting on a dormant actor. A request's `Origin` counts that
actor's requests in the pass, not its place in the queue.

**Contact lines.** `line/`: `ContactLine`, `ContactLineSpan`, `ContactLineState`,
`ContactLineSystem`, `line.extend`, `line.cut`, `line.anchored` and
`line.anchored_within`.

**Projectiles.** `Projectile::Ignores`; `ProjectileStops`, what ended this tick.

**Navigation.** `NavLink::Anchored` and `AnchorOffset`, carried through
`NavLinkRecord`, `NavLinkInfo` and `NavRouteStep`; `.snav` format 2, so every zone
recooks. `NavTraversalExecutor::Abort` takes the executor's memory, and
`NavTraversalFrame::Ability` names the policy's ability. `NavTraversalCost::Ability`,
`kNavCrossByAbility`, `CollectNavCapabilities`, `NavAnchoredRelease`,
`NavAbilityCrossings` and the `navigation.crossing_*` queries.

**Abilities and movement.** A hold's `scope`; `AbilityOp::ForActivation`.
`TetherSession::Arrives` and `movement.tether`'s `until`. `physics.clear_path`.

**Frame scratch and skinned poses.** `EngineGraphicsConfig` gains the scratch pool floors and the skinned pose budget,
and the default scratch slice is 3 MiB. `RendererServices::Health`,
`Renderer::GetLastFrameHealth` and `RenderFrameHealth`. `ScratchTag` gains the
outline tags. `SkinnedPoseFrameData` loses `Ready`, and `SkinnedPosePass::Setup`
takes its dispatch capacity.

## v44

**Decision agents.** A new component, `DecisionAgent`, holds what an entity choosing its own options tracks.
`DecisionAgents` decides for every one from a `DecisionProfile` that a game embeds in its own profile. The game
registers its inputs and slots by name and adds its own state through `DecisionHooks`. See
`docs/gameplay/decision-agent.md`.

**Considerations.** `SelectionConsiderationDesc`, `SelectionConsideration` and `CandidateCriterion` hold a
`ConsiderationRule` in place of their own mode, bounds, curve, weight and unmeasured score.
`SelectionConsiderationMode` and `CandidateCriterionMode` are both `ConsiderationMode`.

**Helpers a game had written for itself.** `Sees`, `PredictMotion`, `NavAgentQueryRequest` and `NavCheckReach`
(also `NavigationQuery::CheckReach`), `CollectGroupMembersWithin`, `DescribeSelectionTrace`,
`DescribeCandidateTrace` and `GameModuleRun`. Authored values: `AuthoredField<T>`, `ReadAuthoredArgument<T>`
and `DataField::OptionalNumber`.

**Shared machinery.** `SpareRetention` replaces the retention constants of `ChunkBlockPool` and
`AbilityActivations`. `presentation/HeldEffects.h` starts, releases and retires held lights, shakes and pulses.
Also new: `AuthoredNameResolver`, `AppendSourcedCue`, `PlaceSpawnedRoot`, `ProjectileStops::Find`, and
`ProjectileSystem::PrefabOf(AssetRef)`. Overlap queries return each entity once, in identity order.

## v45

**View motion.** New components: `StrideCycle` (opt-in, authored), `CameraBob`,
`CameraTilt`, `PresentationOffset`, `InheritsPresentationOffset` and
`AnimFactSubject`, which move every later component's dense index and wire key.
`ResolvedMovementTuning` gains `StrideLength`, `MovementTuningPatch` a
`stride_length`. `PresentedView` gains `Offset`. `CameraShakeOffset` is
`CameraViewOffset` (`camera/CameraViewOffset.h`), and `ApplyCameraShake` is
`ApplyCameraViewOffset`. `PropagationEntry` gains `ParentOffsetPtr`.

**Animation.** Fact slots `from: subject`; the `rate` and `spring` derivations,
with `AnimDerivedFactDecl::Damping`; `AnimDerivationMemory` reorders to hold a
spring's velocity at the same size. A behavior's `phase_fact` and
`FollowAnimPlaybackPhase`. A layer's additive `reference`. `BindLookAnimFacts`,
and movement's `StrideCycle` and `StrideSpeed` facts.

**Sockets.** `PresentedSocketPose`.

## v46

**Level change.** `Engine::LevelChanges()` returns the new `LevelChange`
(`app/LevelChange.h`), which replaces what is loaded as one deferred request
with observable outcomes. `LoadedLevel` gains `Loaded()` (a `LevelReference`,
`app/LevelReference.h`) and `Residency()`, and keeps its collision connection
across `Unload`. `ConsoleService::NoteLoadedMap` and `CurrentMap` are gone:
the loaded level is the one record of what is loaded.

**Participants.** `ParticipantLifecycle::ReleaseBody`, the session
projection's `ReleaseBody` and `Engine::ReleaseParticipantBody` let a body go
and keep its participant; `Retire` is that release followed by destroying the
participant.

**Conditions and bounds.** `ValueBounds` (`math/ValueBounds.h`) is the
authored `require` block. `ConsiderationRule::Min` and `Max` are its
`Bounds`. `SequenceConditionDesc::Expect` and `CompiledSequenceCondition::Expect`
are `Require`, and a query condition may bound a number.
`AuthoredValue::TryGetNumber`.

**Files.** `WriteFileBytes` replaces a file in one step; `WriteFileText`.

## v47

**Saves.** `Engine::Saves()` returns `SavedGames` (`save/SavedGames.h`):
write and restore requests, registered sections, the `save.write` and
`save.restore` verbs. `SavedGame`, `EncodeSavedGame` and `DecodeSavedGame`,
`SaveSlotFiles`. `EngineRuntimeConfig::SavesRoot`; `UserDataDirectory()`.
`LevelChangeRequest::ZoneState`. `LoadedLevel::CaptureState`.

**Zone state.** `ZoneStateLifetime` joins the world components after
`SceneInstance`, which moves every later component's dense index and wire key.
`ZoneStateStore` records each entity's lifetime and versioned component state,
captures live or at detach (`RecordCapture` replaces `RecordDetachCapture`),
and exports and installs its durable part. `ZoneComponentMemories` and
`CaptureZoneState` / `RestoreZoneState` (`zone/ZoneStateMemory.h`).
`ResponsesSystem` no longer captures or restores zone state itself.

**Files.** `HashedChunkFileWriter` and `ReadHashedChunkFile`
(`core/serialization/HashedChunkFile.h`); `SlugOf` (`core/text/Slug.h`).

## v48

**Spawn group identity.** `SmapPackageOptions::StripPersistentIdentity` is
`StripAuthoredIdentity` and also drops `scene_instance`, so every member of a
spawned prefab, placed members included, joins the spawn's group. A refused
group stamp fails the spawn.

**Grant entry wire identity.** `AbilityGrantEntries` names an entry on the wire
by the `NameWireKey` of its key and binding (`WireKey`), not of its key alone,
and `Intern` refuses a second entry of one ability with the same wire key
(`kAbilityGrantEntryRefusal`). `DeclareEffectGrants` returns the keys it could
not intern, and content declaration reports them. The grant codec's layout is
unchanged, so the replication table hash does not move; the word's meaning does,
so `kNetProtocolVersion` is 9. The ability pass revokes ended effect grants, and
grants whose entry a reload took off their effect, before it grants;
`AbilityTraceEvent` appends `GrantRefused`.

**Composition operator.** `core/composition/Composition.h` (`ComposeLayers`,
`ApplyCompositionPatch`, `CompositionReport`, `CompositionLogicalPath`) and
`JsonComposition.h`; `JsonEquals`. `DataFieldSchema` gains `MergeKey` and
`MergePolicy` (`DataMergePolicy`), which moves every later member;
`DataValueRules` gains `RequireMembers`. `ValidateDataAgainstSchema` takes a
`DataValidationMode`. `UnwrapDataField`, `DataFieldElement` and `ArrayMergeKey`.

**Composed data definitions.** `StageDataDefinition`, `DataDefinitionContext`,
`DataDefinitionStaging`, `DataSourceReader`, `IsAbstractDataDefinition` and
`SplitCompileError` (`assets/data/DataDefinitionStaging.h`); the data loader and
Kyusu both stage through it. A data envelope may name `extends`, `includes` and
`abstract`. `DataAssetLoader::StageRoot` and `RuntimeAssets::StageDataRoot` take
a reader; `CompiledDataAsset` and `DataAssetEntry` carry `Sources`;
`DataAssetCache::Register` and `ReloadInPlace` take them and `ComposedFrom`
answers the reverse. `AssetCommitResult` gains `Error`. A kind's `Reload`
returns `AssetReloadOutcome`, and `AssetKindRegistration` gains `ComposedFrom`,
which the hot reloader consults for every changed file. `PeekDataAssetEnvelope`.

**Fact schemas compose.** `animation.fact_schema` is subtype version 2:
`extends` moved from `data` to the envelope, and `slots` and `derived` are
append-only lists keyed by name. A version-1 file is refused with the note
`DataAssetTypeRegistration::Migration` carries, a new member; a game's version-1
schema that never extended anything only changes its version. `AnimFactSchema`
loses `Extends`; the binder's chain walk and `anim.fact.extends_cycle` and
`anim.fact.duplicate_slot` are gone, and a bound slot's `DeclaredAt` names it by
key. A rig's `sockets` compose by name. `DataAssetCache::GetCompositionSources`,
`AssetHotReloader::SetHostHeld`, `SourceReloadRoots::SetHeldFilter`.

**Scene composition schemas.** `IComponentSerializer` gains
`CompositionSchema()`, a new virtual with a default declared before the
destructor: a record schema saying how the component's scene form composes when
a prefab extends or includes another, or a placement patches it (which lists
merge by which member). `MakeKeyedListRecordSchema` builds the common shape.

**Grant source.** `AbilityGrant` renames `Effect` to `Holder` and gains
`Source`, which changes `AbilityGrants`' layout; `GrantAbility` takes the source
after the holder, `AbilityPort` gains `Source`, and `HasLiveActivationFrom`
joins `IsAbilityLive`. The grants wire sends the source in place of the holding
effect (`AbilityGrantsWireSources`, field `sources`): no bytes change, the
replication table hash does, and the protocol stays 9.

**Request selection.** `AbilityRequest` gains `Source`. An activation request
takes the grant with the highest effective priority, then the lowest grant id;
`AbilityEffectiveBinding::Priority` is resolved for an entry bound to no
action. `ability.activate` and `ability.grant` take an optional `source`.

**Late-bound references.** `ReplicationWireContext` gains `Unresolved`, and
`ReplicationClientIdentity` holds the `ReplicationDeferredReferences`
(`net/ReplicationDeferredReferences.h`) it translates again once an entity an
image named binds. No wire layout changes.

**Grant parameters.** `AbilityGrantDeclaration` and `AbilityGrantEntry` gain
`Parameters` (`AbilityGrantParameter`), which join an entry's content and its
wire key; `AbilityDeclaration` and `AbilityDefinition` gain `Parameters`
(`AbilityParameterDecl`, at most `kAbilityParameterCapacity`), `AbilityValue`
and `AbilityValueDecl` gain `Parameter`, and `AbilityValueSource` gains
`Parameter`. `AbilityGrantEntries::Parameters` answers an entry's resolved
values. Scene grants and effect grant entries read and write `parameters`; a
file without them loads as before.

**Override precedence.** `EffectModifier` and `EffectDeclaration::Modifier`
gain `Precedence`, authored `precedence` (default 0): of the overrides of one
attribute on one target the highest wins, and `effects/EffectSystem.h` declares
`EffectOverrideTies`, where a tie at the top is recorded once per attribute and
pair of definitions.

**Cost providers.** `abilities/AbilityCostProviders.h` declares the cost
provider catalog (`AbilityCostProviderCatalog`, its registration scope, and
`AbilityCostProviderDefinition` with `Check` and `Apply`, or `SpendsThrough` and
`Translate`), installed with the AbilityKit vocabulary. `AbilityCostGroupDecl`
and `AbilityCostGroup` gain `Target` (`AbilityCostTarget`) and `Resources`, and
`AbilityResolveEnvironment` gains `CostProviders`. `CheckEffectCosts` takes
`EffectCostRow`s (a target and an effect each) in place of one actor and a list
of effects, and `EffectCostCheck` gains `Target`.

**Grant reservations.** `effects/EffectSystem.h` declares
`EffectApplicationAdmission`, which `ApplyEffect` asks before it spawns a lasting
effect and tells once it has; `abilities/AbilityEffectGrants.h` declares
`AbilityGrantReservations`, `AbilityGrantRoom` and
`InstallAbilityGrantAdmission`, which `RegisterAbilityKit` installs. A granting
effect whose grants would not fit is refused at application, and
`ability.grant` leaves the room a reservation holds.

**Transient grants.** `AbilityGrantKind` gains `Transient`, and
`AbilityRequest` gains `Entry`, with the request kind `ActivateEntry`: a grant
that lives as long as the one activation it was made for. The grant codec sends
the kind as it always has.

**Named definition registry.** `core/identity/NamedDefinitionRegistry.h`
declares the registry of one World's definitions named by asset path, which
`AbilityRegistry` now is; its members and their behaviour are unchanged, and
`abilities/AbilityRegistry.cpp` is gone.

**Runtime persistent ids.** `world/identity/PersistentIdMint.h` declares
`PersistentIdMint`, `MintRuntimePersistentId` and `EnsurePersistentId`. The
snapshot writer sends a persistent id as authored only outside the runtime
namespace, and the package importer refuses a package entity holding a
runtime-namespace id. No wire layout changes.

**Persistable references.** `world/identity/PersistableRef.h` declares
`PersistableRef`, `MakePersistableRef`, `ResolvePersistableRef`,
`RefreshPersistableRef` and its scene codec. `SceneSerializationContext` gains
`PackageMembers` (`PackageMember`), `PackageEntity` gains `MemberId`
(`EntityBuildPackage::SetMemberId`), and `World` gains
`AssignEmptyEntitySignature`.

**Authority-materialized components.** `SENCHA_AUTHORITY_MATERIALIZED` is a new
component annotation: `ComponentDefinition` and `TypeSchema` may state
`AuthorityMaterialized` (`ComponentIsAuthorityMaterialized`),
`WorldComponentSchema::Entry` and `ReplicatedComponent` gain the flag, and
`zone/ZonePackageImporter.h` declares `IsAuthorityMaterialized`. The flag is not
part of the replication table hash.

**Per-entity relevance.** `NetRelevanceAnchor` is a new engine component in
`NetComponents` (`kNetRelevanceAnchorDepth`), and the change store's
`EntityState` gains `Anchored`, `AnchorPastBound` and `RelevantPeer`.
`ReplicationPeerState` gains `NoteSeeded`, and `NoteDeparted` voids what
pending snapshots said about the entity. The anchor does not travel, so the
replication table hash does not move.

**Baseline tag stacks.** `GameplayTagContainer` gains `Baseline`, which adds 64
bytes, and `GrantBaseline`, `RevokeBaseline`, `Erase`, `SetContribution`,
`BaselineCount` and `ContributedCount`; `Grant` and `Revoke` are contributions,
and a revoke never takes the baseline. The tag serializer writes the baseline
alone and `ReadGameplayTags` gains a `dropped` list. `GameplayTagRegistry` gains
`SetProjected` and `ProjectedBy`. `ModeTagProjectionSystem` is a new movement
system, and `movement/MovementTags.h` declares `kModeTagProjection` and
`kSupportTagProjection`. The container's local size moves the replication table
hash; its wire image is unchanged, and the protocol stays 9.

**Tag overflow.** `gameplay_tags/GameplayTagOverflow.h` declares
`GameplayTagOverflow`, `NoteGameplayTagOverflow` and
`ReportGameplayTagOverflow`; `GameplayTagContainer` gains `CanHold`. An
effect's granted tag or an ability's owned tag that a full container refuses
is counted, and `AbilitySystem` reports the count.

**Tag verbs.** `abilities/GameplayTagVerbs.h` declares the `tags.grant` and
`tags.revoke` verbs (`DeclareGameplayTagVerbs`, `GameplayTagOperations`),
declared with the engine vocabulary after the ability verbs, which moves every
later engine verb's place in the catalog. `EngineVocabularyBindings` gains
`Tags`.

## v49

**Serializers save from the World.** `IComponentSerializer::Save` takes
`const World&` in place of `const Registry&`, so a running World's entities can
be written; editor and cook callers pass `Registry::Components`.

**Bodies in saves.** `SceneSpawnService::RequestSpawn` takes a
`SceneSpawnOverlay` (`runtime/spawn/SceneSpawnOverlay.h`): a patch composed over
the scene's root before import and the persistent id the root gets once
published, with `CaptureSpawnOverlay` and `ApplySpawnOverlay`.
`RestoredBodies` (`participant_spawn/RestoredBodies.h`) holds the local
participant's next body, which `ParticipantBodySpawns` takes.
`RegisterEngineSaveSections` adds `sencha.bodies` and `sencha.persistent_ids`.
`SavedGameSectionDefinition::Capture` takes `World&`. `PatchFrom`
(`core/composition/CompositionPatch.h`) is the composition operator's inverse,
and Kyusu's `DiffSceneComponents` uses it. `EntityBuildPackage` gains
`FindComponent`, `SetSerializedComponent` and `RemoveComponent`. The ability
grant serializer saves grants `ability.grant` made.

## v50

**Held records.** New component `Held` (`world/held/Held.h`): a record entity's
holder, a `PersistableRef` where invalid is the world, and its position.
`HeldRecordIndex` (`world/held/HeldRecordIndex.h`) is a World resource kept by
`Held`'s hooks and by `PersistentIdComponent`'s; `HoldRecord`,
`SettleHeldRecords`, `DestroyHeldRecords` and `InstallHeldRecords`
(`world/held/HeldRecords.h`) are the World operations. `RuntimeWorld` installs
the index and a `PartitionFollowers` resource, and settles held records before
it dispatches partition moves. `RegisterEngineSaveSections` adds `sencha.held`
(`save/HeldRecordSaves.h`) between `sencha.bodies` and
`sencha.persistent_ids`.

**Counters.** New component `Counter` (`logic/Counter.h`) in
`LogicComponents`, with its serializer and codec. Verbs `counter.set` and
`counter.add`, query `counter.value`, event `counter.changed`
(`logic/CounterVocabulary.h`), bound by
`EngineVocabularyBindings::BindCounters`, whose `Entities` member is now a
mutable `World&`. `TypedComponentSerializer<T>`
(`world/serialization/TypedComponentSerializer.h`) holds what every
hand-written serializer did alike (identity, defaults, storage, `Load`,
`Remove`); the engine's seven and the counter's derive from it.

**Hooked components on the wire.** `WorldComponentSchema::SetComponentBytes`
overwrites a component with lifecycle hooks as `ReplaceComponent` does, firing
its hooks; `ReplicationLayout::AddCodec` accepts a hooked component, while
`Add` (bytes on the wire) still refuses one. The replicated table gains `Held`
and `Counter`, which changes its hash; no wire layout of an existing component
changed, so the protocol stays at 9.

## v51

**Inventory.** New components `ItemEntry`, `ItemContainer` and `ItemPickup`
(`inventory/InventoryComponents.h`) in `InventoryComponents`, registered after
`LogicComponents`, with their serializers and `ItemEntry`'s codec. An entry's
container and position are its `Held`. `ItemRegistry` (`inventory/ItemDefinition.h`)
and the `item.definition` data type; `Inventory` operations and reads
(`inventory/Inventory.h`); `InventorySystem`; the `inventory.item` cost
provider; verbs `inventory.take`, `inventory.give`, `inventory.transfer`,
`inventory.drop`, `inventory.use` and query `inventory.count`, bound by
`EngineVocabularyBindings::BindInventory`. `InstallInventoryVocabulary` runs in
the engine host, Kyusu documents and the ability preview.

**Held records.** `NoteHeldRecordChanged`, `ParkHeldRecords` and
`DestroyAwaitingHeldRecords` join `world/held/HeldRecords.h`;
`HeldRecordIndex` gains `Await`, `Holders`, `AwaitingRecords`, `Depth` and
`Height`. `HoldRecord` to another holder, and a noted change, give a record
carrying an authored id a runtime one. `DestroyHeldRecords` leaves records
with authored ids. `CaptureHeldRecords` also keeps runtime records of authored
holders and records waiting for a holder. `HasAuthoredPersistentId`
(`world/identity/PersistentIdMint.h`).

**Composition.** `ComponentSerializer<T>::CompositionSchema` declares the
fields whose `SceneFieldCodec` names a `CompositionKind`; `PersistableRef`'s
names `Entity`, so `Held`'s holder is renamed by a placement.
`WriteSceneDefinitionRef` and `ReadSceneDefinitionRef`
(`world/serialization/SceneAssetRef.h`).

**Names.** `NamedDefinitionRegistry::Reserve` refuses a name whose wire key
another name holds, and `WireKeyHolder` names that other; content declaration
reports the refusal for abilities and items.

The replicated table gains `ItemEntry`, which changes its hash; no wire layout
of an existing component changed, so the protocol stays at 9.

## v52

**Equipment.** New component `EquipmentState` (`equipment/EquipmentComponents.h`)
in `EquipmentComponents`, registered after `InventoryComponents`, with its
serializer and codec (`equipment/EquipmentStateWire.h`).
`EquipmentLayoutRegistry` and the `equipment.layout` data type
(`equipment/EquipmentLayout.h`, `EquipmentLayoutData.h`); `Equipment`
operations, `ResolveEquipmentSlots`, the locks, `ReconcileEquipment` and
`RedefineEquipmentLayout` (`equipment/Equipment.h`); `EquipmentSystem` and
`InstallEquipmentMoveAdmission`; `DeclareWornGrantEntries`
(`equipment/WornGrantEntries.h`), which content declaration calls; verbs
`equipment.equip`, `equipment.unequip`, `equipment.cycle`, queries
`equipment.in_slot` and `equipment.sources`, bound by
`EngineVocabularyBindings::BindEquipment`, and the `equipment.slot` cost
provider. `InstallEquipmentVocabulary` runs in the engine host, Kyusu
documents, the vocabulary catalog and the ability preview.

**Inventory.** `ItemDefinition` gains `Occupies`, `EquipEffects`,
`EquipLockTags` and `GrantParameters`, and `ItemDeclaration` their authored
forms. `FindItemDefinition` joins `inventory/Inventory.h`.

**Abilities and effects.** `AbilityEffectGrants` gains per-instance entries
(`SetInstance`, `Of(instance, effect)`, `ForgetEnded`, `InstanceCount`) and
`Generation`; `AbilityGrantReservations::HeldFor` and `AbilityGrantRoom` take
effects counted as already ended. `AbilityGrantEntries` gains `IndexOf` and an
index by ability and wire key. `EffectRegistry` gains `Revision` and
`Generation`, `ActiveEffect` gains `Revision`, and `effects/EffectSystem.h`
gains `FindEffectsOwnedBy` and `IsEffectInstanceCurrent`.
`ParseAbilityGrantParameters` and `AbilityGrantParametersSchema`
(`abilities/AbilityDefinitionData.h`).

**Shared helpers.** `MakeOptionalDataField` (`core/metadata/DataSchema.h`),
`MakeGameplayVerb` and `MakeEntityArgument` (`authored/VerbRegistry.h`), and
`FixedSimulationLoop::TimeOfTick`, which every clocked verb now uses.

**Snapshots span datagrams.** The unreliable channel fragments a message
larger than one datagram (`kNetPacketFragmented`,
`kNetMaxUnreliableMessageBytes`, `NetChannelSet::PendingUnreliableReassemblies`);
`kNetMaxSnapshotBytes` is the largest such message and
`kNetDefaultSnapshotBytes` (four datagrams) the default budget. An ownership
move no longer owes an owner-only run still at the default it was added with.
The packet framing changed, so `kNetProtocolVersion` is 10. The replicated
table gains `EquipmentState`, and its frozen hash moves
(`test/core/ComponentIdentityFreezeTests.cpp`).

## v53

**Row lists.** `ListPool` (`core/containers/ListPool.h`, `docs/ecs/row-lists.md`):
lists a component row names by handle, referenced through the component's
lifecycle hooks.

**Grants.** `AbilityGrants` no longer holds its grants: it is a handle into the
World's `AbilityGrantLists`, 16-bit counts of all, effect-held and transient
grants, and the next id, and declares
`OnAdd` and `OnRemove`. `AbilityGrants::Find` and the member array are gone;
read with `AbilityGrantsOf` and `FindAbilityGrant`. `GrantAbility` and
`RevokeAbilityGrant` take the World and the actor, or an `AbilityGrantList`
(the by-value form, new, with `CopyAbilityGrants`, `MakeAbilityGrants` and
`SetAbilityGrants`). `kAbilityGrantCapacity` is 64. `AbilityGrantsWire` is
sixteen pages of four grants (`kAbilityGrantsPerWirePage`,
`kAbilityGrantWirePages`).

**Equipment.** `EquipmentState` no longer holds its records: it is the layout,
a count, the next key and a handle into the World's `EquipmentRecordLists`, and
declares `OnAdd` and `OnRemove`. Read with `EquipmentRecordsOf`; write with
`EditEquipmentRecords`, `AddEquipmentRecord`, `RemoveEquipmentRecord`, or by
value through `EquipmentRecordList`, `CopyEquipment`, `MakeEquipmentState` and
`SetEquipment`. `kEquipmentRecordCapacity` is `kMaxEquipmentSlots` (32).
`EquipmentRefusal::Full` is removed, which renumbers the refusals after it.
`ResolveEquipmentSlots` takes the worn records as a span. `EquipmentStateWire`
is 32 record runs and 16 runs of two sources; `EquipmentWireRecord` is gone.

**Wire.** Both images changed, so `kNetProtocolVersion` is 11 and the frozen
replication hash moves (`test/core/ComponentIdentityFreezeTests.cpp`).

A module that assigns over either component's row, or copies the row to keep
its value, must use the calls above instead (`docs/ecs/row-lists.md`, "What may
not be done with such a component").

## v54

**Restore progress.** `SavedGames::RestoreStatus()` is a `RestoreProgress`
(`Pending`, `Reading`, `Loading`, `BodiesRestored`, `Failed`) that follows the
restore's own level change to the participants' bodies; `Restores()` counts
accepted restores. `RestoreChange()` and `Failure()` are gone; `WriteFailure()`
and `RestoreFailure()` replace the shared reason. `RestoredFromBackup()`,
`Finish()` and `Advance()` are new. `SavedGames` writes the persistent id
counter itself (`kPersistentIdsSection`), and `RegisterEngineSaveSections` no
longer registers it; every registered section's `Restore` runs on every
restore, with null data when the save lacks it.

**Level change.** `LevelChangeRequest::RuntimeState`
(`LevelChangeRuntimeState::Keep` or `Discard`) and `LevelChange::RuntimeState()`;
`LevelChangeAdmissionReason`. A first load is admitted on any machine, and the
`map` and `world` commands are level change requests. `RestoredBodies::Refusal`.

**Files and formats.** `DecodeSavedGame` returns a `DecodedSavedGame` (the
save, its error, and whether a newer build wrote it); `ReadHashedChunkFile`
returns a `HashedChunkFileRead`. `SaveSlotFiles::Write` no longer rotates;
`WriteBackup` is new. `ApplySpawnOverlay` takes the list of what a retuned
scene set aside. The save file format is unchanged (format 1, chunk versions 1).

## v55

**Tag writes.** `GameplayTagContainer::Grant`, `GrantBaseline` and
`SetContribution` return a `GameplayTagWrite` (`Unchanged`, `Added`,
`Restacked`, `Removed`, `Full`) in place of a bool, and never assert; a full
container answers `Full` and changes nothing. `CanHoldAll` replaces `CanHold`. A baseline
stack added at saturation no longer displaces a contributed one.
`gameplay_tags/GameplayTagOverflow.h` gains `AdmitGameplayTags`,
`kGameplayTagOverflowQuietReports` and `GameplayTagOverflow::QuietReports`;
`gameplay_tags/BaselineGameplayTags.h` declares `GrantBaselineTag` and
`RevokeBaselineTag`. The tag verbs moved from `abilities/GameplayTagVerbs.h`
to `gameplay_tags/GameplayTagVerbs.h`. `ReadGameplayTags` reports dropped tags
as `DroppedGameplayTag` (name and `GameplayTagDrop`), and `ReadAttributes`
takes an optional list of dropped attributes. `ApplyEffect` refuses a lasting
effect whose granted tags would not fit, and `AbilityRefusal::TagsFull` is
appended.

**Grants.** `AbilityGrant::Source` is a `PersistableRef`, and `GrantAbility`
takes the source as one. `AbilityGrantEntries::Intern` takes an optional
`AbilityGrantEntryRefusal*`; `kAbilityGrantEntryRefusal` is replaced by
`AbilityGrantEntryRefusalText`, and `DeclareEffectGrants` returns a message
per refused grant instead of its key.

**References.** `MakePersistableRef` takes a mutable World and mints the
target a persistent id on the authority; `PersistableRefOf` is the const,
never-minting form.

The grants serializer writes `"kind": "request"` and `"source"` on a requested
grant; both are optional, so older scenes and saves load as before. The wire
and the save format version are unchanged.

## v56

**Inventory.** `Inventory` takes the tick it runs in (`Inventory(world, now)`),
as `Equipment` does; a counted pickup's take effects are applied in that tick,
scaled by its count. `InventoryOperations` and `EquipmentOperations` take the
simulation clock and a `Logger`, and `EngineVocabularyBindings::BindInventory`
and `BindEquipment` take the logger. `InventoryRefusal` and `EquipmentRefusal`
gain an `EnumSchema`. `inventory/Inventory.h` declares `ItemStackHolds` and
`SetItemCount`.

**Equipment.** `Equipment::UnequipRecord` ends a record by its key.
`EquipmentComponents.h` replaces `AddEquipmentRecord` with `WearRecord` and
`WearEquipmentRecord`, and declares `FindEquipmentRecordHolding` and
`kNoEquipmentRecord`; `Equipment.h` declares `ItemTakesSlotFirst`.

**Held records.** `HeldRecordIndex` keys records (`HeldRecordKey`, `Key`,
`Unkey`, `FindKeyed`), answers `IsWithin`, `PositionOf` and `Renumber`, and
loses `ForgetHolder`; a holder holding nothing has revision 0. `Counter` gains
lifecycle hooks and `CounterKey`. `world/held/HeldRecords.h` declares
`PlaceHeldRecord` and `NameHeldHolder`.

**Tags.** `GameplayTagContainer::CanHoldAll` answers no for a tag already at
0xFFFF stacks, so `AdmitGameplayTags` refuses it.

`NamedDefinitionRegistry` gains `ForEachName` and `ForEachDefined`. The wire,
the replicated layout and the save format version are unchanged; a scene or
save naming an entry count its stack cannot hold, or none, now fails to load.

## v57

`SavedGames::Remembers` answers whether this session wrote or restored a slot,
where `Holds` also answers yes for a file an earlier run left on disk.
`inventory/Inventory.h` declares `ItemStackClamp`, which `ItemStackHolds` is
defined by; a scene or save entry naming a count its stack cannot hold now
loads with the count clamped into 1 to `stack.max` and a warning, instead of
failing to load. The wire, the replicated layout and the save format version
are unchanged.

## v58

`IWriteArchive` and `IReadArchive` gain `Field(std::string_view, std::int32_t)`,
so a signed integer member has a scene form: JSON writes and reads the number
itself (a priority of -1 is written -1, not 4294967295), and the binary archive
writes the same four bytes it wrote before. `ReadArchiveValue` refuses a number
that is not whole or does not fit the member's type, where it used to truncate,
and an integer wider than 32 bits has no archive form. Cooked data, the wire,
the replicated layout and the save format version are unchanged.

## v59

`IComponentSerializer` gains the virtual `Persistence()`, returning the new
`ComponentPersistence` (`core/metadata/ComponentPersistence.h`: `Authored`,
`Saved`, `Identity`), declared before the destructor so every later slot
moves. `SENCHA_SAVED` is a new component annotation: `ComponentDefinition` may
state `Saved`, which `ComponentPersistenceOf<T>` projects and both
`ComponentSerializer<T>` and `TypedComponentSerializer<T>` return; a component
may instead specialize `ComponentPersistenceOf` by hand, as
`PersistentIdComponent` and `SceneInstance` do for `Identity`. The generator's
format version is unchanged, since the member is optional. A save's body patch
now holds only `Saved` components, a held record leaves out `Identity` ones,
and a spawn strips `Identity` ones from a prefab, each read from the
declaration. Cooked data, the wire, the replicated layout and the save format
version are unchanged.

## v60

`world/serialization/EntityPatch.h` is new: `WriteEntityRecord`,
`AuthoredComponentsOf`, `CaptureEntityPatch` and `ApplyEntityPatch`, with
`ComponentPersistenceSet`, `AuthoredComponent`, `EntityScope` and
`EntityPatchOutcome`, write and diff an entity's components as one record.
`ComponentSerializerRegistry` gains `EntitySchema()` and the member that holds
it. `IComponentSerializer` gains the virtual `SaveDefault(IWriteArchive&)`,
declared before the destructor so every later slot moves; `ComponentSerializer<T>`
writes the default-constructed component through it. `SceneSerializationContext`
gains `Purpose` (`SceneRecordPurpose`). `PackageEntity` gains `Unpatched` and
the `Find`, `SetSerialized` and `Remove` members, and `EntityBuildPackage` gains
`FindEntity`. A body's saved patch and a held record's components are written
in component key order, a `Saved` component the body gained is written as its
difference from its default, and a bytes-authored component the body lost is
written as a removal. The save format version, cooked data, the wire and the
replicated layout are unchanged.

## v61

`SavedGameSectionDefinition::Capture` takes `const World&` (was `World&`): a
write settles held records and brings the zone store up to date before any
section captures, and capture reads only, so a section can no longer mint ids
or change the world. `CaptureHeldRecords` takes `const World&` too and no longer
gives a record an id or names its holder; a record without an id after the
settle is logged and left out. A body nothing references is saved without an
id. `participant/ParticipantLifecycle.h` gains `LivingBodyOf`. A write on a
settled level whose local participant has no body fails with "the local
participant has no body". The save format version, cooked data, the wire and
the replicated layout are unchanged.

## v62

Zone state is keyed by level. `world/LevelReference.h` replaces
`app/LevelReference.h`. `zone/ZoneId.h` names the two reserved zone ids,
`kSceneLevelZone` and `kWorldSceneZone`, which the manifest reader and the
world cook refuse. `zone/ZoneStateScope.h` is new: `ZoneStateLevelId` and
`ZoneStateScope`, which `ZoneStateStore::Scope` hands out and every store call,
`CaptureZoneState`, `ParkHeldRecords` and the importer's `stateScope` take in
place of a `ZoneId`. `RuntimeZoneRecord` gains `StateScope`; `ZoneLoadRecipe`
gains `StateScope`; `AsyncZoneLoader::BeginLoad` and `BeginLoadScene` and the
`ImportZonePackage` family take a trailing `ZoneStateScope`.

Level entities are saved by the entity patch. `ZoneComponentMemory`,
`ZoneComponentMemories`, `RestoreZoneState`, `RememberedComponentState` and the
store's component-state methods are gone. `AuthoredEntityState` gains
`Baseline`; `ZoneStateStore::RecordAuthoredSet` takes the authored set by value
and the store gains `RecordPatch`, `ForgetPatchMember`, `PatchOf` and
`BaselineOf`. `ZoneStateSerialization` is a new World resource, installed by the
new `SavedGames::KeepLevelState()`. `EntityPatchOutcome` gains
`MisfitMembers`, and `AuthoredComponent` gains `Diffed`: a capture leaves a
baseline entry marked false out of the patch, which is how a level entity's
component cooked as bytes is not diffed. The responses serializer writes
a binding's `enabled` and `consumed` state in its save form and reads
`consumed` back.

Save format 2. `zone/ZoneStateLists.h` is new: `EncodedZoneLists`,
`ZoneStateList`, the known list names, `kZoneListVersion` and their codecs.
`DurableZoneState` holds a zone's encoded lists and its encoded held records
(`DurableComponentState` is gone), `DurableLevelState` is new, and the store's
`ExportDurable` and `Install` take every level; the store gains `ForgetLevel`,
`CarriedLists` and `LevelOf`. `SavedGame` holds `Levels`, an optional
`Thumbnail` and `Carried` chunks; `SavedGameSummary` gains `Game`;
`DecodeSavedGameSummary` reads a file's prefix. `kSavedGameFormatVersion` is 2
and the oldest version read is 2. `HashedChunkFileWriter` gains `HashChunk`.
`HeldRecordIndex::Await` takes the holder's zone state scope; the index gains
`SetAside`, `Resume`, `AwaitingScopeOf` and `SetAsideRecords`.
`CaptureLevelHeldRecords`, `RestoreLevelHeldRecords` and `ScopedHeldRecords`
are new. `SavedGames::RequestWrite` takes an optional arrival, which
`RestoredBody::Arrival` carries back, and `SavedGames` gains `WritingArrival`;
`LoadedLevel` gains `WorldSceneStateScope`.

`LevelChangeRequest` is a class built only through `Travel(level, memory,
bodies)`, `NewGame(level)` and `Restore(level, remembered)`, with `At(arrival)`
and `Focused(zone)`; `LevelMemory`, `LevelChangeBodies` (one value, `Fresh`),
`LevelChangeKind` and the `LevelArrival` World resource are new.
`LevelChangeRuntimeState` and `LevelChange::RuntimeState()` are gone;
`LevelChange::Kind()` replaces it. `DestroyAwaitingHeldRecords` is replaced by
`SetAsideHeldRecords`, `ResumeHeldRecords` and `DestroySetAsideHeldRecords`.
`ZoneStateStore` gains `Level`.

`IComponentSerializer` gains the virtual `SavedFormEquals(const World&, EntityId,
const JsonValue&)`, declared before the destructor, so every later slot moves;
`CaptureEntityPatch` asks it before writing a baseline component, and the
responses serializer answers it. One bump covers the whole series: ABI 62.

## v63

A verb answers a reason. `VerbAnswer` (`authored/VerbInvocation.h`) is a
`VerbAdmission` and a 16-bit `Detail`, and the dispatcher's erased call returns
it: `VerbDispatcher::Bind` takes an implementation returning either
`VerbAdmission` or `VerbAnswer`. `VerbAnswerOf`, `VerbArgumentAnswer` and
`AnswerOf(VerbInvocationResult)` are new. `VerbInvocation` gains `Result`, an
`AuthoredValue*`; `VerbInvocationResult` and `VerbTraceRecord` gain `Detail`.
`VerbDispatcher::Invoke` takes a trailing `AuthoredValue* result`, and the
dispatcher gains `SetLog`. `VerbDefinition` gains `Refusals` (a vector of the
new `VerbRefusalReason`) and `Result` (an optional `DataFieldSchema`), both
compared by `VerbCatalogTraits::ContractsMatch`; `VerbRefusalsOf`,
`VerbRefusalName` and `DescribeVerbAnswer` are new. `SequenceOutcome` gains
`FirstFailureDetail` and `FirstFailedCommand`. `AbilityTraceRecord::Admission`
and `AnimDecisionRecord::Admission` become `Answer`, a `VerbAnswer`.
`InventoryOperations` and `EquipmentOperations` take no `Logger` and answer
`VerbAnswer`, as do `InvokeSaveWrite` and `InvokeSaveRestore`;
`EngineVocabularyBindings::BindInventory` and `BindEquipment` take no logger.
`SaveAdmission` and `LevelChangeAdmission` gain an `EnumSchema`, and
`core/metadata/EnumSchema.h` gains `FindEnumValue`. `ProjectileLaunchAdmission`
(`projectile/ProjectileVerbs.h`) is new. `ResponsesSystem` gains
`SetLogRefusals`, `LogsRefusals` and `kLoggedRefusals`.

## v64

A sequence names a verb's result and a later command reads it.
`SequenceValueSource` gains `Result`; `SequenceCommandDesc` gains `As`;
`CompiledSequenceValue` and `CompiledSequenceCommand` gain `Result`, a slot
index, with `kNoSequenceResult` for none; `CompiledVerbSequence` gains
`Results`, its slot count. `VerbSequenceRunner` keeps a result slot per name
for the run under way. `inventory.give` and `inventory.take` declare an `entry`
result, which moves their contract revision.

## v65

`ParkHeldRecords` (`world/held/HeldRecords.h`) takes the holders to look at, a
span of entities, instead of a storage partition, so `LoadedLevel::Unload`
parks what a world scene's entities hold before it destroys them.

`LevelChangeBodies` gains `Kept` and `LevelChangeAdmission` gains `BodyInZone`.
`LevelArrival` moves from `app/LevelChange.h` to the new
`participant_spawn/LevelArrival.h` and gains `Kept`, a list of the new
`KeptArrival`. `ActorScaleAt` answers zero while a lease of scale zero is in
force, whatever the limits.

`LevelLandmark` (`world/LevelLandmark.h`, `sencha.level_landmark`) is a new
component in `WorldComponents`, with `LevelLandmarkPlace` and
`FindLevelLandmark`. `LevelArrival` gains `Spawning`. A save written with an
arrival holds no `root` for its body, and its summary's focus is the zone the
landmark stands in; the save format does not change.

The `level.change` verb (`app/LevelChangeVocabulary.h`: `kLevelChangeVerb`,
`DeclareLevelChangeVerbs`, `InvokeLevelChange`) joins the engine's catalog,
answering `LevelChangeAdmission` as its reason, and
`EngineVocabularyBindings` gains `BindLevelChanges`.

## v66

`KeptWithZone` (`zone/KeptWithZone.h`, `sencha.kept_with_zone`) is a new tag
component in `WorldComponents`, with `KeepWithZone`, `IsKeptWithZone` and
`ForgettingOfKept`. `ZoneStateStore` gains `GainedEntityState`,
`RecordGained`, `ForgetGained` and `GainedOf`, and loses `CarriedLists`; its
private zone record gains its gained members. `zone/ZoneStateLists.h` gains
`kWholeGainedForm`, `EncodeWholeGainedMember`, `DecodeWholeGainedMember` and
`WholeGainedMemberId`. `world/serialization/EntityPatch.h` gains
`ReadEntityRecord`. The save format does not change: the `gained` list format 2
reserved now holds `whole` members.

`ZonePlacement` (`zone/ZonePlacement.h`) is a new World resource, which
`LoadedLevel` installs and answers from the new `LoadedLevel::ZoneAt`;
`LoadedLevel`'s destructor is no longer defaulted. `InnermostZoneAt` takes an
optional filter on the zones it considers. `inventory.drop` gains `keep`,
which moves its contract revision.

## v67

`SavedGames` gains `SetSummary`, `RequestList`, `RequestThumbnail`,
`RequestDelete` and `RequestCopy`, and its private in-flight write record
gains the copy's source and a work function; it keeps the slot of the restore
under way and the slots deleted while a listing is outstanding; `Holds` reads
file prefixes.
`SavedGameSummaryDefinition` is new. `save/SaveSlotListing.h` is new:
`SaveSlotSummary`, `SaveSlotListing`, `ListSaveSlots`, `ReadSaveSlotSummary`
and `ReadSaveSlotThumbnail`. `save/SavedGame.h` gains `SavedGameThumbnail`,
`EncodeSavedGameThumbnail`, `DecodeSavedGameThumbnail` and
`SavedGamePrefixWanted`, and `DecodedSavedGameSummary` carries the thumbnail
chunk in place of `HasThumbnail`. `SaveSlotFiles` gains `ReadPrefix`,
`ReadBackupPrefix`, `Remove`, `RemoveBackup` and `Slots`, and
`core/io/FileBytes.h` gains `ReadFilePrefix`. The `save.delete` and
`save.copy` verbs (`kSaveDeleteVerb`, `kSaveCopyVerb`, `InvokeSaveDelete`,
`InvokeSaveCopy`) join the engine's catalog, answering `SaveAdmission` as
their reason, and `BindSavedGames` binds them. The save format does not change:
the `game` member and the `THMB` chunk format 2 reserved are now written.

## v68

`RigidBody` gains `Asleep` and a scene form (`SENCHA_SCHEMA("RigidBody")`,
chunk `RGBD`) and is `Saved`; `BodyMotion` gains an `EnumSchema`. `BodyDesc`
gains `StartAsleep`. The binding pulls a parented body's pose relative to its
parent and leaves a sleeping body's row alone (`docs/physics/rigid-bodies.md`).
The save format does not change: a body's velocities and sleep are members of
a level entity's patch.

## v69

`IComponentSerializer` gains `HoldsPlacement` (a new vtable slot before the
destructor), answered for a generated serializer by the new
`ComponentHoldsPlacement` trait (`core/metadata/ComponentHoldsPlacement.h`),
which `RigidBody` (dynamic only) and `CharacterController` specialize.
`ZoneStateLifetime` gains `Placement` (`ZoneStatePlacement`), so its layout
moves. `RuntimeZoneRecord` gains `CapturedAtDetach`; `LoadedLevel::Unload`
takes an `UnloadedState`; `world/serialization/EntityPatch.h` gains
`SavedDefaultRecord`. The save format does not change: a level entity's kept
transform and an owed component's difference are members of its patch.

## v70

`SensorOverlaps` gains awaited and entity seeds (`Await`, `Awaited`,
`ForgetAwaitedIf`, `RefusedSeedCount`, `Seed`, `Seeds`, `ForgetSeedsIf`) and
`ForgetOccurrencesIf`, so its layout moves; `SensorSeed` is new.
`zone/ZoneStateLists.h` gains the `occupied` list (`kOccupiedZoneList`,
`EncodeOccupiedList`, `DecodeOccupiedList`) and `ZoneStateStore` gains
`RecordOccupied` and `OccupiedOf`. The save format does not change: `occupied`
is a new named list, which an earlier build carries unread.

## v71

`IComponentSerializer` loses `SavedFormEquals` and gains
`SavedFormFromRowAlone` in its place, so the vtable keeps its size but the
slot changes meaning; `SceneFieldCodec` specializations gain
`WrittenFromValue`. `CaptureEntityPatch` takes an `unchanged` list.
`World` gains `ArchetypeOf`. `zone/ZoneCaptureImage.h` is new;
`AuthoredEntityState` gains `Image` and `ZoneStateStore` gains `ResidentOf`,
`GainedMemberOf`, `GainedImageOf` and `RecordGainedImage`, so its layout moves.
The save format does not change: the filter decides only what a capture
writes again (`docs/gameplay/saves.md`, "Capture at scale").

## v72

`ZoneStateStore` gains `RecordHeld` and `TakeHeld` and two encoded lists per
zone record, so its layout moves; `Install` takes each zone's `held` list and
`ExportDurable` gives it back. `world/held/HeldRecordForms.h` is new
(`HeldRecordClosure`, `WriteHeldRecords`, `MakeHeldRecord`).
`RestoreLevelHeldRecords` (`save/HeldRecordSaves.h`) and
`SavedGames::RestoreHeldLists` are removed: a restore's `held` lists go into
the zone store and are made when their zones import. The save format does not
change: the store holds exactly the `held` list a save already wrote.

## v73

`Field` gains `IsRuntime` and `IsUnsaved` (`Runtime()`, `Unsaved()`), and the
generator emits them for `SENCHA_RUNTIME` and `SENCHA_UNSAVED`
(`kComponentCodegenFormatVersion` 3). `IComponentSerializer` gains
`Authorable`, so its vtable grows. `SceneSerializationContext` gains
`Entities` and `Unresolved`, so its layout moves; `UnresolvedEntityReference`
and `SceneFieldCodec<EntityId>` are new. `world/identity/PendingReferences.h`
is new. `KinematicState`, `DecisionAgent` and `NavAgentRequest` gain scene
chunks and are `Saved`, `CharacterMovement` is `Saved`, `NavAgentRequest::Target`
gains an initializer and `ComponentTraits<NavAgentRequest>` an `OnAdd`; no
layout of these moves. The save format and the net protocol do not change:
the new members are patch members against default records, and run-time
fields travel exactly as they did (`docs/gameplay/saves.md`, "Run-time
fields").

## v74

`ActiveEffect` gains `Kept`, so its layout moves. `ApplyEffect` takes an
`EffectKeeping` after its source; `EffectKeeping`, `KeptEffect`,
`RestoreEffect` and both `RemoveEffectsOn` overloads are new.
`effects/AppliedEffects.h` is new (`AppliedEffects`, `SettleAppliedEffects`,
`OverfullAppliedEffects`, `RestoreAppliedEffects`,
`MakeAppliedEffectsSerializer`), and `AbilityKitComponents` gains
`AppliedEffects`. `EffectOperations` gains `Remove`, and `effect.remove`,
`EffectRemoveRefusal` and `InvokeEffectRemove` are new. The save format does
not change: kept effects are a patch member of their target
(`docs/gameplay/saves.md`, "Lasting effects"), and `ActiveEffect` is not on
the wire.

## v75

`ProjectileFlight` and `ProjectileMotion` gain scene chunks and are `Saved`,
with their run-time state as run-time fields, and `Projectile` gains `Kept`, so
its layout moves; `ProjectileSystem` gains `KeepInZoneAt` and `Adopt`.
`SceneFieldCodec<std::array<EntityId, N>>` and `SceneEntityReference` are new.
`ZoneStateSerialization` gains `SourcePackage`, so its layout moves;
`zone/GainedSpawnRequests.h`, `runtime/spawn/GainedMemberSpawns.h`,
`SpawnSourcePackage`, `SceneSpawnService::RequestSpawn` by asset id,
`DropRecordsAwaiting`, `KeepsLevelState`, `kSourceGainedForm` and
`IsMadeGainedForm` are new; the gained member codec is renamed
`EncodeGainedMember`, `DecodeGainedMember` and `GainedMemberId`, since both
forms share it. `Engine` holds a `GainedMemberSpawns`, so its layout moves. The
save format does not change: `from_source` is a form tag on `gained` members,
which a build that does not make it carries (`docs/gameplay/saves.md`, "What a
zone gained"). The net protocol does not change: `ProjectileMotion` is not on
the wire and `ProjectileFlight` travels through its codec as before.

## v76

`LevelChangeRequest` gains `Carrying`, `Carried` and `CarryLandmark`, and
`LevelChange` a `LevelCarry`, so both layouts move; `LevelChangeAdmission`
gains `NoLandmark` and `NotCarriable`. `app/LevelCarry.h` is new (`LevelCarry`,
`CarryRefusal`, `RefuseCarrying`). `RuntimeWorld` gains `HoldingPartition`, so
its layout moves. `ZoneStateStore` gains `RecordDeparted` and
`IsRecordedDeparted`, and keeps departed ids through `ForgetLevel`;
`kDepartedZoneList` is new, and the id list codec is renamed `EncodeIdList`
and `DecodeIdList`, since `destroyed` and `departed` share it.
`KeepArrivedWithZone`, `ForgetDecisionPlace` and `LoadedLevel::ScopeOfEntity`
are new. `level.change` takes `landmark` and `carry_within`, and
`InvokeLevelChange` takes `LevelChangeOperations`;
`DeclareLevelChangeVerbs` takes an event scope, and `level.arrived`
(`LevelArrived`) is new. The save format does not change: `departed` is a new
named list, which a build that does not read it carries
(`docs/gameplay/saves.md`, "The file"). The net protocol does not change.

## v77

The engine no longer installs inventory and equipment: a game installs each as a
kit, as it does movement. `RegisterInventorySystems` moves from
`inventory/InventorySystem.h` to `inventory/InventoryKit.h`, and
`RegisterEquipmentSystems` from `equipment/EquipmentSystem.h` to
`equipment/EquipmentKit.h`; `InstallEquipmentVocabulary` installs inventory's
vocabulary and `RegisterEquipmentSystems` inventory's systems. `Engine::Run`
binds each kit's verbs and queries after `OnRegisterSystems` only when its
system is registered, and refuses to start a half-installed kit.
`InstallItemMoveAdmission` is new; `InstallEquipmentMoveAdmission` returns
whether it installed, and `HoldsEquipmentMoveAdmission` is new.
`InstallEveryKitVocabulary` and `UninstalledKitContent` are new. The save
format, the scene format and the net protocol do not change: the component
schema, and so the replicated table, is the same in every build.

## v78

The component generator writes format 4 (`kComponentCodegenFormatVersion`), so
every companion is regenerated. `AuthoredVerbEntry::Invoke` returns
`VerbAnswer`; generated adapters answer `InvalidArguments` and
`UnresolvedReference` naming the slot and refuse a `SENCHA_TARGET` that is not
alive, through the new `AuthoredTargetAlive`, which needs the provider's
`AuthoredWorld()`. `authored/VerbResult.h` is new (`VerbRefusal`, `VerbResult`,
`VerbNoReason`), with `AuthoredVerbReturn`, `AnswerAuthoredVerb` and
`AuthoredHeldArgument` beside the generated shapes. `AuthoredValueTraits` gains
`IsAuthoredArgumentType`, `IsAuthoredResultType`, `AuthoredBorrowable`,
`AuthoredBoundFits`, `AuthoredDataRef` and the `std::string_view`,
`AuthoredDataRef` and `std::vector<T>` traits; `AssetRef` can be borrowed.
`AuthoredArguments::Set` takes a const reference or an rvalue. New annotations:
`SENCHA_LEASE`, `SENCHA_LEASE_RELEASE`, `SENCHA_LEASE_HOLDS`,
`SENCHA_COSMETIC`, `SENCHA_PREDICTION`, `SENCHA_COMPLETES`, `SENCHA_RESULT`,
`SENCHA_MIN`, `SENCHA_MAX`, `SENCHA_UNITS` and `SENCHA_RECORD`;
`SENCHA_TARGET_PICK` is renamed `SENCHA_ANNOTATION_PICK`. The save format and
the net protocol do not change.

## v79

`inventory/Inventory.h` gains the one walk over what a container holds:
`ItemFilter`, `ItemEntryVisitor`, `VisitItemEntries`, `ForEachItemEntry`,
`ItemEntryPick`, `FindItemEntry` and `CountItemUnits`. `InventoryOperations`
declares the query `inventory.entry` with `SENCHA_QUERY` and answers
`AuthoredWorld()`, so `inventory/InventoryVocabulary.h` includes its companion.
`authored/AuthoredApi.h` gains `DeclareAuthoredApi`, and
`AuthoredVocabularyScope` loses its private `DeclareVerb`.
`EngineVocabularyBindings` holds the generated bindings it made. The save
format, the scene format and the net protocol do not change.

## v80

`EquipmentRefusal` gains `Unmet`, after `Undeclared`, and
`EquipRequirementMet` is new. `ItemDefinition` gains `EquipRequire` and
`HasEquipRequire`, and `ItemDeclaration` gains `EquipRequire`, so
`inventory/ItemDefinition.h` includes `gameplay_tags/GameplayTagQuery.h` and
`inventory/ItemDefinitionData.h` includes
`gameplay_tags/GameplayTagQueryNames.h`. `item.definition` gains the optional
`equip.require.tags`; its data version stays 1. The save format, the scene
format and the net protocol do not change.

## v81

`ItemDefinition` gains `Properties`, a list of the new `ItemProperty { Name,
Value }`, so `inventory/ItemDefinition.h` includes `authored/AuthoredValue.h`.
`ItemDeclaration` gains `Properties` (`ItemDeclaration::Property`) and
`EquipEffect::ScaleBy`. `inventory/Inventory.h` gains `ItemPropertyOf`,
`ItemNumberOf` and `ItemPropertyTotal`, and `ItemFilter`'s members are
value-initialised. `InventoryOperations` declares the queries
`inventory.property` and `inventory.total` with `SENCHA_QUERY`.
`item.definition` gains the optional `properties` and
`equip.effects[].scale_by`; its data version stays 1. Content declaration
refuses an item that equips in a World with no `EquipmentLayoutRegistry`. The
save format, the scene format and the net protocol do not change.

## v82

A named id is a field kind. `core/metadata/NamedIdField.h` declares
`NamedIdField<Id>` and `NamedIdKind`, and `GameplayTagId`, `ItemId`,
`AbilityId` and `EquipmentLayoutId` specialise it beside their declarations.
`world/serialization/NamedIdVocabulary.h` declares `NamedIdVocabulary`,
`SaveNamedId` and `LoadNamedId`; `world/serialization/DefinitionVocabulary.h`
builds a vocabulary over a `NamedDefinitionRegistry`. `SceneFieldCodec` gains a
specialisation for every named id, and `SceneComponentSerialization`'s
`SaveField`, `LoadField`, `SaveFields` and `LoadFields` take the World.
`WriteSceneDefinitionRef` and `ReadSceneDefinitionRef` leave `SceneAssetRef.h`.
No component's scene, save or wire form changes; the save format, the scene
format and the net protocol do not change.

## v83

`RuntimeField` gains `Names`, the vocabulary of a named-id leaf, and
`Optional`; a named leaf is no longer read-only. `net/ReplicationLayout.h`
gains `ComponentHasNamedIdField`, `ReplicatedNamedLeaf`,
`ReplicatedNamedLeaves` and `TranslateNamedLeaves`, and `Add<T>` gives a
component with a named leaf a translated wire image of its own layout; the
lifecycle-hook assertion admits such a component. No component in the engine or
Loss Function takes the new path yet, so the replication table hash and the net
protocol do not change; neither does the save or scene format.

## v84

`Counter`, `ItemContainer` and `ItemPickup` declare their fields
(`SENCHA_SCHEMA`, `SENCHA_FIELD`) and are serialized by the generated path;
`Counter` and `ItemEntry` are `SENCHA_REPLICATED` and travel as their own
layouts with their names as wire keys. `CounterSerializer.h`, `CounterWire.h`
and `ItemEntryWire.h` are deleted; `InventorySerializers.h` keeps
`MakeItemEntrySerializer` (the count clamp) and makes the container and pickup
serializers from the new `ComponentSerializerWithoutDefault<T>`, which
`ComponentSerializer<T>` (no longer `final`) admits. `World` gains
`ReplaceComponentRaw`, and an inspector edit replaces a component as
`ReplaceComponent` does, so its hooks run. Scene and save JSON are unchanged
(pinned); the replication table hash is unchanged, so the net protocol stays
11. The schema fingerprints of the four components change, so cooked scenes
holding them are recooked.

## v85

`LocomotionModeId` specialises `NamedIdField` (`NamedIdKind::RegisteredName`;
an unregistered or absent name resolves to the free mode), and the runtime
schema marks a named id with a schema of its own as the named leaf.
`CharacterMovement` gains `SENCHA_SCENE_CHUNK("CHMV")` and a label, and
`MakeCharacterMovementSerializer` now makes a `ComponentSerializer<CharacterMovement>`
that leaves out a leased mode, registered before the component. The scene key,
chunk and JSON are unchanged; the replication table hash and the net protocol
do not change. Its schema fingerprint changes, so cooked scenes holding it are
recooked.

## v86

`Projectile`'s `PassesThrough`, `HitKind`, `ImpactCue` and `Ignores`,
`ContactLine`'s `Kind`, `Ignores`, `AnchorCue` and `CutCue`, and `HitRegion`'s
`Region` are `GameplayTagId` named fields instead of `InlineString<64>`:
`Projectile` is 236 bytes smaller, `ContactLine` 240 and `HitRegion` 60.
`ResolvedProjectile` loses its four resolved tag ids and `ContactLineState` its
four, and `ContactLineSystem::Strike` takes the strike's kind. Their scene form
is unchanged (a tag's name), but a tag content does not declare now refuses the
prefab where it is read instead of every launch. Schema fingerprints change, so
cooked prefabs holding them are recooked; the save format, the replication
table hash and the net protocol do not change.

## v87

`SceneCache::Replace` and `SceneAssetLoader::CommitReload` let a resident cooked
scene take new contents in place, so the scene kind registers a reload.
`MountCookedFile` (`assets/runtime/ContentMount.h`) mounts one file a cook wrote
into a stack: registered when new, reloaded where resident. A document cook's
cache key now holds the schema fingerprints of the components its scene carries,
so cooked scenes recook once. No format, save or protocol change.

## v88

The tag, save, level-change, counter, inventory and equipment verbs and queries
are declared by annotations on their operation classes and read through their
generated companions: `GameplayTagOperations`, `SavedGameOperations` (new, over
`SavedGames`), `LevelChangeOperations` (now a class), `CounterOperations`,
`InventoryOperations` and `EquipmentOperations` take typed arguments, and their
`Invoke*` trampolines, `Bind*Query` functions and name constants go
(`AuthoredApiDefinition<T>::Name_<Method>` names a verb). A data-definition id
with a `NamedIdField` is an authored argument decoded against the provider's
World (`AuthoredWorldDecoded`, `DecodeAuthoredArgument`); `VerbRefusal` and
`VerbResult` take a `VerbAnswer`; `SENCHA_WIDGET` names a parameter's editor
widget. `LevelKind`, `LevelMemory` and `LevelChangeBodies` gain an `EnumSchema`.
`level.change` lists `kind` after `bodies`; `inventory.give` and
`inventory.transfer` declare their count's range. Save format, scene format and
net protocol are unchanged.

## v89

The ability, effect, animation, movement, navigation, actor time, claim,
response, interaction, projectile, contact line and perception verbs and
queries are declared by annotations and read through generated companions.
`AbilityOperations`, `EffectOperations`, `AnimRequestOperations`,
`MovementOperations`, `NavigationOperations`, `ActorTimeOperations`,
`ResponseOperations`, `InteractUseOperations` and `ContactLineSystem` take
typed arguments; `ClaimOperations`, `PerceptionOperations` and
`ProjectileOperations` are new providers over the claim board, the perception
frame and the projectile system. Their `Invoke*`, `Bind*Queries`, `HoldClaim`
and name constants go. An ability is an `AbilityId` decoded against the World,
refused when undeclared. `AnimRequestLifetime` gains an `EnumSchema`, and
`AnimPresentLifetime` names the two lifetimes `anim.present` takes. A tag query
(`GameplayTagQueryNames`) is an authored argument. A defaulted generated
argument is not required. `anim.request` and `anim.present` declare their ticks'
range, `claims.hold` its count's and share's, and `perception.stimulus` its
radius's. Save format, scene format and net protocol are unchanged.

## v90

The audio, attachment, attached light, camera shake and field-of-view verbs,
the physics queries, and `runtime.resume` and `application.quit` are declared by
annotations and read through generated companions. `PhysicsQueryOperations`
(over `PhysicsQueries`) answers the physics queries, `physics.trace` with a
`PhysicsTraceAnswer` record; `RuntimeResumeOperation::Resume` and
`ApplicationQuitOperation::Quit` replace their `Invoke`, and `Engine` holds
their bindings as `AuthoredApiBindings`. `MakeGameplayVerb`, `MakeCosmeticVerb`
and `MakeEntityArgument` go from `authored/VerbRegistry.h`, with
`kRuntimeResumeVerb`, `kApplicationQuitVerb` and the other name constants and
`Invoke*` trampolines. `presentation.light` declares its intensity and range at
least 0.001, its socket as optional, and `physics.overlap` its radius at least
0.001; the trace, overlap and clear-path limits are in their schemas. Save
format, scene format and net protocol are unchanged.

## v91

`VerbAdmission` gains `NotAuthority`, appended; `VerbDispatcher::SetAuthority`
names the World whose `SimulationAuthority` admits an `AuthorityOnly` verb, and
the engine sets it to its runtime World. Verb bodies no longer check authority
themselves. The replication table hash and the net protocol do not change: no
admission travels on the wire. Save and scene formats are unchanged.

## v92

A replication codec may declare lists beside its fixed head
(`ReplicatedListOf`, `ReplicatedList`, `ReplicatedComponent::Lists`), and every
translated component now goes through `ReplicationImage`
(`net/ReplicationImage.h`): `ReplicationToWire` and `ReplicationFromWire` take
the image, a codec without lists still writes its `Wire` head unchanged.
`ReplicationEncodeComponent` and `ReplicationEncodedComponentBits` take the
image and per-element run masks, `ReplicationDecodeImage` decodes onto an image,
`ReplicationFoldFields` is `ReplicationFoldVisible` (it takes the peer's
ownership rather than a mask), `ReplicationOwedFields` can return element masks,
`ReplicationChangeStore::ComponentState` gains `CountChangedAt`, the store
counts clamped elements (`Clamped`), and `ReplicationLayoutError` gains
`ListTooLarge`. No engine component declares a list yet, so the replication
table hash, the wire and the net protocol (11) are unchanged. Save and scene
formats are unchanged.

## v93

`AbilityGrants` and `EquipmentState` cross as replicated lists. `AbilityGrantsWire`
is `AbilityGrantsWireHead` (`NextId`) and a list of up to
`kAbilityGrantCapacity` `AbilityGrantWire` (its words and its source, both
owner-only); `EquipmentStateWire` is `EquipmentStateWireHead` (the layout) and
a list of up to `kEquipmentRecordCapacity` `EquipmentRecordWire` (its words for
everyone, its source for the owner). Their codecs take a `ReplicationImage`.
The page and record members, their member-pointer tables, the "names one member
per" asserts, `kAbilityGrantsPerWirePage`, `kAbilityGrantWirePages` and
`kEquipmentSourcesPerWireRun` go. The replication table hash moves, and the
list grammar now reaches the wire, so `kNetProtocolVersion` is 12. Save and
scene formats are unchanged.

## v94

`GameplayTagContainer` and `AttributeSet` cross as replicated lists, and both
stay fixed rows. The tag image is two lists of up to
`GameplayTagContainer::Capacity`: `owned` (`GameplayTagOwnedWire`: key and
count, owner-only) and `shared` (`GameplayTagSharedWire`: key, everyone); the
attribute image is one list of up to `AttributeSet::Capacity` `AttributeWire`
(key, base, current, owner-only). Each list is written in wire-key order, which
every machine computes alike, so a receiver stages its own image position for
position under the authority's. A component made of lists alone names
`ReplicationNoHead` as its `Wire`. `GameplayTagContainerWire`,
`GameplayTagWireOwned`, `GameplayTagWireShared` with its `R0..R3` and `Key()`,
`GameplayTagWireSharedRun`, `kGameplayTagSharedRunLength`,
`kGameplayTagSharedCapacity`, `AttributeSetWire`, `AttributeSetWireKeys` and
`AttributeSetWireValues` go. The replication table hash moves; the net
protocol stays 12, which this series introduced. Save and scene formats are
unchanged.

## v95

`WorldLink` (`zone/WorldConnectionComponents.h`) gains `EndpointA` and
`EndpointB`, two `PersistableRef` fields that are null by default, so its
layout and its cooked schema fingerprint change. `LinkAperture`
(`sencha.link_aperture`, chunk `LAPT`) is a new component in `ZoneComponents`.
`LinkEndpoint` in the world manifest gains an optional `Aperture` frame, and
`DockEndpoint`'s `Origin`, `Normal`, `Right`, `Up` and `HalfExtents` become one
`ApertureFrame Frame` (the manifest's JSON is unchanged).
`EditorScene::ComposeWorldTransform` is gone; the editor calls the engine's.
`WorldTopologyCook.h` and the new `WorldLinkValidation.h` are cook-only, and
`CookWorldTopology` takes the authored apertures. The new public headers are
`math/geometry/3d/ApertureFrame.h`, `zone/ApertureClaims.h`, `zone/ResolvedLinks.h`,
`zone/ResolvedLinksSystem.h` and `zone/WorldLinkValidation.h`, plus
`ComposeWorldTransform` in `world/transform/DerivedTransform.h`. A `WLNK`
chunk without the endpoint fields reads as a demand-only link and a manifest
endpoint without frame keys reads as one with no aperture; a cooked scene
carrying `WLNK` is refused by the new schema fingerprint and recooked. The
replication table and the net protocol do not change: neither component is
replicated. docs/zone/links.md.

## v96

One relocation operation (`world/relocation/Relocation.h`,
`docs/gameplay/relocation.md`): `RelocateEntity`, `RigidRelocation` (its
`TickFraction` defaults to zero), `RelocationResult`, the `FrameRelocations`
World resource with its high-water mark, and `ClearFrameRelocations`; the
`RelocationRules` World resource with `SetRelocationRule`, `RefuseRelocation`
and `RelocateValue`, and `RelocationFrame` carrying the moved group; each
feature's `Register*Relocation` beside its component registration,
`RegisterEngineRelocation` (`world/RuntimeComponentSchema.h`),
`InstallPhysicsBackendRelocation` and `RetractContactLinesOf`. The replicated
`RelocationSerial` component joins `WorldComponents` last, so the replication
table hash moves and every component after it takes the next dense index; the
net protocol is unchanged. `WorldTransformHistory` replaces `Snap` with one
lifecycle enum, `State` (`HistoryState`), gains `CrossingRotation`,
`CrossingTranslation` and `CrossedAt`, and owes `RelocationSerial` through its
`DerivedComponents`; `CarryWorldTransformHistory` is new. `LevelCarry`
relocates its arrivals and drops its per-entity offset.
`RootAndDescendants` (`world/transform/TransformHierarchy.h`) and
`RigidMapping.h` are new and hold the general rigid-mapping rules:
`IsUprightMapping` moves there from `ApertureFrame.h`, which includes it, the
aperture frame's unit-scale check is `IsRigidMapping`, `ApertureTolerance`'s
`UnitScale` and `Upright` name its tolerances, and `ResolvedLinks` derives
`BToA` with `InverseRigidMapping`. Save and scene formats are unchanged:
`RelocationSerial` is neither saved nor authored, and the history is
runtime-only.

## v98

Character traversal through world links (97 is claimed by a sibling particle
branch). `LinkCrossing` (`movement/components/LinkCrossing.h`) joins
`MovementComponents` last and `CharacterMovement`'s `DerivedComponents`; it is
neither saved nor replicated, so the replication table hash does not move.
`movement/LinkTraversal.h` (`AdvanceLinkCrossing`, `StepCrossingPhase`, the
`LinkCrossings` resource), `movement/LinkCrossedEvent.h` and
`app/LinkTraversalSystem.h` are new. `DockSide` moves from
`WorldPartitionManifest.h` to `WorldPartitionIds.h`. `ResolvedLink` gains each
side's partition and participation, and `ResolvedLinks` the waiting ends of
links awaiting one zone (`Waiting`, `FindWaiting`, `FrameOf`). `ApertureTolerance`
gains `CapsuleFit`, `ExitSeparation`, `ClearHysteresis` and `RecessMargin`, and
the kernel `CapsuleOverlapsApertureRectangle`. `CharacterMoverPool::Step` takes
an optional `CharacterSweep` out, the pool records Drive's sweeps on request,
and `PlaceCharacterCentre` is new. `WorldPartitionRuntime` gains
`RelocateFocus(FocusSourceId, ZoneId, Vec3d)` and `LeaseState`; `ZonePin` gains
a `Reason` and `ZoneDemandReason` gains `ParticipationLease`. Save and scene
formats are unchanged.

## v99

The CPU particle runtime (`docs/particles/runtime.md`, `docs/renderer/particles.md`,
`docs/gameplay/particles.md`). Scenes gain one optional component chunk, `PEMT`
(`ParticleEmitterComponent`), so existing scenes load unchanged; save and wire
formats are unchanged.

**Particles.** New: `particles/` (`ParticleEffect`, `CompileParticleEffect`,
`RegisterParticleEffectData`, the `particle.effect` data subtype; `ParticleRuntime`,
a World resource only where a window presents; `ParticleSystem` and
`RegisterParticleSystem`; `ParticleOperations`). The engine declares the cosmetic verb
`vfx.emit`, and `EngineVocabularyBindings` holds the particle operations.

**Render.** `ParticleRenderFeature` and `ParticlePass` draw the frame's particles in
`MainColor`; `DefaultRenderPipeline` holds a `ParticleRenderFrame` and a
`ParticleExtractor`. `ScratchTag` gains `ParticleInstances`, `CpuScope` gains
`ParticleSimulate` and `ParticleExtract`, `GpuScope` gains `Particles`, `RenderStats`
gains the particle counters (capture schema 13), and `RenderFrameHealth` gains
`ParticlesDropped`, which `LostWork` reads. `BuildBackToFrontOrder`
(`render/BackToFrontOrder.h`) is the one back-to-front sort; `BuildTransparentOrder`
calls it.

**Assets and math.** `DataAssetCache::GetShared` and `TryGetShared` hand out a
compiled value shared; `DirectionInCap` (`math/geometry/3d/ConeScatter.h`) is the cap
sampling `ScatterInCone` now uses.

**Anchored particles** (the same unreleased version, a second stage). The cosmetic lease
`vfx.attach` joins the engine vocabulary; `vfx.emit` refuses an endless effect.
`ParticleEmitterComponent` (`sencha.particle_emitter`, scene chunk `PEMT`) is new, in
the new `ParticleComponents` set registered after `AttachmentComponents`, so no existing
component's dense index or wire key moves; it is authored and not replicated, so the
replication table hash is unchanged. `ParticleAnchoring`, `ParticleAnchorPolicy.h`
(`ParticleSimulationSpace`, `ParticleEndPolicy`) and the runtime's instance kinds are new;
`ParticleRuntime::Update` is `Admit` then `Advance`.

**Transform history.** `PresentationSampleOf` and `PresentationSample`
(`world/transform/TransformHistory.h`) are new: the drawn pose with the
`RelocationSerial` of the side it is drawn on. `RequestTransformHistorySnap` advances
the entity's `RelocationSerial` on the simulation authority, once per capture, so every
unmapped snap is a discontinuity in the one serial; `WorldTransformHistory`'s layout is
unchanged. The serial's layout, key and place in the replication table are unchanged,
so no save, scene or wire format moves; it now changes on more events.
`ProjectileSystem::Show` drives the `Active` flag of every particle emitter in a
projectile's prefab group as it drives the meshes' visibility.

**Collision and air** (the same unreleased version, a third stage). `ParticleEffect`
gains `ParticleCollisionDefinition`, wind and turbulence fields and `Collides`;
`CompileParticleEffect` lists dependencies as `AssetRef`s, contact effects among them.
`ParticleRuntime::Update` and `Advance` take a `ParticleEnvironment`;
`RegisterParticleSystem` takes `ParticleSources`, and the engine registers the particle
system after the game's systems so it can collide with the game's physics.
`ParticleBlockPool` gains a resting column. `PresentationSettings` gains `WindSettings`
(an optional `wind` record in every layer, so existing layers and cooked `PRES` sections
load unchanged) and `PresentationSettingsSystem::Current`. `CpuScope` gains
`ParticleCollide` and `RenderStats` the particle collision counters (capture schema 13).
`GradientNoise` (`math/GradientNoise.h`) is the noise camera shake already drew, now
shared. `ParticleEmitterComponent`'s `space` tooltip and `vfx.attach`'s `space`
description change.

**Facing, culling and level of detail** (the same unreleased version, a fourth stage).
`ParticleEmitterDefinition` gains `Facing`, `Stretch` and `MaxStretch`, and
`ParticleEffect` gains `Detail` (`ParticleDetail`, `ParticleUnseenPolicy`): a
`particle.effect` gains the optional fields `facing`, `stretch`, `max_stretch`,
`when_unseen`, `far_distance` and `far_rate`, so existing effects load unchanged.
`ParticleRenderInstance` keeps its 32 bytes but repacks them (`EmissiveShape`, `Axis`,
`Appearance`, `ParticleQuadShape`; `kParticleNoTexture` is now `0xFFF`), and
`ParticleRenderFrame` gains `CameraPosition`; `ParticlePushConstants` grows to 112 bytes.
`ParticleEnvironment` gains `Viewer` (`ParticleViewer`), `ParticleSettings` gains
`PauseUnseen` and `FarDistanceScale`, `ParticleSystem` the two matching members,
`ParticleEffectInstance` gains `Activity` (`ParticleActivity`) and `EmissionScale`, and
`ParticleUpdateStats` and `RenderStats` gain `EffectsPaused` and `EffectsFar`
(`ParticleEffectsPaused`, `ParticleEffectsFar`) and `RenderStats`
`ParticleEmittersCulled` (capture schema 13). `particles/ParticleBounds.h`
(`ParticleDrawnBounds`, `ParticleTravelBound`), `math/OctahedralVector.h` and
`math/HalfFloat.h` are new; `FloatToHalf` and `HalfToFloat` moved there from
`assets/probes/ProbeVolumeFormat.h`, unchanged.

Save and wire formats are unchanged; scenes gain one optional component chunk.

**Ribbons and mesh particles** (the same unreleased version, a fifth stage).
`ParticleEmitterDefinition` gains `Render` (`ParticleRenderMode`), `Mesh` and
`Orient` (`ParticleMeshOrient`): a `particle.effect` gains the optional fields
`render`, `mesh` and `orient`, so existing effects load unchanged, and a mesh
emitter lists its mesh as a `StaticMesh` dependency. `ParticleBlockPool`'s
resting flag becomes `RestAge` (a float, `kParticleMoving` until a particle
rests) and gains `StartsStrip`, so a particle takes 41 bytes;
`ParticleEmitterState` gains `StripBroken` and `ParticleEmitterView` gains
`Head`. `ParticleAppearanceAt` reads the seconds a particle has turned for (its
age, or its rest age), and `ParticleDraw` gains `TumbleAxisU` and `TumbleAxisV`
after the existing draws, so no existing particle's values move.
`ParticleQuadShape` gains `Ribbon` and the record `kParticleRibbonEnds`, in the
same 32 bytes; `ParticlePass` binds the stream twice, one record apart, and
uploads one record more. `ParticleMeshInstance`, `ParticleMeshDraw` and
`ParticleMeshSource` are new; `ParticleRenderFrame` gains the mesh instances,
their draws and three mesh counters, and `ParticleExtractor::Extract` an
optional `ParticleMeshSource`. `ParticleMeshPass` (`ParticleMeshPushConstants`),
`ParticleMeshRenderFeature` and the shaders `particle_mesh.*.glsl` are new, and
`DefaultRenderPipeline` stages the feature as `runtime_particle_meshes` after
the sky and before `runtime_mesh`. `ScratchTag` gains `ParticleMeshInstances`,
`GpuScope` gains `ParticleMeshes`, `RenderStats` gains `ParticleMeshesVisible`,
`ParticleMeshesDrawn`, `ParticleMeshDrawCalls` and `ParticleMeshUploadBytes`
(capture schema 13), and the cvar `render.particles.max_mesh_instances`
(`kDefaultParticleMeshInstanceBudget`, 16384) is new. A placed emitter whose
anchor moved since its last step no longer pauses by default.

**Optimization and workers** (the same unreleased version, a sixth stage).
`ParticleEnvironment` gains `Jobs` and `ParticleSources` gains `Jobs`: wandering
particles move across the frame lane (`ParticleRuntime::MoveAhead`,
`kParallelWanderers`, `kParticlesPerMoveJob`, `ParticleMovedBounds`), and
`ParticleRuntime` gains the move plan's members, so its size changes.
`ParticleExtractor::Extract` takes an optional `JobSystem*` and writes planned
ranges (`kParallelRecords`, `kRecordsPerJob`); `DefaultRenderPipeline` gains
`SetJobs`, which the engine calls with its frame pool, and
`ParticleRenderFrame` gains `ClearCounts`. `ParticleUnit`, `ParticleAppearanceAt`
and the new `ParticleHalfSize`, `ParticleTurnAt` and `ParticleFrameOf` are inline
in `particles/ParticleSampling.h`, so the engine no longer exports
`ParticleUnit` or `ParticleAppearanceAt`. `BuildBackToFrontOrder` and
`BuildTransparentOrder` take a caller-retained `std::vector<std::uint64_t>` of
sort keys, and `MeshForwardPass` holds one. A colliding particle now meets
surfaces with its half size rather than as a point
(`docs/particles/runtime.md`, "Collision"), which moves where sized colliding
particles rest; no effect, scene, save or wire format changes, and the
`particle.effect` schema is unchanged.

**Review remediation** (the same unreleased version, a seventh stage).
`ParticleFieldUse`, `ParticleEmitterFieldUse` and `ParticleEffectFieldUse`
(`particles/ParticleEffect.h`) are new: the one table of which effect members
apply, read by `CompileParticleEffect`'s refusals and by the editors.
`DataFieldSchema` gains `MaxElements` (`core/metadata/DataSchema.h`), so its
layout changes; `NormalizeDataValue` refuses an array longer than it, and the
`particle.effect` schema sets it on `emitters`, `bursts` and curve keys, which
the compiler already refused past those counts, so no effect that loaded before
is refused now. `HistoryState` gains `SnappingCounted` after `Snapping`, so the
later enumerators' values move (the component is never serialized):
`PresentationSampleOf` draws one serial behind only for a snap that advanced the
serial. `ParticleMeshSource::Find` answers a `StaticMeshHandle` and the source
gains `Get`; `ParticleMeshSourceOf` builds one over a `StaticMeshCache`, and
`ParticleExtractor` caches each emitter's mesh handle beside its texture, so its
size changes. `ParticleSystem`'s five settings members become one
`ParticleSettings Settings`. `ParticleRuntime::Holds` compares every argument a
request names, so `vfx.attach` acquired again with a changed offset, policy or
seed starts afresh.

## v100

Replicated traversal through world links.
`RelocationSerial` is predicted, and `RelocationTurns`
(`world/relocation/RelocationTurns.h`), a replicated owner-only ring of each
recent relocation's turn about world up by serial, joins `WorldComponents` last
and `NetOwner`'s `DerivedComponents`; `RelocateEntity` records into it.
`LinkCrossing` gains `Refusal`, becomes replicated owner-only and predicted, and
`LinkCrossingRefusal` moves to its header. The replication table hash moves.
`LinkCrossingEvent` gains `Origin` (`LinkCrossingOrigin`), `LinkCrossingEventKind`
gains `Reconciled`, `LinkCrossings` gains `Recording` and `LinkTraversalStats`
`ReplayedEvents`; `LinkCrossingReplay` is new. `PawnCommandTick` gains `Serial`,
`ConfirmedSerial` and `TurnSinceConfirmed`, and `NetCommandRecord` `Serial`
(net protocol 13). `PawnReplayResult` gains `CommandsRunAsSampled` and
`FacingsUncorrected`; `ClientPrediction`, `PeerCommandRuntime` and
`ReplicationInterpolation` gain counters; `ReplicationInterpolation` gains
`InterceptsSerial`, `CommitSerial`, `TryAuthoritativeSerial` and `Present`.
`FrameRelocations` gains `DropAfter`. `ReplicatedComponent::WireDefault` is set
for every component, and the change store excuses owner-only runs still at it on
first sight. Save and scene formats are unchanged.

## v102

Gameplay consumers of world links. v101 is left to the linked-views stage
running beside this one. `physics.trace`'s `PhysicsTraceAnswer` gains `link`,
the `WorldLink` entity a trace came through, so its record has five members,
and an ability's hit local finds `hit`, `entity`, `point` and `normal` by name
(`AbilityOp::HitFields`, `AbilityHitLayout`); `PhysicsQueryOperations` is built
over a `World` as well as a `PhysicsWorld`, and `physics.clear_path` stays a
plain query. `LinkCrossingRefusal` moves to `zone/LinkCrossingRefusal.h`, and
`AdmitLinkCrossing` (`zone/LinkAdmission.h`) decides crossings for characters
and projectiles. `ResolvedLinks.h` gains `MappingFrom`, `LetsTravellerIn`,
`ExitParticipation`, `ExitPartition`, `ExitInPhysics`, `OtherSide`,
`NextApertureAfterExit`, `ActiveLinksOf`, and `LinkContinuation` its `Mapping`.
`RaycastThroughLinks` and `SweepShapeThroughLinks`
(`physics/LinkedPhysicsQueries.h`) are new. `ContinueThroughLinks` takes a
`LinkEntry` before its edge tolerance. `navigation/NavTraversal.h` gains
`NavTraverseThroughLink`, `kNavCrossThroughLink`, `kNavWorldLinkTraversal`,
`kNavWorldLinkStandOff`, `NavWorldLinkAnchor` and `NavWorldLinkId`, and `RegisterNavigationAgents`
registers that kind's tag and executor. `NavigationCookInput` gains
`WorldLinks`. `kCameraTiltMaxSpeed` is removed: tilt reads the subject's
`RelocationSerial`. A relocation gives a point order again with its point
unmapped. Save format, scene format, cooked formats and net protocol are
unchanged.

## v103

Carrying entities other than a body across a level change is removed.
`app/LevelCarry.h` goes (`LevelCarry`, `CarryRefusal`, `RefuseCarrying`), and
with it `LevelChangeRequest::Carrying`, `Carried` and `CarryLandmark` and the
`LevelChange` member that held them, so both layouts move.
`LevelChangeAdmission` loses `NoLandmark` and `NotCarriable`, its last two
values; the others keep theirs. `level.change` loses `landmark` and
`carry_within` and the refusals `no_landmark` and `not_carriable`;
`LevelChangeOperations` takes only the `LevelChange`, so its layout moves. The
`level.arrived` event (`LevelArrived`, `kLevelArrivedEvent`) and
`DeclareLevelChangeEvents` go. `RuntimeWorld::HoldingPartition` goes, so
`RuntimeWorld`'s layout moves. `KeepArrivedWithZone`,
`LoadedLevel::ScopeOfEntity`, `ZoneStateStore::RecordDeparted` and
`IsRecordedDeparted`, and `kDepartedZoneList` go; `RelocateEntity` stays, called by
link traversal, and `ForgetDecisionPlace` stays as the
`DecisionAgent` relocation rule; `ForgetLevel` forgets every
zone record of the level again. A gained member naming any authored id is
refused again, not only one its zone authored. The save format stays 2: a
`departed` list in an older save is now a list this build does not read, kept
and written back. The net protocol stays 13 and the scene format 3.

A save names its arrival by identity. `SavedGames::RequestWrite` takes the
arrival as an `EntityId` and `WritingArrival` answers a `PersistentEntityId`,
so `SavedGames`' layout moves; `SaveAdmission` gains `NoArrival` as its last
value. `save.write`'s `arrival` is an entity, resolved by
`FindLevelLandmarkOf` (new, beside a `FindLevelLandmark` overload by
persistent id). `RestoredBody::Arrival` is a `PersistentEntityId`. The
`sencha.bodies` section goes to version 2, whose arrival is the landmark's
persistent id. The save format stays 2.

`LevelLandmark` is renamed `ArrivalPoint` (`world/ArrivalPoint.h`), with its
component identity (`sencha.arrival_point`), scene key (`ArrivalPoint`), chunk
(`ARVP`) and placeable name ("Arrival Point"); `LevelLandmarkPlace`,
`FindLevelLandmark` and `FindLevelLandmarkOf` become `ArrivalPointPlace`,
`FindArrivalPoint` and `FindArrivalPointOf`. No alias reads the old key: every
scene in the engine's templates and in Loss Function was rewritten, and a
scene still naming `LevelLandmark` fails to load as any unregistered component
does. The scene format stays 3, since its structure is unchanged, and the save
format 2, since a save holds an arrival point's persistent id, not its
component.

Run-time spawns join a zone by one rule, `SpawnPartition` (new,
`zone/ZonePlacement.h`), which `inventory.drop` and a kept projectile both
use: the spawner's zone partition, else the zone of the streaming focus that
follows it, else the zone whose bounds hold the point. `ZonePlacement` gains
`PartitionOfFocusFollowing` (by entity), so its layout moves; `LoadedLevel`
answers it with `FocusSourceFollowing` and gains `FocusZoneOf`.
`InventoryRefusal` gains `NoZone` (`no_zone`) as its last value: a drop no zone
answers for is refused rather than left in the persistent partition. With no
`at`, a drop lands where its holder stands.

A zone keeps what its authored holders hold one way. `LoadedLevel` installs
`ZoneStateSerialization` with the serializers whether or not the game keeps
level state; its layout is unchanged. Whether level state is kept is policy of
the store it decides: `ZoneStateStore` gains `KeepLevelState` and
`KeepsLevelState` and a member, so its layout moves, and
`SavedGames::KeepLevelState` sets it on the store `RuntimeWorld` always
installs. `HeldRecordIndex` loses `Await`,
`SetAside`, `Resume`, both `SetAsideRecords` and `AwaitingScopeOf`, so its
layout moves; `SetAsideHeldRecords`, `ResumeHeldRecords` and
`DestroySetAsideHeldRecords` go. The save format stays 2: a zone's `held` list
is the one it already wrote.

Level transitions go; the level change stays for what replaces a whole level
(a death restart, the `map` and `world` commands, a restore, a new game). The
`level.change` verb (`app/LevelChangeVocabulary.h`, `LevelChangeOperations`)
and `EngineVocabularyBindings::BindLevelChanges` are removed, so
`EngineVocabularyBindings`' layout moves. `LevelChangeBodies` goes and
`LevelChangeRequest::Travel` takes only the level and its memory; `At` and the
arrival name go, so `LevelChangeRequest`'s layout moves. `LevelChangeAdmission`
loses `BodyInZone`, its last value. `participant_spawn/LevelArrival.h`
(`LevelArrival`, `KeptArrival`) goes, and `LevelChange` and
`ParticipantBodySpawns` lose their kept-body and named-arrival members.
`ArrivalPoint` loses `Name` and is a tag, so its layout moves; the level-wide
`FindArrivalPoint` by name goes. `RestoredBody` loses `ArrivalName` and its
`Root` is optional, so its layout moves: a `sencha.bodies` version 1 section's
arrival name is no longer resolved, and its body, like one whose version 2
arrival id does not parse, arrives at the game's spawn. The save format stays
2 and the scene format 3.

The exported `HoldRecord` and `NoteHeldRecordChanged` change what they do to an
authored held record. In a game that keeps level state, a record changed in
place, or moved to another authored holder of its own storage partition, keeps
its authored id, since the zone's patch carries the change; only a move to any
other holder (a body, a holder in another zone, a run-time holder, the world)
gives it and what it holds a runtime id. In a game that does not keep level
state, a change in place and any move give it a runtime id, as before.
`NoteHeldRecordChanged` no longer checks for the authority itself when nothing
is re-minted. `KeepingOfHeld` and `HeldRecordKeeping` (new,
`world/held/HeldRecords.h`) are the one rule both a zone's detach and a save use
for how long a holder's records are kept: they follow the holder's lifetime, so
an `at_restore` authored holder's records are no longer written into its zone's
`held` list.

A zone's import skips an authored package entity whose persistent id a live
entity already has, and logs it. `SavedGames::RequestWrite` refuses
`InSession` inside a network session, and `save.write` answers `no_arrival`
rather than `invalid_arguments`. A verb may declare the subset of its reason
enum it answers with `SENCHA_REFUSES` (`authored/AuthoredAnnotations.h`;
`VerbRefusalsNamed`, new in `authored/VerbRegistry.h`): the save verbs name
theirs, so none lists `bad_slot`, only `save.write` lists `no_arrival` and
`nothing_loaded`, and only `inventory.drop` lists `no_zone`. Codes are
unchanged.

`ReplicationLayout::Add<T>` again refuses any component that declares
lifecycle hooks, named members or not; `ComponentHasNamedIdField` goes.
`Counter` travels through a `ReplicationCodec` (`logic/CounterWire.h`,
`CounterWire`) instead of as its bytes, so it is no longer
`SENCHA_REPLICATED`. Its wire image and the replication table hash are the
pinned ones, so the net protocol stays 13.

## v104

A demanded zone within `NeighborLogicHops` hops of a focus also gets Logic, so
what stands one room from the player sees, hears, moves and acts.
`WorldPartitionStreamingConfig` gains `NeighborLogicHops` (default 1; 0 keeps
only the focus thinking) and `GraphStreamingConfig` its per-graph override,
so both layouts move. `RuntimeConfig` gains `StreamingNeighborLogicHops`, read
as `streamingNeighborLogicHops` or `streaming_neighbor_logic_hops`; a world
manifest's graph `streaming` object gains the optional `neighbor_logic_hops`.
Zones demanded by radius alone, and lingering zones, still do not think. The
world manifest format stays 4, the scene format 3 and the save format 2; the
net protocol moves to 14 below. `WorldPartitionRuntime`'s focus source keeps
its sweep position as optional, so its layout moves.

`SightSensor` gains `LooksFor`, an optional `GameplayTagId` named field
(`looks_for`): when set, sight drops targets not carrying it or a tag beneath
it before range, cone and ray. `SightSensor`'s layout and schema fingerprint
move, so cooked scenes holding it are recooked; an absent `looks_for` reads as
none, which looks for every target as before. `ObservationMemorySystem` gains a
cached query of sharers (only members in thinking partitions share), and
`SensorOverlaps` gains `ForgetPairsIf`, so both layouts move. `logic/Claims.h`
gains `CollectGroupMembers`, a `CollectGroupMembersWithin` over a member span,
and `GroupRoster`; `DecisionAgentSystem` gains `GroupMembers`, `Stats` and
`DecisionRunStats`, and its layout moves, so a decision pass walks each group's
members once and waits in line for a place run when the tick's are spent.

An entity that moves through a dock now changes zone (`docs/zone/membership.md`).
`AdvanceZoneFocus` and `ZoneFocusState` become `AdvanceZoneTraversal` and
`ZoneTraversalState` (`From`, still optional, and `Suppressed`); the zone is
passed in, the sweep reads `DockEndpoint::Frame` through the aperture kernel's
side and rectangle tests (`ApertureSignedDistance`, `InsideApertureRectangle`),
and it continues through up
to `kMaxDockCrossingsPerSweep` docks. `DockTraversalResult` gains `Crossings`,
`PlaneTests` and `CapReached`, and `DockCrossingOptions` gains `MaxCrossings`,
so both layouts move; `DockTraversalStatus` and `SafeSourcePosition` keep their
names. `RuntimeWorld` gains `MoveEntitiesToZones` with `ZoneTransfer` and
`ZoneTransferOutcome`, and `MoveEntityToZone` now dispatches partition
followers. `WorldPartitionRuntime` gains `Index()`, and `RelocateFocus` keeps
the current zone while its bounds hold the position. `ZonePlacement` gains
`RelocateFocusFollowing`. New in `world/relocation/Relocation.h`: `PlaceEntity`
and `PlacementOutcome`, the relocation operation without a mapping, which runs
the relocation `Mirrors` rules, so `InstallPhysicsBackendRelocation`'s mirrors
serve both. `RigidRelocation::Partition` goes, so `RigidRelocation`'s layout
moves and a relocation never changes a storage partition; a link crossing's
zone change goes through `MoveEntitiesToZones` (below).
`RootAndDescendants` takes a span of roots, and `InstallParentFollower` is new
(`world/transform/TransformHierarchy.h`); `InstallAttachments` installs it and
attachments no longer register a follower of their own. New: the membership step
`ZoneTraversalTable`, `ZoneMembershipCounts`, `EnsureZoneTraversalTable` and
`SeedZoneTraversal` (`zone/ZoneMembership.h`). `ZoneTransfer` with an invalid
destination names the persistent partition, and `MoveEntityToPersistent` goes
through `MoveEntitiesToZones` with its refusals. New authored component:
`CrossesZones` (`sencha.crosses_zones`, chunk `XZON`), additive to scene
format 3; it and `ZoneHunt` join `ZoneComponents`, so the registered set moves. `ProjectileSystem::KeepInZoneOf` goes: a projectile spawns in the
spawn rule's partition.

What the zone layer asks of other modules is one World resource, `ZoneRules`
(new, `zone/ZoneRules.h`): `ZoneRuleTable`s of crossing claims
(`ZoneCrossingRule`, `ZoneCrossingRow`, `ZoneCrossingClassifyFn`), hunter
traits (`ZoneHunterTraits`), hunt quarries and landings, with `ZoneRuleOwner`
so a game's rules are asked before the engine's, and `EnsureZoneRules` and
`ClassifyZoneCrossings`. The engine's defaults are registered by
`RegisterEngineZoneRules` (new, `zone_rules/EngineZoneRules.h`), which
`Engine::Run` calls; a game that builds its own World and runs the step calls
it itself.

A navigation agent finds its way through docks (`docs/navigation/runtime.md`,
"Through docks"). `SpawnPartition` is renamed `ZonePartitionOf`, since
navigation asks it where an order's target is as spawns ask it where to join.
`ZonePlacement` gains `Topology`, the loaded `WorldPartitionRuntime`, so its
layout moves. New: `navigation/DockNavigation.h` (`NavApertureMouth` and
`NavApertureLanding` on an `ApertureFrame`, `NavApertureSides`, and
`NavDockArrival` with `NavDockArrivalPoint`), `zone/DockRoute.h`
(`FirstDockToward`, taking the manifest), `ZoneGraphMayExpand`
(`zone/ZoneDemand.h`), and `LetsTravellerIn(DockSide, directions)`
(`zone/WorldPartitionManifest.h`), the one direction predicate for docks and
links, so `LetsTravellerIn(const ResolvedLink&, DockSide)` goes from
`zone/ResolvedLinks.h`. An order to an entity in another zone ends
`DestinationInOtherZone` for an agent without `CrossesZones`, whether the
target is in a zone partition or followed by a focus; an agent with it is
routed through the docks.

`PhysicsContext` gains `Logic`, the partitions where characters move
themselves, so its layout moves; the engine passes its frame's Logic set. A
character in a zone with Physics and no Logic now holds still instead of
moving on with the last motion its logic composed.

An authored entity that changes zone is saved where it went
(`docs/zone/membership.md`, "Saves"). `ZoneStateStore` gains `RecordTransfer`,
`MovedHolderOf`, `RecordMovedMemberMade` and `MovedMemberOf`, with
`MovedMemberState` (new); `AuthoredEntityState` gains `Made`, so its layout
moves. `ZoneStateLists.h` gains the `moved` list (`kMovedZoneList`,
`MovedZonePointer`, `EncodeMovedList`, `DecodeMovedList`) and the `moved`
gained form (`kMovedGainedForm`). The save container stays format 2: the list
and the form are additive, and an older build carries both unread.

A client holds each entity in the zone the authority holds it in
(`docs/zone/membership.md`, "Client sync"), so `kNetProtocolVersion` is 14 (13 is link replication, v103).
An entity record gains a zone bit and, when set, the zone
(`ReplicationSnapshotWire::ZonePresentBits`), sent while the peer's floor is
below `ReplicationChangeStore::EntityState::ZoneChangedAt` (new), so that
layout moves. A zone grant carries the zone's account and
`NetZoneScopeVerb::Account` (new) what is added to it: `NetZoneScopeUpdate`
gains `Account` (`ZoneAccount`, new, `zone/ZoneAccount.h`), and
`NetZoneScope::Entry` gains `Accounted` (`ZoneAccountIds`, new), so both
layouts move, and `NetZoneScope` gains `AccountedOf`, `SetAccounted`,
`UnscopedAccountedOf`, `SetUnscopedAccounted` and `RetainUnscoped`; new are
`NetZoneScopeUpdateBytes`, `NetFitZoneAccount` and `NetZoneAccountLeftOut`.
`SnapshotApplyRequest` gains `Zones` and `SnapshotApplyResult` gains
`ZoneMoves` and `ZoneDeferred` (counted against `Complete`); `ReplicationRuntime::ZoneScopeStats` gains
`AbsentLeftOut` and `MovedLeftOut`. `ReplicationRuntime::PublishZoneScope` and
`Apply` take an optional `RuntimeWorld*`, `ApplyZoneScope` an optional
`RuntimeWorld*`, and `AcknowledgeResidentZones` a non-const `RuntimeWorld&`;
`NetZoneStreaming::Update` takes the `RuntimeWorld` and gains
`AccountsLeftOut`. With a world, a zone is granted only once it is resident
on the authority. `ReplicationRuntime` gains `PublishZoneAccounts`, which keeps
every held account current and accounts for the persistent partition (as
`kWorldSceneZone`) and zones outside scope control with the session; a revoke
forgets what the peer was told stands in the zone instead of destroying it.
`RuntimeWorld` gains `PersistentStateScope`, `SetPersistentStateScope` and
`AppendResidentZones`; `PersistentEntityIndex` gains `Changes` and `NoteMoved`.
`ZoneStateStore` gains `AbsentAuthored`, `IsAuthoredBy`, `IsZoneAuthored`,
`RecordAccount`, `UpdateAccount`, `ForgetAccount` and `AccountOf`;
`ZoneStateMemory.h` gains `AccountZone`, `AccountIdsOf` and `MovedMemberPayloads`, and
`ZonePackageImporter.h` gains `ApplyZoneAccount` and `ZoneAccountOutcome`.
`CaptureZoneState` does nothing on a machine that is not the authority, and
such a machine's import follows the account instead of a record of its own.
`RuntimeWorld::MoveEntityToPersistent` now dispatches partition followers.
`NetPeerCommandBuffer` credits an acknowledgement that arrives with no input,
which it dropped before. The save, scene and world manifest formats do not
change.

A stalker hunts through zones that are not loaded (`docs/zone/hunting.md`).
`ZoneHunt` (`zone/ZoneHunt.h`, `sencha.zone_hunt`) is a new authored component
and implies `CrossesZones` (`MayCrossZones`, new, `zone/CrossesZones.h`).
`zone/ZoneHunting.h` is new (`ZoneHuntTravel`, `EnsureZoneHuntTravel`,
`ZoneHuntCounts`); a hunt's quarry, traits and landing come from `ZoneRules`,
and perception's `FreshestRemembered` (`perception/ObservationMemory.h`) is the
engine's quarry. `FocusSourceId` moves to `zone/FocusSourceId.h`. `ZoneStateStore` gains `HoldAtHome`, `MoveMember`,
`RecordHunt`, `ForgetHunt` and `HuntsOf`, so its layout moves;
`ZoneStateLists.h` gains the `hunting` list (`kHuntingZoneList`,
`HuntingZoneEntry`, with its traits' profile and lift, `EncodeHuntingList`,
`DecodeHuntingList`) and the gained-member codec (`MovedGainedMember`,
`SourceGainedMember`, their encoders and decoders, `GainedMemberPlace`,
`WithGainedMemberPlace`);
`ZonePackageImporter.h` gains `MakeZoneGainedMembers`; `ZoneStateStore` also
gains `HeldOf` and `MoveHeld`, `HeldRecords.h` gains `LeaveAuthoredHeldRecords`
and `HeldRecordForms.h` `SavedHolderOf`, and a kept child is written `moved`
without an origin; `ZonePlacement` gains
`SourceFollowing` and `FocusSubjects`, which `LoadedLevel` answers from
`FocusSourceFollowing` and the new `FocusFollowedEntities`
(`app/SessionParticipantProjection.h`). The save container stays format 2:
the list is additive. `NetReplicated` stays unsaved; `MovedGainedMember` and
`HuntingZoneEntry` gain `Replicated`, so an entity made again from a `moved`
member or a hunt replicates as it did.

The review fixes to membership and hunts change these as well. A one-way dock
refuses a passage against its direction for every entity:
`DockTraversalStatus` gains `BlockedWrongWay`. `PlaceEntity` reseeds the membership
step: `ZoneTraversalTable` gains `Reseed` and its layout moves, and
`zone/ZonePlacement.h` gains `ReseedZoneTraversal`. A hunt keeps its quarry by
persistent identity and where its hunter stood: `HuntingZoneEntry` loses
`Target` and gains `Quarry` and `Position`, so its layout and the `hunting`
list's encoding move (both are new in this version). `ZoneRules` gains
`HuntHandOff` (`ZoneHuntHandOffFn`) and `ZoneHunterTraits` gains `Speed`, so
both layouts move; `ZoneHunt::Speed` is optional and defaults to zero, the
hunter's own top speed. `ZoneHuntTravel`'s layout moves. `ZoneStateStore`
gains `HuntOf`, `HuntForgetting` and an overload of `HuntsOf` that fills a
vector. `perception/ObservationMemorySystem.h` gains `RememberObservation`.
`NavAgentPhase` gains `HeldAtZoneEdge` (`held_at_zone_edge`); a point order's
zone is now that of the point. `world/FocusPartitions.h` is new
(`FocusPartitions`, a World resource the frame refreshes) and
`WorldPartitionRuntime` gains `FocusPartitions`; `GroupRoster` gains a
partition filter, so its layout moves, and `Clear` takes the partitions that
count. World validation gains `partition.graph.thinking_beyond_preload`. The
save, scene and world manifest formats and the net protocol do not change.

The networking and persistence fixes change these too. `ZoneTraversalTable`
gains `Idle` and `Pending`. `PersistentEntityIndex::Register`, `Unregister`
and `NoteMoved` take the partition and it gains `ChangedAt`, so its layout
moves. `ZoneAccount` gains `Left`, and protocol 14's account verb carries it;
`net/NetZoneScope.h` gains `kNetZoneAccountBudgetBytes` and
`NetZoneAccountMemberFits`, `NetFitZoneAccount` keeps a lone large member, and
`NetZoneScope` gains `ConfirmUngated` and `HasConfirmedUngated`, so its layout
moves; a `ZoneAck` for a zone outside scope control now confirms it (protocol
14 is new in this version, so its number stays). `ReplicationRuntime` gains
`AccountTotals` (`ZoneAccountTotals`), `ZoneScopeStats` gains `MovedRefused`
and `AccountsComputed`, `ApplyZoneScope` takes the prefab spawner and the
interpolation, and its layout moves. `ReplicationClientIdentity::Bind` takes
whether the binding is authored and it gains `IsAuthoredBinding`, so its layout
moves; `ReplicationReleaseClientEntity` is new. `NetZoneStreaming` loses
`AccountsLeftOut`, so its layout moves. `ZoneStateStore` gains
`ForgetMovedPointer`, `AbandonResidency` and `MovedMembersOf`, and
`IsZoneAuthored` reads an index, so its layout moves. `NetReplicated` stays
unsaved: `MovedGainedMember` and `HuntingZoneEntry` gain `Replicated`, so the
`moved` member gains an optional `replicated` key and the `hunting` list's
encoding moves (both new in this version).

One rule decides a crossing at a dock and at a link (`docs/zone/membership.md`,
"Who may cross"). `zone/LinkAdmission.h` becomes `zone/CrossingAdmission.h`:
`AdmitLinkCrossing`, `LinkAdmission` and `LinkTraveller` give way to
`AdmitCrossing` (by a `ZoneCrossingRow`, or classifying the entity by the
World's `ZoneRules`), `CrossingAdmission` (its `Transfer` a zone, not a
partition), `CrossingEnd` with two `CrossingEndOf` (a link end, a dock end),
and `CommitCrossing`. `zone/LinkCrossingRefusal.h` becomes
`zone/CrossingRefusal.h`: `LinkCrossingRefusal` is `CrossingRefusal`, and
`LinkCrossingRefusalName` (`movement/LinkTraversal.h`) is `CrossingRefusalName`;
`AuthoredZoneOwned` goes and `BoundToZone` and `TransferRefused` are new, so
the values after `DestinationNoLogic` renumber, and `LinkCrossing::Refusal`
and `LinkTraversalStats::Refusals` carry them (`LinkCrossing` is sent to its
owner, under protocol 14). A zone-owned run-time character without
`CrossesZones` is refused at a link into another zone, and one that crosses is
not marked `KeptWithZone`. `ZoneCrossingRow` gains `Upright` and
`CarriesLogic`, so its layout moves, and `ClassifyZoneCrossing` (one entity)
is new; the engine's crossing rules no longer claim projectiles, which stay
stored where they were launched. `DockCrossingOptions` loses `RefuseWrongWay`
and gains `Admit` (`DockAdmissionFn`) and `AdmitContext`;
`DockTraversalStatus` gains `Refused` and `DockTraversalResult` gains
`Refusal`, so both layouts move. `ZoneTraversalTable` loses its resident
physics list, so its layout moves. `World::LocateEntity` is const.

`LinkTraversalStats::Refusals` goes from 9 entries to 10 (`CrossingRefusal::Count`
gains `BoundToZone` and `TransferRefused` and loses `AuthoredZoneOwned`), so its
layout and `LinkCrossings`' move. `world/relocation/Relocation.h` no longer
includes `ecs/StoragePartitionId.h` or `<optional>`, so a header that took them
from it includes them itself.

The one crossing rule keeps the movement module free of the `RuntimeWorld`. A
crossing's zone change is made by the system that owns it: `LinkCrossings` gains
`Transfers`, `LinkTraversalSystem` is built from the `RuntimeWorld` rather than
the World and gains `MoveCrossed` (`Drain` calls it first), and the membership
step moves a dock sweep into `DockTraversalResult::Transfer`, a new member.
`DockAdmissionFn` returns a `CrossingAdmission` rather than a `CrossingRefusal`.
`CommitCrossing`, `CrossingEndOf` for a dock end and the free
`MoveEntitiesToZones(World&, ...)` do not exist: a link crossing calls
`RelocateEntity` itself, and no resource points a World back at its
RuntimeWorld. `ZoneTransfer`, `ZoneTransferOutcome` and `ZoneTransferRefusal`
live in `world/ZoneTransfer.h`, which `world/RuntimeWorld.h` includes.
`ZoneCrossingChunk` is a class over a run of one chunk's rows, not the chunk
view itself, so a crossing rule's signature reads the same and its `Count`,
`Entity` and `TryRead` are the run's. `AdmitCrossing` asserts that `ZoneRules`
is installed, and a client's admission names no transfer and does not judge
`DestinationNoLogic`.

## v105

Linked views; v101, left for this stage, is unused. The runtime
frame keeps its per-view state in `RenderViewFrame` records
(`render/RenderViewFrame.h`): `DefaultRenderPipeline` loses its single queue,
light set, camera, particle frame and shadow request members for a fixed array
of records, and gains the linked-view selection, frame state and merged shadow
requests, so its layout changes. `FrameContext` gains `Scissor`, and
`ScissorOf` is new in `graphics/vulkan/Renderer.h`. `ScratchTag` gains
`LinkedViewSurfaces`, `GpuScope` gains `LinkedViews` and `CpuScope` gains
`LinkedViewExtraction`, each before `Count`. `RenderStats` gains the linked-view
counters (capture schema 14). `ParticleEnvironment::Viewer` becomes `Viewers`, a
span with the main camera first. `SkinnedPoseFrameData` gains a private key
index (`IndexInstances`, `FindInstance`) and is no longer an aggregate.
`ShadowResidency` gains `CopySlotRecords`. The sky, particle, mesh particle and
mesh features take the `RenderViewFrame` they draw and implement the new
`ISceneViewContent` (`render/SceneViewContent.h`); `Renderer` gains
`FeaturesInPhase`, and `kSceneClear` moves to `graphics/vulkan/Renderer.h`.
`FrameScratchRing` and `GpuFrameScratch` gain `Room`, with `ScratchRoom`,
`ScratchNeed`, `FitsScratch` and `CombinedNeed`. `SkinnedPoseInstance` and
`SkinnedPoseCandidate` gain `LinkedOnly`. `render/extract/RenderViewExtraction.h`
is new. `EngineGraphicsConfig::ScratchViewFloorBytes`
defaults to 24 KiB. New: `render/LinkedViewCamera.h`, `render/LinkedViewSelection.h`,
`render/LinkedViewFrame.h`, `render/ViewShadowRequests.h`,
`graphics/vulkan/LinkedViewSurfacePass.h`, `graphics/vulkan/LinkedViewRecorder.h`
and the two features. Save, scene, cooked and wire formats are unchanged.

`CrossingRefusal` gains `ExitBlocked` before `Count`, so the owner-only
replicated `LinkCrossing.Refusal` byte keeps every earlier value.
`CharacterHasRoomAt` is new in `movement/LinkTraversal.h`,
`ApertureTolerance::CapsuleRoom` is new, `CapsuleHalfSegment` is new in
`physics/components/CharacterController.h`, `CharacterMoverPool` gains `Physics`,
and `LinkTraversalStats` gains `Rescues`, so its layout moves.
`LinkTraversalSystem` gains `RescueStranded` and `StrandedTicks`, and its
straddler record grows and its five report lists become one, so its layout moves.

`PresentedView` gains `CarriedThrough` and `CarriedOutOf`, and
`PresentCameraView` takes the rig's anchor. `RenderTargetView` loses `ColorLayout` and `ColorAccess` for `Store`,
`Id`, `DepthFormat` and `Lifetime`; `RenderTargetStore` gains `ColorAccessOf`,
`CommitColorAccess` and `HoldsReadableColor`, and `Peek` becomes `HoldsImages`; `RenderTargetSession` has one
constructor, over a view, with `RenderTargetPlanes`. `BloomPlane` is removed,
`BloomPass::Blur` takes views, and `OutlineMaskAttachments` holds its mask as a
view. `app/LevelCommands.h` gains `WorldTravelFor`; the `world` command takes an
optional start zone. Save, scene, cooked and wire formats are unchanged.

## v106

Local collision at apertures (plan Stage 6C). `CrossingRefusal` gains
`NoLocalCollision` before `Count`, so the owner-only replicated
`LinkCrossing.Refusal` byte keeps every earlier value. `CharacterMoveRequest`
gains `StaticCollision` and `PhysicsQueryFilter` gains `StaticCollision`, both a
`StaticCollisionSource`, new in `physics/PhysicsTypes.h`; `CollisionLayer` gains
`LocalCollision` (4), and the backend's character-body object layer moves to 5.
`CharacterMover` gains `ContactScanDistance`. `CharacterMoverPool` takes the
sets in its constructor and gains `LocalCollision`, so its layout moves.
`CharacterHasRoomAt` takes the static collision to judge against, and
`StaticCollisionAt` is new, in `movement/LinkTraversal.h`; `CrossingApertureSide`
is new in `movement/components/LinkCrossing.h`. `LinkTraversalStats` loses
`RecessTooShallow`, so its layout moves; `ApertureTolerance::RecessMargin` is
removed, and `CollisionCut` and `EmbeddedDepth` are new; `ApertureFrame.h` gains
`BoxSupportInterval`, `BoxReachesApertureFromFront` and `BoxWithinApertureReach`.
The traversal system gains `ReconcileLocalCollision`, reaching the sets through
`CharacterMoverPool::LocalCollision`, and loses its recess probe;
`LinkTraversalSystem::Services` is unchanged. `PhysicsStepSystem` holds the sets,
so its layout moves. `CollisionShapeCache` gains `BuildMesh` (returning a
`MeshBuild`) and `Release`, `PhysicsWorld` gains `CollectStaticTriangles`,
`TrackStaticChanges`, `TakeStaticChanges` and `MaxStaticChangeBoxes`, and
`math/geometry/3d/Plane.h` gains a `ClipConvexPolygon` against a plane. New:
`physics/LocalCollisionSets.h` and `math/geometry/3d/TriangleClip.h`. Save,
scene, cooked and wire formats are unchanged.

## v107

Linked queries at flush walls. `RaycastThroughLinks` and
`SweepShapeThroughLinks` take the `LocalCollisionSets` after the links, and
`RaycastHit` and `ShapeSweepHit` gain `Carried`, so their layouts move.
`ProjectileSystem::Services` gains `LocalCollision` after `Physics`, and
`PhysicsQueryOperations` holds the sets, so both layouts move;
`PhysicsQueryOperations` and `EngineVocabularyBindings::BindPhysics` take them
last, defaulting to none. `physics/PhysicsWorld.h` gains `TriangleSource` and
`SourcedTriangles`, `BodyDesc` gains `TriangleSources`, so its layout moves, and
`PhysicsWorld::CollectStaticTriangles` fills `SourcedTriangles`.
`LocalCollisionTriangles` takes and returns `SourcedTriangles`, and
`LocalCollisionSets` gains `QueryShapeReach`. `CollisionShapeCache::BuildMesh`
numbers each triangle, and the cache gains `SizeBytes`. `ApertureFrame.h` gains
`SegmentSpan` and `SegmentWithinApertureReach`, and `physics/CollisionShape.h`
`CollisionShapeBoundingRadius`. `LinkedRaycastHit` and `LinkedSweepHit` gain
`BeyondReach`, so their layouts move, and `physics/LinkedPhysicsQueries.h` gains
`RaycastFromLinkExit` and `SweepShapeFromLinkExit`. `ProjectileSystem` gains
`BeyondReach()` and the members behind it, and its private `Sweep` takes the
link crossed. Save, scene, cooked and wire formats are unchanged.

## v108

What stands in a zone other than the one storing it is drawn by the views of the
zone it stands in. `zone/DisplacedEntities.h` is new: the `DisplacedEntities`
World resource, `DisplacedInView`, `kMaxDisplacedEntities` and `CollectDisplacedInto`;
`zone/CrossingAdmission.h` gains `RecordStandingZone` and `RelocateThroughLink`.
`RelocationResult` gains `Group`, the members it relocated, so its layout moves.
`RenderExtractionSystem`, `LightExtractionSystem` and
`ShadowCasterExtractionSystem` gain a retained `DisplacedInView`, so their
layouts move, and with them `RenderViewExtraction` and `DefaultRenderPipeline`,
which hold them by value. `World` gains `TryGetIfRegistered`, and
`StaticMeshCache` and `SkinnedMeshCache` gain `Adopt`. Save, scene, cooked and wire
formats are unchanged.

## v109

The linked-view surface is the aperture's rectangle drawn with depth clamp.
`LinkedViewSurfaceLook` loses `Depth`, so `LinkedViewFrame` and
`DefaultRenderPipeline`, which hold it by value, move; the
`render.linked_views.surface_depth` cvar is removed. `LinkedViewSurfaceInstance`
replaces `Back` with `Shape` (`LinkedViewSurfaceShape`, new) and `ScreenLine`,
keeping its 64 bytes, and `MakeLinkedViewSurface` takes the eye.
`GraphicsPipelineDesc` gains `DepthClamp`, so its layout moves. `RenderViewFrame`
gains `ClampsSurfaceDepth`, so `DefaultRenderPipeline`, which holds its records by
value, moves again. `LinkedViewSurfacePass::Draw` takes a `LinkedViewSurfaceNearPlane`, the pass holds
two pipelines, and `LinkedViewSurfaceDepthBias` and
`LinkedViewSurfacePipelineState` are new. `render/LinkedViewCamera.h` gains
`EyeInApertureOpening` and `ScreenSideBehindAperture`. Save, scene, cooked and
wire formats are unchanged.

## v110

**ECS cleanup and correctness.** Non-template `World` methods move out of
`ecs/World.h` into `engine/src/ecs/World.cpp`, `World::AddComponentsRawBatch`
and `RemoveComponentsRawBatch` become private (`CommandBuffer` is a friend),
`ComponentMeta` absorbs `Provisioning`, `World::FrameCounter` starts at `1`,
and `World::Resources` moves onto `ecs/ResourceStore.h`. `ResourceRegistry` is removed
and `RuntimeZoneRecord::Resources` becomes a `ResourceStore` (`Register` is now `Add`). `Archetype` replaces `LastChunkByPartition_`
with `AvailableByPartition_` and sizes tag-only chunks to
`ChunkSizeBytes / sizeof(EntityIndex)`. `CommandBuffer` drops
`ComponentPayload::Align` and the redundant `CreateEntity()` overload and
routes overwrites through `World::ReplaceComponentRaw`. `World` gains
`InitializeComponentRaw`, `AddComponentRaw` loses its unused alignment
parameter, and `InitializeComponent<T>` / `ReplaceComponent<T>` forward to the
raw forms. `WorldComponentSchema` adds `IndexByType_`, and its `Entry` keeps
only `Register` and `Defaults`: import, initialize, write and remove go through
`World`'s raw operations. `Registry` drops its second resource bag
(`Registry::Resources`); a registry's resources live on `Registry::Components`.
`Query(const World&)` requires `IsReadOnly`, and `Query` / `ChunkView::TryRead`
reject empty tag types and duplicate or conflicting accessors at compile time.

## v111

World-space particles pass through links. `ParticleEmitterState` gains
`MeetsAperture` and `FastestSquared`; `ParticleEffectInstance` gains `Path`
and `Linked`, an index into the runtime's table of link data (new
`ParticleLinkedState`, `ParticleLinkedStates`, `ParticleStepPath` and
`ParticlePathPassage`), so `ParticleRuntime`'s instance pool moves.
`ParticleEnvironment` gains `Links` and `LocalCollision`, `ParticleUpdateStats`
gains `Crossings` and `RefusedCrossings`, and `ParticleSources` gains
`LocalCollision`, so `ParticleSystem` moves. `ParticleRuntime` gains
`NoteRelocation`, `LinkedStatesOf` and private members, and `ParticleAnchoring`
a `NoteRelocations` step. `ParticleBounds.h` gains `ParticlePullTurned` and
`ParticleMotion.h` `ParticlePullOf`. `LinkEntry` gains `Shown`
between `Travel` and `Sight`, so `Sight`'s value moves, and `zone/ResolvedLinks.h`
gains `Enters`; `ApertureFrame.h` gains `BoxStraddlesAperture` and
`ApertureBounds`, `ParticleBounds.h` `ParticleStepReach`, and `ParticleMotion.h`
`ParticleScaledSum`. `ParticleEffectInstance` also gains `StepsLinks`, and
`ParticleRuntime.h` now includes `zone/ResolvedLinks.h`, so
`ParticleEnvironment::Links` is a span of a complete type. `RaycastThroughLinks`
and `SweepShapeThroughLinks` (`physics/LinkedPhysicsQueries.h`) gain a trailing
`LinkEntry entry` defaulting to `Travel`, which their callers compiled against
the old header call unchanged. Save, scene, cooked and wire formats
are unchanged.

## v112

A mesh reaching through a link is drawn as two clipped halves
(`docs/renderer/straddling-meshes.md`). `RenderQueueItem`, `MeshDrawInstance`,
`ShadowCasterItem`, `ShadowCasterState` and `ShadowCasterGatherResult` gain a
trailing `std::optional<Plane> ClipPlane`, and `RenderQueue` and `ShadowCasterSet`
gain `ClippedItems` and `LinksActive`, so all of them grow. `DefaultRenderPipeline` gains the
`StraddlingMeshTable Straddling` member (new `render/extract/StraddlingMeshes.h`);
`RenderExtractionSystem::Extract`, `ShadowCasterExtractionSystem::Extract` and
`AppendShadowCasterSections` gain trailing defaulted parameters, `ExtractQueue`
gains a `straddling` parameter, and `LinkedViewExtractInputs` gains `Straddling`. `MeshForwardPass` and
`ShadowDepthPass` hold their pipeline families per clip variant (new
`graphics/vulkan/MeshClip.h`), so both move. `VulkanBootstrapPolicy` gains `OptionalDeviceFeatures` and
requires `depthClamp`; `VulkanDeviceService` gains `GetEnabledFeatures` and its
member; `EngineGraphicsConfig` gains `ClipDistance`. `CrossingEnd` gains a leading
`LinkId Link`, so its layout moves, and the World gains the `RecentLinkExits`
resource (new `zone/RecentLinkExits.h`). `DisplacedInView` gains `Withhold`;
`ApertureFrame.h` gains `kApertureMoverReach`, `PointInFrontWithinApertureReach` and
`PlacedBoxReachesThroughAperture`, and defines `ApertureSignedDistance`,
`ApertureCoordinates` and `InsideApertureRectangle` inline, so the engine no longer
exports them. `TransformHistory.h` gains `ResolvePresentationPosition`. The opaque sort key's material field narrows from
13 to 12 bits for the clipped bit. Save, scene, cooked and wire formats are
unchanged; the graphics config reads the new `clipDistance` key with a default.

## v113

Post effects gain a third domain. `PostEffectDomain` gains `Screen`, `RenderPhase`
gains `Screen` before `DevelopmentOverlay`, whose value moves, and `GpuScope` gains
`PhaseScreen`. `render/post/CrtEffect.h` is new: `kCrtEffectName` and
`CrtEffectParams`, for the `sencha.crt` effect the engine now registers, and
`render/post/CrtEffectCVars.h` its player settings. Save, scene,
cooked and wire formats are unchanged.

## v114

A camera's exclusion names one image of the excluded entity. `CameraRenderData` gains
`ExcludedImage`, an `EntityImage`, and loses `CarriedThrough` and `CarriedOutOf`, so its
layout moves; `CameraRenderData::Excludes` takes the image drawn. `LooksBackAtTheRig` is
removed. `render/extract/EntityImage.h` is new and holds `EntityImage` and
`ImageSeenThrough`. `CarriedRenderScope` is removed from `render/extract/StraddlingMeshes.h`:
`StraddlingMesh::CarriedScope` becomes `Carried`, an `EntityImage`, and a far half casts
under `kCarriedHalfCasterScope`.

**Fingerprint.** `render/RenderViewFrame.h`, `render/extract/Camera.h`,
`render/extract/EntityImage.h`, `zone/WorldPartitionIds.h`, `math/geometry/3d/Frustum.h`
and `math/geometry/3d/Plane.h` join the fingerprint: `Engine` holds the render pipeline,
whose inline `GetCameraData()` reads `CameraRenderData` out of the main view's record.
The module layout tests freeze `CameraRenderData`. `PresentedView`, save, scene, cooked
and wire formats are unchanged.

## v115

Kinematic bodies move with the velocity that covers each tick's move.
`RigidBodyBinding::SyncToPhysics` takes the tick's `dt`. `PhysicsWorld` gains
`MoveKinematicBody`, and `TeleportBody` now zeroes a kinematic body's velocity.
`world/transform/TransformHistory.h` gains `SnapsAtNextCapture`. No component layout
changes. Save, scene, cooked and wire formats are unchanged.

## v116

A linked query meets an aperture's local collision set wherever its shape could touch
the opening. `RaycastFromLinkExit` and `SweepShapeFromLinkExit`
(`physics/LinkedPhysicsQueries.h`) take the active links after the queries, and the
`LinkEntry` last, defaulting to `Travel`. A shape that touches far geometry through an
opening passes where it touches, so `LinkPassage::Distance` is never past the hit. No component or struct layout changes. Save, scene, cooked and wire
formats are unchanged.

## v117

Linked views nest. `kMaxLinkedViews` rises from 4 to 8, so `kMaxRenderViews` is 9.
`DefaultRenderPipeline`, which `Engine` holds, keeps its views in a `RenderViewRecords`
(`render/RenderViewRecords.h`, new and fingerprinted) in place of the view array: the main
record, and the camera `GetCameraData()` reads, stay where they were, and the linked
views' records move to storage the first drawn view allocates, so the pipeline shrinks.
`RenderViewExtraction`, `LinkedViewDrawPlan`, `ViewShadowRequests` and the linked view and
shadow features take the records in place of a span. `RenderViewFrame` loses
`ShowsLinkedViews`. `RenderStats` gains `LinkedViewsDepthLimited`, `LinkedViewsBelowArea`
and `LinkedViewDrawnPixels` (capture schema 15). `LinkedViewSelection` plans views at
every depth: `LinkedViewRequest` gains `Path`, `SeenBy`, `Depth` and the carried
`Camera`, flat apertures name the view that sees them, `Select` takes held paths and
`CollectAperturesSeenInView` is removed; `ReadLinkedViewSettings` and
`kMaxLinkedViewDepth` are new. `CarryCameraThroughLink` takes the untilted projection.
`LinkedViewFrame` and `LinkedViewOutcome` (`ParentNotDrawn`) carry each view's parent as
the record it is seen in; `LinkedViewFrame::AddView` takes the parent record and assigns
the view's own. `AdmitLinkedViews` is replaced by `LinkedViewDrawPlan`
(`render/LinkedViewDrawPlan.h`), which also takes `LinkedViewScratchNeeds`,
`LinkedViewAdmission` and `LinkedViewTarget` (from `LinkedViewRecorder.h`, so the
fingerprinted `graphics/vulkan/` headers change). `ISceneViewContent::RecordView` takes the
index of the record it draws. `ParticleSystem`'s constructor takes the console, and
`AppendLinkedViewers` is new. `RenderQueue`, save, scene, cooked and wire formats are

## v118

Bodies take impulses, report their mass and carry a motion quality and a surface.
`PhysicsWorld` gains `ApplyImpulse`, `ApplyImpulseAt`, `ApplyAngularImpulse`,
`GetMassProperties` (new `BodyMassProperties`), `SetMotionQuality`,
`GetMotionQuality`, `SetFriction`, `GetFriction`, `SetRestitution` and
`GetRestitution`. `physics/PhysicsTypes.h` gains `BodyMotionQuality` with an
`EnumSchema`, `kDefaultBodyFriction` and `kDefaultBodyRestitution`. `BodyDesc`
gains `MotionQuality`, `Friction` and `Restitution`, so its layout moves.
`Collider` gains `Friction` and `Restitution` and grows; `RigidBody` gains
`MotionQuality` in its tail padding. Every default is the backend's own, so
existing content behaves as before. Scene and save JSON read a record without
the new members at their defaults, so the scene version and the save format do
not change; the schema fingerprints of `Collider` and `RigidBody` change, so
cooked scenes holding them are recooked. Neither is replicated: the wire is
unchanged.

## v119

Bodies report what they touch, and a contact can be turned down before it is solved.
`physics/PhysicsContacts.h` is new: `BodyContact`, `ContactTransition`, `ContactEvent`
and `ContactPredicate`. `PhysicsWorld` gains `SetReportsContacts`, `ReportsContacts`,
`ContactEvents` and `SetContactPredicate`. `BodyDesc` gains `ReportsContacts`, so its
layout moves. No component changes. Save, scene, cooked and wire formats are unchanged.

## v120

Two bodies can be made to pass through each other, and two can be joined. `PhysicsWorld`
gains `ExcludePair`, `IncludePair`, `IsPairExcluded` and `AddFixedConstraint`.
`UnpackEntity` (`physics/RigidBodyBinding.h`) reads a value with generation 0, which no
entity has and a body without `BodyDesc::UserData` carries, as no entity. No component or
struct layout changes. Save, scene, cooked and wire formats are unchanged.

## v121

Groundwork for links made during play. `zone/RuntimeLinkId.h` is new:
`MintRuntimeLinkId`. `LinkFault` gains `NoId` and `SharedId`, appended.
`LinkTraversalSystem::Services` gains `Bodies`, so its layout moves.
`LocalCollisionSets` gains `BuildIfPending` and `RigidBodyBinding` gains
`HoldsBodiesOf`. No component changes. Save, scene, cooked and wire formats are
unchanged.

## v124

A moving body can meet a local collision set in place of the level's static geometry.
`PhysicsWorld` gains `SetBodyStaticCollision` and `GetBodyStaticCollision`. No component or
struct layout changes. Save, scene, cooked and wire formats are unchanged.

## v125

Gravity has one owner. `world/WorldGravity.h` is new and fingerprinted: the World
resource `WorldGravity`, `Gravity` and `GravityOf`. What carried gravity no longer does:
`FreeLocomotionSystem` loses its constructor arguments, `GetGravity` and `GetUpAxis`;
`DilatedCharacterStepSystem`'s constructor takes only the physics step;
`StepCharacterTick`, `StepScaledCharacterTick`, `CharacterMoverPool::Drive` and
`CharacterMoverPool::Step` lose their gravity and up arguments; `PawnReplayRequest` loses
`Gravity` and `UpAxis`. `CharacterMoveRequest` is constructed from a gravity and an up
axis. `PhysicsWorld` gains `SetGravity` and loses `GetGravity`: ask
`GravityOf(world).Acceleration()`. `ParticleEmitterDefinition` gains `GravityScale`, and
its `Acceleration` no longer includes gravity; `ParticleEnvironment` gains `Gravity`;
`ParticlePullTurned`, `ParticleTravelBound` and `ParticleStepReach` take it;
`kParticleStandardGravity` is gone. No component changes. Save, scene, cooked and wire
formats are unchanged.

## v126

Live lights shine through the links set to carry them. `render/LightGpuTypes.h` gains `GpuLightImage`,
`kMaxLightImages`, `MakeGpuLightImage` and `LightImageReaches`; `GpuLight` is unchanged.
`RenderLightSet` gains `LightImageCount` and `LightImages`, so it and `RenderViewFrame`
grow. The view uniform block (`MeshViewUniforms`, `mesh_view.glsli`) names its second
count `LightImageCount` and ends in `LightImages`: every earlier offset stands, and a
material shader built against the old block still reads what it read.
`RenderViewExtraction::EndWithoutLinkedViews` is no longer static, `LinkedViewExtractInputs`
gains `Visible` and `MaxLightImages`, and `DefaultRenderPipeline::ExtractLinkedViews` takes
the visible partitions. `EngineGraphicsConfig::ScratchViewFloorBytes` defaults to 28 KiB.
`RenderStats` gains three counters (capture schema 16). New headers:
`math/geometry/3d/ConeReach.h`, `render/LightImageSelection.h` and
`render/extract/LightImageExtraction.h`, which also declares `AnyLinkCarriesLiveLight`.

`WorldLink` (`zone/WorldConnectionComponents.h`) gains `bool CarriesLiveLight`, schema field
`carries_live_light`, default false, after `EndpointB`: the component grows and its layout
changes. `ResolvedLink` gains `CarriesLiveLight` after `Upright`, which moves every later
member. A scene or saved game written without the field loads with it off. The `World Link`
schema fingerprint changes, so a level cooked before this version is refused at load with
"recook the level" until it is cooked again. The wire format is unchanged: `WorldLink` is
not replicated.

## v127

Logging has one owner. `LoggingProvider` holds the lock, the level and the sinks, is neither
copied nor moved, and its `Clear` is `RemoveSinks`. `Logger` is a handle to it and no longer
constructible from a list of sinks. `ILogSink::Write` takes a `LogRecord`, and `ILogSink` has
no level of its own. `GetLogger` also takes a name. `FileLogSink` is made by
`FileLogSink::Open`. `DebugLogSink` is replaced by `LogHistory`, and
`DebugService::GetLogSink` by `GetLogHistory`. `EngineDebugConfig` gains `MinLogLevel` and
`LogRoot`. `Logger::Record` writes whatever the level, for the console's exchange, which
`LogConsoleExchange` logs; `ConsoleFeed` shows only the history, and `DrawConsoleView` and
`ConsolePanel` take the `Console` logger. `MeshLoader` is replaced by `LoadMeshFromBytes`, `LoadMeshFromFile` and
`LoadSkinnedMeshFromBytes`, which return their error.

**Fingerprint.** It covers every installed header instead of a kept list, which had missed
the logging headers and 176 others of the 389 that `Engine.h`, `Game.h` and `GameContexts.h`
reach. It also covers the public compile definitions (`SENCHA_ENABLE_VULKAN` and the rest),
which change class layouts, and text after a `//` inside a string literal, which the old
hash dropped. It is computed as part of the build. A token changed in any installed header
now means rebuilding modules; a comment still does not.

Save, scene, cooked and wire formats are unchanged.

## v128

Openings in a floor, and limits on speed. `physics/CharacterReach.h` is new: `CharacterProbe`,
`CharacterProbeOf` and `CharacterApertureReach`. `ApertureFrame.h` renames
`kApertureMoverReach` to `kStraddlingRootReach` and gains `ApertureTolerance::FacesUp` and
`ApertureFacesUp`. `LocalCollisionSets::ReachMargin` is 3.203 m, was 2.5 m, and `QueryShapeReach`
moves with it; the class gains `AskReach`, and its layout moves. `LocalCollisionMotion` gains
`Up`, `LocalCollisionChoice` gains `At` and `FloorOpening`, `LocalCollisionStats` gains
`ReachRefused` and `AskedGathers`, `LocalCollisionSets` gains `MaxAskedReach`, and `Choose`
takes an `ApertureClosed`. `CharacterMoveRequest` gains `AllowStairStep`, `CharacterSupportResult` gains `OnCarriedGeometry`, and
`CharacterMoverPool` gains `SetApertureClosedTo`. `movement/LinkTraversal.h` gains
`NearestRoomInFront` (was `LinkTraversalSystem`'s), `NearestRoomOnRim`, `ApertureClosedTo`
and `LinkTraversalStats::PutOnRim`; `zone/CrossingAdmission.h` gains
`CrossingRefusalEverywhere`.

`RigidBody` and `BodyDesc` gain `MaxSpeed`. `LocomotionOutput`, `MotionRequest`,
`ResolvedMovementTuning` and `MovementTuningPatch` gain `SpeedLimit`; `LocomotionOutput`
grows to 32 bytes and `MotionRequest` to 40. `RigidBody`'s default is the backend's own limit, so
existing bodies behave as before. Scene and save JSON read a record without `max_speed` at
its default, so the scene version and the save format do not change; `RigidBody`'s schema
fingerprint changes, so cooked scenes holding one are recooked. Nothing new is replicated:
the wire is unchanged.

## v129

What collides with what is data. `physics/PhysicsTypes.h` gains `CollisionFilter`,
`FiltersMeet`, `CollisionChannels`, the engine's profiles and query filters, and
`DefaultCollisionFilter`. `PhysicsQueryFilter`, `BodyDesc` and `CharacterMoverConfig` each
gain a trailing `Collision`, so their layouts move, and `PhysicsWorld` gains
`GetCollisionFilter`. `physics/CollisionProfiles.h` and
`physics/CollisionProfileDeclarations.h` are new: `CollisionProfileId`, the World resource
`CollisionProfiles` and the `physics.collision_profiles` data type. `Collider` and
`CharacterController` gain `Profile` and grow. Scene JSON reads a record without it as no
profile, which derives what the body had before, so the scene version does not change; the
schema fingerprints of both change, so cooked scenes holding them are recooked. Neither is
saved or replicated: the save and wire formats are unchanged. `physics/LevelGeometry.h` gains
`LevelBacksShot`, the rule the backstop measure and a game share.

## v130

Every pass that depth tests against the scene projects from eye-relative positions
(`docs/renderer/shaders.md`, "Projecting from the eye"). The view uniform block's first field,
`ViewProjection` in `mesh_view.glsli` and `MeshViewUniforms`, becomes
`EyeRelativeViewProjection` and takes a world position less `ViewPositionTime.xyz`. No offset or
size changes. A material shader that names the old field no longer compiles; one that never read
it needs only a rebuild. New header: `render/EyeRelativeViewProjection.h` (`MakeEyeRelativeViewProjection`).
`LinkedViewSurfacePass::Draw` and `ParticlePass::Draw` take the view's `CameraRenderData` in
place of a matrix; `ParticleMeshPass::Draw` takes it with a `ParticleMeshAmbient` in place of a
filled push block. `LinkedViewSurfacePushConstants`, `ParticleMeshPushConstants` and the push
block of `ImmediatePipeline` gain the eye, at 96, 112 and 88 bytes. `ParticleRenderFrame` loses
`CameraPosition`; a pass takes the eye from the view's camera. No component, save, scene,
cooked or wire format changes.

## v131

The near plane is at depth 1 and the far plane at depth 0, in every view and shadow map
(`docs/renderer/depth.md`). `MakeVulkanPerspective`, `MakeVulkanOrthographic` and
`MakeObliqueProjection` give points those depths; a module with a pipeline, a clear or a shader
of its own that tests depth takes the state from `graphics/vulkan/DepthState.h` and
`clip_depth.glsli`, both new, or draws nothing. `GraphicsPipelineDesc::DepthCompare` defaults to
`kNearestWins`; its depth biases still read positive as away from the eye, and are named for it
(`GraphicsPipelineDesc::DepthBiasConstantAwayFromEye` and `DepthBiasSlopeAwayFromEye`, as are
`ImmediatePipelineConfig`'s), `RasterDepthBiasOf` giving the rasterizer's. New headers:
`math/ClipDepth.h` and `graphics/vulkan/DepthState.h`. `Frustum::FromViewProjection` puts the near
plane where the projection does, which orthographic views were not culled by before, and
`Frustum` gains `KeepingAtLeast` and `KeepingAtMost`. `Mat4::MakePerspective` and
`Mat4::MakeOrthographic`, which gave OpenGL's clip space and had no caller, are gone.
`LinkedViewSurfaceDepthBias` loses `Constant` for `ArithmeticTermsFraction`,
`FixedPointDepthSteps` and `PixelSlopeFraction` (all positive toward the eye), and
`LinkedViewSurfacePushConstants` names its last two floats `ArithmeticMargin` and `FixedPointMargin`;
no size or offset changes. No component, save, scene, cooked or wire format changes.

## v132

131 belongs to another change. The character's side of a link is split by what it does, with no
change in behaviour. `movement/LinkCrossingLog.h` is new and holds what
`movement/LinkTraversal.h` had of events, `LinkTraversalStats`, `LinkCrossings` and
`LinkCrossingReplay`, with `RecordLinkCrossing` and `LinkCrossings::CountLive` beside them.
`movement/CharacterRoom.h` is new and holds `CharacterHasRoomAt`, `NearestRoomInFront`, which now
takes the character's up, and `NearestRoomOnRim`. `movement/LinkCrossingDecision.h` is new:
`DecideLinkCrossing` with `ApertureContact`, `ApertureSight` (a link, a side and what the
decision reads), `ArrivalPlace` and `CrossingDecision` replaces `StepCrossingPhase`,
`CrossingInput` and `CrossingStep`, and `CrossingAction` (`None`, `GoThrough`, `HoldInFront`,
`PutOnRimElseLeave`, `PutOnRimElseHoldInFront`) names what is done. `ClearingItsExit` says
when the refusal is not read. `EndLinkCrossing` is gone: assign `LinkCrossing{}`.
`LinkCrossing` compares by value and `CrossingIsAt` is new beside it. `ResolvedLinks` gains
`FindEnd`, and `ApertureFrame.h` `CapsuleFitTolerance`. `LocalCollisionStats::ReachRefused`
becomes `ReachPastMaximum` and `ReachGivenUp`, so its layout moves. No component, save, scene,
cooked or wire format changes.

## v133

A character crosses a link at any tilt. `RigidRelocation` gains `PoseMapping`, and
`FrameRelocation` gains `Before`, the world pose before the relocation.
`RelocationRuleKind::MapsWhenUpright` and `RelocationResult::KeptUprightState` are gone: a rule
for state held about world up is a `Maps` rule that reads `RelocationFrame::MapPose`,
`MapPosePoint` or `MapPoseVector`, and `RelocationFrame` loses `Yaw` and `Upright` for
`PoseMapping` and `RootBefore`. New: `math/geometry/3d/AimAngles.h` (`TurnAim`,
`AimBeforeTurn`), `KeepsWorldUp`, `YawOfDirection` and `PoseMappingAbout` in `RigidMapping.h`, `TurnedLook`
in `LookOrientation.h`, `LookOf` in `Aim.h` and `NearestRoomToStandUp` in `CharacterRoom.h`;
`IsUprightMapping` is gone for `KeepsWorldUp(mapping.Rotation)`. `RelocationTurns` holds `Rotations` for
`Yaws` (72 to 168 bytes), `RecordRelocationTurn` takes a rotation and `TurnBetween` answers
one, as does `PawnCommandTick::TurnSinceConfirmed`. `WorldTransformHistory` gains
`CrossingTurn` and `CrossingShift` (28 bytes), and `CarryWorldTransformHistory` takes a
`PoseCarry`. `LinkRule::NotUpright` is gone. `kNetProtocolVersion` is 15 and the replication
table hash moves. No save, scene or cooked format changes.

## v134

A view rights itself after a tilted crossing. `camera/CameraRightingState.h` is new: a World
resource beside `CameraTiltState`, with `ViewLean`, `RigCrossing`, `LeanAfterCrossing`, `EaseLean`
and `LeanedPose`; `PresentCameraView` takes the camera's rig. `FrameRelocation` gains `PoseMapping`
and `Tick`, and `FrameRelocations` `SetTicksRun`; a host that drives its own ticks calls
`SetFrameRelocationsTicksRun` after each with the ticks the clock has run. `TransformHistory.h`
gains `ShiftNotYetDrawn`, `IsDrawnBeforeTiltingCrossing` and `RequestTransformHistorySnapForSerial`;
a camera system that writes its own pitch from a `LookOrientation` holds it while the second is
true. `TurnAt` is in `RelocationTurns.h`. `MeasuredFrom` is in `CameraViewOffset.h` and
`SmoothStep` in `math/Smoothing.h`. `AdmitsStraddleThrough` is gone from `StraddlingMeshes.h` for
`ShowsWayThroughTo` in `RecentLinkExits.h`. No component, save, scene, cooked or wire format changes.

## v135

The debug overlay owns its window's input instead of sharing it. `PlatformServices` gains
`TextInput`, a `WindowTextInput` (`platform/WindowTextInput.h`, new): the only caller of SDL's text
input, so a host that called `SDL_StartTextInput` itself holds it there. `UiService` takes one
after its window. `ImGuiDebugOverlay` loses `ProcessSdlEvent` and `IsCapturingInput` for `Input()`,
a `DebugOverlayInput` (`debug/DebugOverlayInput.h`, new) whose `Mode()` answers the second; its
constructor takes the frame loop and the text input. Also new: `debug/ImGuiSdlInput.h` and
`platform/SystemCursors.h`. ImGui's SDL backend is no longer in the engine, and without
`SENCHA_ENABLE_DEBUG_UI` neither is ImGui. A panel is written as before. No component, save, scene,
cooked or wire format changes.

## v136

A link says how far a character is sure to rise out of an end that lies in a floor. `WorldLink` gains
`MinimumExitRise` and `ResolvedLink` a copy of it. New: `math/MinimumRise.h` (`VelocityRisingAtLeast`,
`RiseClearsRim`, `RiseToReachRim`) and, in `WorldLinkValidation.h`, `LinkRule::ExitRiseInvalid` and
`LinkRule::ExitRiseTooLow`; `LetsTravellerOut` stands beside `LetsTravellerIn`. `ValidateAuthoredLinks`
takes the height of the character that walks the level. A scene written without the field loads with
the default, 1 m. Cooked worlds and levels that hold a link recook, by the component's schema
fingerprint. No save or wire format changes.

## v137

Opening the debug overlay pauses the game, beside the pause menu. `PauseState` takes a
`PauseRequest` (`None`, `InputOnly`, `SuspendSimulation`) from each `PauseSource` (`Shell`,
`Diagnostics`) and works the pause out from them: `PausePhase`, `PausePolicy`, `PauseTransition`,
`Phase`, `SetPolicy`, `GetPolicy`, `Effective` and `HasPendingRequest` are gone for `Request`,
`IsPaused` and `SuspendsSimulation`. `Apply` returns nothing and takes the contexts as a pointer,
null in a world without input mapping. A game that set the policy calls
`PauseMenu::SetPauseWhileOpen`; `PauseMenu::Update` takes no arguments, and the engine applies what
it asked for before the next frame's ticks. `Engine::Pause` and `Engine::Back` exist without
`SENCHA_ENABLE_UI`. `EngineConsoleConfig` gains `PauseOnOpen`, which `console.pause_on_open` writes,
so `RegisterConsoleCVars` takes the config by reference. `DebugOverlayInput` gains `HandleBack` and
`ImGuiSdlInput` `IsPopupOpen`. No component, save, scene, cooked or wire format changes.

## v138

The debug overlay owns its windows, and one can stay on screen while playing. An `IDebugPanel` no
longer calls `ImGui::Begin` and `End`: `Draw` is gone for `Describe`, which returns a
`DebugWindowDesc` (id, title, default size, whether it starts open), and `DrawContents`, the inside
of the window; `OnOverlayOpened` may be overridden. A panel starts closed unless it says otherwise,
and opens from the overlay's toolbar. `DebugOverlayMode` moves to `debug/DebugOverlayMode.h` (new)
and gains `Passive`, so a caller that compared it with `Interactive` asks `TakesInput`.
`DebugOverlayInput` takes the overlay's `DebugWindowSet`, `DebugService` gains `TimesOpened`, and
`ImGuiDebugOverlay::AddPanel` returns nothing. Also new: `debug/DebugOverlayView.h`,
`debug/DebugWindowSet.h`, `debug/DebugWindowPlacement.h` and `math/geometry/2d/RectPlacement.h`. No
component, save, scene, cooked or wire format changes.

## v139

The debug overlay has a look of its own and a whole-number scale. `DebugWindowDesc::DefaultSize` is
the size at `debug.ui.scale` 1, and the overlay multiplies it. A panel takes a colour for text that
means something from `DebugColors` (`debug/DebugOverlayColors.h`, new), in linear colour as the
swapchain expects. `ImGuiDebugOverlay` takes the scale before its log, `FindDebugWindowRect` the
spacing between windows, and `EngineConsoleBuiltins` gains `ReadDebugUiScale`. Also new:
`debug/DebugOverlayStyle.h`, `debug/DebugOverlayToolbar.h`, `debug/DebugUiScale.h` and
`math/SrgbColor.h`, the one sRGB conversion. No component, save, scene, cooked or wire format
changes.

## v140

The debug overlay's windows are kept between runs. `DebugWindowSet` holds where each window stands
beside its open and pinned flags: `DebugWindowFlags` is `DebugWindowLayout`, with a `Rect` at
`debug.ui.scale` 1, and `FlagsOf` is `LayoutOf`. `DebugOverlayInput` gains `SetOnClosed` and
`ImGuiDebugOverlay` gains `Windows`. Also new: `debug/DebugWindowFile.h`, `debug/DebugWindowJson.h`
and `WriteFileTextMakingFolders` in `core/io/FileBytes.h`. `Engine` holds the file, so its size
changes. A panel is written as before. No component, save, scene, cooked or wire format changes; the
new `debug_windows.json` is read only by the overlay.

## v141

Joints. `physics/PhysicsConstraintTypes.h` gains a description for each kind
(`FixedConstraintDesc`, `BallConstraintDesc`, `HingeConstraintDesc`, `DistanceConstraintDesc`,
`SliderConstraintDesc`, `SwingTwistConstraintDesc`, `PulleyConstraintDesc`), `JointEnd`, `JointFrame`,
`JointMotor`, `JointMotorMode`, `JointBreakLimits` and `BrokenConstraint`. `PhysicsWorld` gains
an `Add...Constraint` for each, `SetJointMotor`, `GetJointPosition` and `BrokenConstraints`.
`AddFixedConstraint` takes a `FixedConstraintDesc` where it took two bodies and a pose, and
either end may be the world. Existing bodies and joints behave as
before.

`PhysicsJoint` (`physics/components/PhysicsJoint.h`) is a joint a level authors, made by
`JointBinding`, which `PhysicsStepSystem` owns (`GetJoints`). It is saved and not replicated:
a save gains its patches, and the scene, save and wire formats are otherwise unchanged.
`PhysicsWorld::ExcludePair` and `IncludePair` take a `PairExclusion`, `Asked` by default, and
`PhysicsWorld` gains `CanJoin`. `physics/JointFaults.h` says what makes a description one of no
joint. `joint.set_motor`, `joint.position` and `joint.broken` join the engine's vocabulary
(`physics/JointVerbs.h`, `physics/JointBrokenEvent.h`, `app/JointBreakSystem.h`).

A driven pose takes the spring response, force limits and torque limits it refused.
`PhysicsConstraintTelemetry` is `PositionError`, `AngularError`, `Force` and `Torque`; the two
commanded speeds and their spellings are gone. `PhysicsWorld` gains `GetLocalBounds` and
`AreWithin`, `PairExclusion` gains `Carried`, and `CharacterMover::Body` and
`CharacterMoverPool::BodyOf` give the body a mover has in the world. A mover passes through
what that body is excluded from; nothing excluded one before.

`BodyCarry` (`carry/BodyCarry.h`) is what a carrier carries, held by `BodyCarrySystem`. It is
saved and not replicated. `carry.take`, `carry.drop`, `carry.carrying`, `carry.body` and
`carry.ended` join the engine's vocabulary (`carry/CarryVerbs.h`, `carry/CarryEndedEvent.h`).
`math/geometry/3d/ClampedToLength.h` and `math/geometry/3d/AabbDistance.h` are new.

A scene's collision is one mesh. `SmapContents::Collision` is an optional `SmapCollision` where
it was a list of cells, `LoadZoneCollision` takes it and returns whether it made a collider, and
`CollisionShapeCache` loses `Join` and `Part`. The cooked `.smap` is version 3: recook levels.

A carry that cannot stand is ended as `gone`, so `CarryRefusal` gains `InChain` (`in_chain`),
before `StoodOn`, for a carrier that is carried or a body that carries. `BodyCarrySystem::Services::Movers`
is a `CharacterMoverPool*` and no longer const, as the system makes a mover that is due before
it passes it through. `physics/PhysicsQueries.h` gains `ShapeRayHit` and `RaycastShapeSurface`, which is
`RaycastShape` and also says which way the surface faces. `PhysicsWorld::OrderConstraints` orders joints among
joints and driven poses among driven poses, so a mixed list swaps no places between the two. A spring driven
pose is told no more error than it closes on at `MaxDriveClosingSpeed` and `MaxDriveClosingAngularSpeed`, as
their comment always said.

A dynamic or kinematic body is drawn between ticks: `RigidBodyBinding` gives its entity a
`WorldTransformHistory`, and so a `RelocationSerial`. An attachment that has such a body is refused as
`NotCosmetic`. `FrameZoneView` gains `Simulated` and `ZoneParticipation` gains `Simulated()`;
poses are propagated and captured there, where they were in `Logic` alone.
`SettleWorldTransformHistory` and `SnapsAtNextCapture(World, EntityId)` are new, and what is parented
under an entity that snaps snaps with it.

`kDefaultBodyMotionQuality` is `Swept`, where `BodyDesc` and `RigidBody` defaulted to `Discrete`. A
level that says nothing of it gets the new default; one that says `discrete` keeps it. The scene format
is unchanged.

`CharacterCrouch` (`movement/components/CharacterCrouch.h`) lets a character shorten its capsule, stepped by
`CharacterCrouchSystem` and `StepCrouch` (`movement/CrouchStep.h`). It is saved, replicated and predicted,
so the replication table hash moves; the net protocol stays 15. A character without one is as before.
`MovementIntent` gains `Crouch`. `CharacterMover` gains `SetCapsule`, `CharacterMoverPool` gains
`SetHeight` and `StaticCollisionOf`, and `world/SimulationTimeline.h` gains `IsSimulatedHere`. A save that names
an arrival leaves out `CharacterCrouch` as it does `KinematicState`.

`JointMotor` has an `Acceleration`, without end unless set, and `PhysicsJoint` a `motor_acceleration`, 5 unless
set. `math/StoppingSpeed.h` is new.

## v142

A wall an opening lies on is cut away under it. `RenderQueueItem` gains `OpeningCutMask`, a bit mask,
and `IsDrawnInPart()`; `RenderQueue` gains `CutAtOpening` and `OpeningCuts()`, and `OutlineFrame`
`CutAtOpenings`. New: `render/OpeningCut.h`, whose fields name what `w` holds
(`NormalAndHalfThickness`, `RightAndHalfExtent`, `UpAndHalfExtent`), and `BoxTouchesAperture` in
`ApertureFrame.h`. `MeshPushConstants` gains `OpeningCutMask` after `Params` (112 to 116 bytes), and
the view block an array of sixteen cuts (6608 to 7632 bytes), so a module's material shaders
recompile; they are cut through `MeshOutput`, and the built-in forward shader cuts at the top of
`main`. `EngineGraphicsConfig::ScratchViewFloorBytes` defaults to 32 KiB and
`ScratchWorldFloorBytes` to 401 KiB, `ScratchTag::LinkedViewSurfaces` charging the World pool instead
of Optional. `LinkedViewExtractInputs` gains `Outlines`, `RenderStats` `LinkedOpeningsClosed` and
`LinkedSurfacesMissing`, `RepeatedFailureLog` `Report` and `EndPeriod(failures)`, and captures are
schema 17. Gone, with the depth bias of a linked view's surface: `LinkedViewSurfaceDepthBias`, the
margins in `LinkedViewSurfacePushConstants` (96 to 88 bytes) and `FixedPointDepthStep`. No component,
save, scene, cooked or wire format changes.

## v143

Vehicles. `PhysicsWorld` gains `AddWheeledVehicle`, `AddTrackedVehicle`, `CanCarryVehicle`,
`ApplyVehicleControls`, `SaveVehicleState`, `RestoreVehicleState` and `ReadVehicle`, with their types in
`physics/VehicleTypes.h` and `physics/VehicleFaults.h`. `OrderConstraints` orders vehicles among
vehicles, which are solved before every joint. Existing bodies and joints behave as before.

A dynamic body may balance elsewhere than at its shape's centre: `BodyDesc::CenterOfMassOffset` and
`RigidBody::CenterOfMassOffset`, both zero by default. Bodies without one behave as before.

`Vehicle` (`physics/components/Vehicle.h`) makes a vehicle of an entity's body, from a data asset of type
`physics.vehicle` (`physics/VehicleDefinition.h`), and brings `VehicleControls` and `VehicleState`, which are
saved. `VehicleWheelVisual` has a child entity drawn as one of the wheels. None of the four is replicated.
`VehicleBinding` makes and drives them, and `PhysicsStepSystem` owns it (`GetVehicles`) and takes the cache
its definitions are in (`SetDataAssets`). `VehicleFault` ends with `Chassis` and `Definition`.
`vehicle.speed`, `vehicle.gear`, `vehicle.engine_speed`, `vehicle.lean` and `vehicle.flip_upright` join the
engine's vocabulary (`physics/VehicleVerbs.h`). Saves gain the patches of the two saved components, and the scene,
save and wire formats are otherwise unchanged.

Seats (`docs/gameplay/seats.md`). `Seat`, `SeatOccupancy` (saved) and `CharacterMoverSuspended` are new
components, the first two with the scene chunks `SEAT` and `SOCC`, `SeatSystem` places and drives for whoever sits, and the locomotion mode `movement.mode.seated`
(`kSeatedMode`) is built in. `seat.enter`, `seat.leave` and `seat.seated` join the engine's vocabulary. A game
names the actions a driver uses in the resource `VehicleInputActions`. `RoomToStepOut` and
`CapsuleStandOff` are public in `movement/CharacterRoom.h`.

A `std::array` member of a component's schema is archived as a list (`core/serialization/Archive.h`).
A world's first step takes up the impulses of a vehicle restored before it.

A spring of a driven pose is refused for a damping ratio that is not finite.

A solid body set elsewhere by `SetBodyTransform` or `TeleportBody` wakes what slept on it, as removing it did,
and what it is set into.

## v144

What turns an aim through a link is no longer always the link's own rotation. New in
`math/geometry/3d/AimAngles.h`: `AimRotationThrough`. `RigidRelocation` gains an optional
`AimRotation`, Mapping's rotation unless given; `RelocationFrame` and `FrameRelocation` gain
`AimRotation`, which a rule or a reader that turns an aim reads in place of `Mapping.Rotation`.
`RelocationTurns` gains `AimRotations` beside `Rotations` (168 to 296 bytes), `RecordRelocationTurn`
takes a `RelocationTurnRecord`, and `TurnBetween` is gone for `AimTurnBetween`, which composes the aim's.
`TurnAt` still answers the link's own. `PawnCommandTick::TurnSinceConfirmed` is `AimTurnSinceConfirmed`.
`kNetProtocolVersion` is 16 and the replication table hash moves. No save, scene or cooked format changes.

## v145

A local collision set's two floors meet at the aperture's plane, where 2 cm was left between them.
`PhysicsWorld::CollectStaticTriangles` takes the origin its triangles are offsets from.
`LocalCollisionTriangles` takes each list as offsets from its own aperture's origin and returns the set as
offsets from the near one's. `CutTrianglesBehindAperture` is gone for `CutTrianglesAtAperture`, which takes
an `ApertureCut`, and `ClipTrianglesClearOf` is new. `ApertureTolerance::CollisionCut` keeps its value and
now bounds only the wall an aperture is set on. No save, scene, wire or cooked format changes.

## v146

`RenderLightSet` gains a trailing `LightImagesMayAppear`, cleared by `Reset`, so `RenderLightSet` and
`RenderViewFrame` change size. Extraction sets it on the main view while an active link carries live light and
`render.light_images.max` allows images, and `MeshForwardPass` then builds its light image pipelines on that
frame, not when the first image is drawn. A module that fills in a view's lights itself leaves the flag false,
and its pipelines are built with the first image, as before. Save, scene, cooked and wire formats are unchanged.

## v147

A locomotion mode registers the step it moves by, so a client can predict any mode and an actor's
own time reaches it. `LocomotionModeEntry` gains `Step`, a `LocomotionStepFn`
(`movement/LocomotionStep.h`, new); `LocomotionModeRegistry` gains `StepOf` and a `Register` for a
mode with no session, and `Register<Session>` and `RegisterWithCandidate` take a step last. It
is required: a mode that wrote `LocomotionOutput` from a system of its own moves that into a step. `FreeLocomotionSystem` is gone for `LocomotionSystem`, which
runs every registered step, so a game that ordered a system against the first names the second.
`StepFreeLocomotion` takes a `LocomotionStepInput` and moves to `movement/FreeLocomotion.h`.
`LocomotionOutput` and `MotionRequest` gain `AllowGroundSnap`, true by default. A replayed or
dilated step resolves its own tuning (`movement/CharacterTuning.h`, new). Also new:
`math/geometry/3d/UnitOr.h`. The seated mode's step goes on as its seat goes, and `CharacterMoverPool::Step`
moves no one whose mover is suspended. No save, scene, cooked or wire format changes.

## v148

A `FluidVolume` component (`physics/components/FluidVolume.h`, schema `fluid_volume`, scene chunk `FLUD`)
marks a sensor whose inside is fluid, and `physics/FluidQuery.h` answers for it: `FluidSurfaceOf` and
`QueryFluidAt`. `PhysicsQueries` gains `SensorsAt`, and `CollisionShape.h` gains `CollisionShapeReach`.
Nothing that existed changes, and no save or wire format does.

## v149

Characters swim. `movement.mode.swim` is a second built-in mode (`LocomotionModeRegistry::SwimMode`), stepped by
`StepSwimLocomotion` and chosen by `SwimModeFor` (`movement/SwimLocomotion.h`, new). `Immersion` is a declared
component, schema `Immersion`, scene chunk `IMRS`, that content opts a character into; `ImmersionSystem` and
`SampleImmersion` (`movement/ImmersionSampling.h`, new) are its only writers. `MovementIntent` gains `WishRise` and
`movement/SteerAlong.h` is new. `LocomotionStepInput` gains `Movers` and `CarryScale`. `CompiledMovementProfile`, its bound form and
`ResolvedMovementTuning` gain `Swim`, from an optional `swim` block in a movement profile. `MovementTags` gains
`InFluid` and `Submerged`, both projected. `FluidVolume` gains `flow`, and `FluidQuery.h` gains `FluidFlowOf`. A
character with no `Immersion` moves as before. `ecs/CachedQuery.h` is new. No save or wire format changes.

## v150

Rigid bodies float. `RigidBody` gains `buoyancy`, 0.8 by default (`kDefaultBodyBuoyancy`), so a body already in a fluid
volume now sinks through it more slowly than it fell. `FluidVolume` gains `density_scale`, `linear_drag` and
`angular_drag`. `PhysicsWorld` gains `ApplyBuoyancy`, which takes the new `FluidMedium` (`physics/PhysicsTypes.h`),
`WakeBodiesNear` and `GetWorldBounds`; `FluidQuery.h` gains `FluidPrecedes`. `physics/FluidBuoyancy.h` is new, owned by `PhysicsStepSystem`. Scene and save
JSON read a record without the new fields at their defaults, so neither format changes; both components' schema
fingerprints change, so cooked scenes holding one are recooked. Nothing new is replicated.

## v151

A view can be under a fluid. `FluidVolume` gains `fog_color`, `fog_density` and `ripple`. `sencha.submerged`
(`render/post/SubmergedEffect.h`, new) is a scene effect that `FluidViewSystem` (`app/FluidViewSystem.h`, new) holds. `sencha.bloom`
moves to `kBloomOrder`, so an effect can run before it. Post effects can read the scene's depth: their push block
grows to 120 bytes, so an effect's shader is recompiled against the new `post_effect.glsli`, which gains
`SceneViewPosition`; `PostEffectFrame` gains `Projection`. `CameraClearance`
(`camera/CameraClearance.h`, new) is a runtime-only camera component that a relocation clears, and `camera/FluidClearance.h` writes it; a camera without
one draws as before. Renderer headers: `DepthUse` and `VulkanBarriers::OrderDepth` replace `OrderDepthAttachment`,
`RenderScopeDesc` and `FrameContext` gain `DepthUsage`, `FrameContext` gains `SceneDepthBindless`, and
`OutlineMaskAttachments` takes a `DepthToRead`. `FluidQuery.h` gains `FluidSurfaceNear`, and `clip_depth.glsli`
gains `ViewZOfDepth` and `DepthOfViewZ`.
`FluidVolume`'s schema fingerprint changes, so cooked scenes holding one are recooked. No save or wire format changes.

## v152

`RenderPhase::Blended` comes between `MainColor` and `Post`, so the values after it move. `IRenderFeature` gains
the virtual `SamplesSceneDepth`. Particles and blended meshes record in it: `MeshForwardPass` draws a queue's halves
with `DrawOpaque` and `DrawBlended`, and `BlendedMeshRenderFeature` is new. `MaterialShaderDesc` gains
`SamplesSceneDepth`, and the view block gains the scene depth's index and terms (7632 to 7648 bytes), so a module's
material shaders recompile; `scene_depth.glsli` and `fluid_light.glsli` are new. The engine registers
`sencha.fluid_surface` (`render/EngineMaterialShaders.h`, new) and ships `materials/engine/water.smat`.
`EngineGraphicsConfig::ScratchViewFloorBytes` defaults to 64 KiB. `GpuScope` gains `PhaseBlended`. `RenderTargetDesc`
gains `DepthSampler` and `RenderTargetView` `DepthBindlessIndex`. No save or wire format changes.

## v153

A fluid answers what moves in it. `FluidVolume` gains `splash_cue`, and `sencha.fluid_surface` shows the rings held in
the new `FluidRipples` (`render/FluidRipples.h`), which `FluidDisturbanceSystem` (`app/FluidDisturbanceSystem.h`, new)
adds. `FluidRippleRenderFeature` draws them into a `FluidRippleMap` (both new), whose index and place the view block
gains (7648 to 7680 bytes), so a module's material shaders recompile. `GpuScope` gains `FluidRipples`. `sencha.fluid_film`
(`render/post/FluidFilmEffect.h`, new) eases an eye through a surface, and `SubmergedEffectParams` gains `Seconds`.
A swimmer with `float_immersion` below 1 stays where it stops once wholly under, where it rose before, and the field defaults to
0.8. `PresentCameraView` takes the view's aspect, `NearPlaneReach` replaces `NearPlaneClearance`, and
`FluidSurfaceNear` looks only straight over and under. `PhysicsQueries` gains `SensorsAlong`. A body whose `gravity_scale` is 0 is
no longer lifted. `vfx.emit` gains `scale`, carried by `ParticleSpawnRequest`, `ParticleEffectInstance` and
`ParticleEmitterView`. A cue's presentation may read the port `strength`; `CuePresenter` (`abilities/CuePresenter.h`, new) runs one.
`FluidVolume`'s schema fingerprint changes, so cooked scenes holding one are recooked. No save or wire format changes.

## v154

A blended surface may read the colour of the opaque scene as well as its depth. `SceneReads` (`graphics/SceneReads.h`,
new) says which: `IRenderFeature::ReadsOfScene` replaces `SamplesSceneDepth`, and `MaterialShaderDesc::Reads` replaces its
field of that name. The view block names the copy in what was padding, so a module's material shaders recompile, and
`scene_behind.glsli` replaces `scene_depth.glsli`. `sencha.fluid_surface` bends what is seen through it by its second
parameter block's second value, 0 in a material that does not give it. `GpuScope` gains `SceneCopy`, and `RenderTargetDesc`
`Transfers`. No save or wire format changes.

## v155

A particle emitter may be `lit` and have `soft` edges: `ParticleEmitterDefinition` gains `Lit` and `Soft`.
`ParticleRenderInstance::AxisSoft` replaces `Axis`, whose octahedral coordinates are 12 bits each (`PackOctahedral`), and
`ParticleRenderFrame` gains `SoftParticles`. `ParticlePass` and `ParticleMeshPass` draw with a `RenderLightSet`, in place of
`ParticleMeshAmbient`. The view block moves to `graphics/vulkan/MeshViewUniforms.h`, unchanged, with `MeshViewUniformsOf` and
`UploadMeshViewUniforms`; `ScratchTag` gains `ParticleViewUniforms`, so the tags after it move. No save or wire format changes.

## v156

A material shader may move its mesh. `MaterialShaderDesc` and `MaterialShaderType` gain `VertexSpirv` and
`VertexClipDistanceSpirv`; `mesh_vertex.glsli` and `mesh_material_values.glsli` are new and ship with what they include, as do
`scene_behind.glsli` and `scene_depth.glsli`. The mesh push block and the bindless textures are visible to the vertex stage.
`FluidVolume` gains `surface_cell`, and the cook cuts its surface into cells that wide, which `sencha.fluid_surface` moves by a
swell, its second parameter block's last two values, and by the height `FluidRippleMap` now holds.
`RenderTargetDesc` and `RenderTargetView` gain `Readers`, and `AccessAfterWithinFrameRead` replaces `kAccessAfterWithinFrameRead`.
A `.smesh` may have wider bounds than its vertices. `math/geometry/3d/OrthonormalBasis.h` is new. `FluidVolume`'s schema
fingerprint changes, so cooked scenes holding one are recooked. No save or wire format changes.

## v157

The waves on a fluid are simulated. `FluidImpulses` (`render/FluidImpulses.h`, new) replaces `FluidRipples`, and its resource holds
the latest pushes rather than rings that spread. `FluidRippleMap` is 32 m and 512 texels across; `FluidRippleClock` and
`FluidRippleExtraction` are new. `DefaultRenderPipeline` gains a member. No save or wire format changes.

## v158

Dynamic bodies cross links. `PhysicsStepSystem` gains a `BodiesAtApertures` and `LinkTraversalSystem::Services`
a pointer to it, so both change size, and so does `BodyDesc`, whose `Opening` is the plane of a
local collision set. `PhysicsWorld` gains `CollectDynamicBodies` and `IsConstrained`. Relocating an entity
composes its `WorldTransform` from its local pose and no longer maps the one last propagated. No save, scene, wire or
cooked format changes.

## v159

The engine keeps and ends what a game makes for a run. `Engine::Services()` (`app/GameServices.h`, new) holds the
game's objects, binds the verbs and queries they answer, and closes them in reverse order after `OnShutdown`; systems with a
`Close` close before them. Console entries registered since `OnStart` and options rows are taken back too, so a game needs no `OnShutdown` for
any of it. A system may declare its order in a static `Order(SystemOrder&)`; `OrderBeforeMovement`, `OrderInsideNetInput`
and `OrderBeforeNavigation` take the `SystemOrder` and replace the helpers that took the schedule. A game module's build
writes its registration list: `app/GeneratedRegistration.h` (new) declares `RegisterGeneratedComponents` and
`DeclareGeneratedVocabulary`. `INetPrefabSpawner` gains `RootComponent` and `ProjectileSystem` `AuthoredOf`, which read what a prefab
is authored with before one is spawned. No save, scene, wire or cooked format changes.

## v160

Content is mounted in order and the later mount is read. `AssetRecord` loses `FilePath` for `Content`, and gains `Mount`,
`StatedId` and `Overrides`. `AssetRegistry` gains mounts. `IAssetStager::LoadStaged` no longer takes a source, and `IAssetSource`,
`FileAssetSource`, `AssetSystem::DefaultSource` and `core/assets/AssetSource.h` are gone; `core/assets/AssetContent.h` and
`core/assets/LooseFile.h` are new. A later entry of `RuntimeConfig::ContentRoots` replaces what an earlier one
holds; it was the other way round. No save, scene, wire or cooked format changes.

## v161

Vehicles cross links with whoever sits in them. `PhysicsWorld::IsConstrained` is now `IsHeld`, which a vehicle's own
wheels do not make true, and `GetLocalReach` is new. `BodySweep` gains `CameOut`, `SeatSystem` a pointer to the
`BodiesAtApertures`, `LinkTraversalSystem::Services` one to the `SeatSystem`. `CarryCharacterThroughLink`
(`movement/LinkTraversal.h`) and `VehicleSpaceToOccupant` (`seat/SeatsThroughLinks.h`) are new. `TriangleSource` gains
the `BodySurface` of what it was read from, and `CollisionShapeCache::BuildMesh` takes the sources. `CrossingPoints`
(`zone/CrossingPoints.h`) and `BodySweep::LocalCentre` are new. No save, scene, wire or cooked format changes.

## v162

**Lines and tethers.** `TetherSession` holds an `Active` tether and two `Leashes`, each a `Tether`; `Yields` is gone, and
`HoldLeash` and `ReleaseLeash` (`movement/HeldMotionStep.h`) are new. `ContactLine` loses `slots` and `slot_spacing` and gains
`leash_speed`; `ContactLineState` has an `Offset` for `Slot` and `Side`. `line.extend` takes an `offset`, `line.retract` no
longer takes `keep_newest`, and `line.stuck` and `line.stuck_point` are gone: a game that throws with several hands decides which.
`ContactLineSegment` gains `Line` and `Offset`, `RetractContactLine` draws one home, and
`RetractKeptContactLines` loses `keepNewest`. Prefabs carrying a contact line must be recooked.

## v163

What is heard has a kind. `PerceptionStimulus` and `Observation` gain `Kind`, a gameplay tag; `PerceptionFrame::Add` takes one;
`perception.stimulus` takes an optional `kind`. No save, scene, wire or cooked format changes.

## v164

The engine no longer links the Vulkan loader; it opens it when graphics start. `sencha::engine` hands out the Vulkan headers
and `VK_NO_PROTOTYPES` instead of `Vulkan::Vulkan`, so a module that called a `vk*` function no longer compiles.
`SENCHA_ENABLE_VULKAN` is gone. `ImmediatePipeline` keeps its interface over the new `ImmediateBytePipeline`;
`graphics/vulkan/BufferlessPass.h` and `graphics/vulkan/ScissorOver.h` are new and `SkyGradientPass` holds one. No save, scene, wire or cooked format changes.

## v165

Sound is mixed by the engine. `AudioService::Play` takes a `std::shared_ptr<const AudioClip>`, which `AudioClipCache::Share`
gives; `VoiceState::Stopped` is gone. `RuntimeAssets::AudioClips` is a pointer, null in a process with nothing to present.
`math/FiniteOr.h` is new. `pan`, which was stored and ignored, is heard, and a mono clip in the
middle is 3 dB quieter on each side than it was. No save, scene, wire or cooked format changes.

## v166

`PlayParams` gains `Pitch` and `Priority`; `AudioService` gains `SetGainAndPan`, `IsHeard` and `kMostSoundsHeard`. Past 64
sounds the least important play unheard, and a full `StealOldest` bus gives up the oldest of its least important sounds.
`RepeatedFailureLog` can wait for several quiet periods before it calls an episode over.
No save, scene, wire or cooked format changes.

## v167

A light carried through a link casts its shadow. `render/LightImageShadow.h`, `render/LightImageCasters.h` and
`render/LightPassage.h` are new. `SpotShadowRequest` and `SpotShadowViewJob` gain `CarriedThrough`, a `LightPassage`, `ShadowFrameStats` gains `LightImages`, `RenderViewFrame` gains
`LightImageShadowRequests`, and `LightImageCandidate` gains `Shadow`. `ShadowResidency::Update` takes the images' requests last,
and `LightImageGrants` is new; `ViewShadowRequests` gains `LightImages` and `FinishFrame`. `CarryLightThroughLink`,
`LightImageExtraction::Gather` and `LightImageSelection::Select` take what shadows need, by default none.
`ShadowDepthPass`, `DefaultRenderPipeline` and `RenderStats` gain members, the last two counters.
`MakeVulkanOffCentrePerspective` is new. `ShadowAtlasAllocator::Reallocate` is new, and
`LinkedViewExtractInputs::MaxShadowedLightImages` a member. `LightGpuTypes.h` gains `LightShadowNearPlane`,
`ShadowFilterTexels` and `SpotShadowFilterReach`, and `GpuLightImage` four accessors, without a change of layout;
`LightSelection.h` gains `CastsLiveShadows`. `ShadowResidency` names its live spot slots `LiveSpotSlotCount`, and
`ViewShadowRequests::Merge` takes the cap on shadowed images. The shader header
`lighting.glsli` changed: it gains the shadow of a light image. No save or wire format changes.

## v168

An orbit camera is righted after a link that tilts world up. `camera/CameraRightingState.h` gains `ViewRighting`, which
follows one view's rig, either a camera hanging from it (`UpdateHanging`) or a `PlacedView` its own system places
(`Update`), and takes the righting time from its caller. It tells a system that eases a lean its own way which lean
at the crossing it is easing and the share left (`EasingFor`, `LeanBeingEased`); `ShareEasedOff` is the share of a
lean the ease has taken off. Such a system hands back the turn it drew last frame (`PlacedView::TurnDrawnLastFrame`),
which a second crossing carries. `CameraRightingState` holds one for the active camera with the player's setting, and
loses `Clear`. No save, scene, wire or cooked format changes.

## v169

Every push constant block fits the 128 bytes Vulkan guarantees. `graphics/vulkan/PushConstantLimit.h` is new and holds
`kGuaranteedPushConstantBytes`; `BufferlessPass::Setup` and `FullscreenPass::Setup` refuse a block over it.
`GridPlane` loses `Subdivisions`, which nothing read. No save, scene, wire or cooked format changes.

## v170

**Data types are annotated structs.** `SENCHA_DATA_TYPE(name, version)` on a struct gives it a schema, a compile step and a
line in the generated registration; `RegisterGeneratedDataTypes` (`app/GeneratedRegistration.h`) is new and a game calls it
from `OnRegisterDataAssetTypes`. `Game::OnUnregisterDataAssetTypes` is gone: the host takes back out whatever the
register hook added. `SENCHA_STEP` is new, and `SENCHA_MIN`, `SENCHA_MAX`, `SENCHA_RANGE`, `SENCHA_UNITS`, `SENCHA_ASSET`,
`SENCHA_DATA_ASSET`, `SENCHA_GAMEPLAY_TAG`, `SENCHA_OPTIONAL` and `SENCHA_INLINE` describe a data type's or record's members;
the component codegen format is 5. `CameraShakeProfile`, `CameraEnvelope`, `PresentationSettingsLayer` and
`DecisionProfile` are such types: `CompileCameraShakeProfile`, `ReadPresentationSettingsLayer`, `PresentationSettingsSchema`,
`ReadDecisionProfile` and `MakeDecisionProfileFields` are gone for `ReadDataType`/`DataTypeSchema`
(`assets/data/DataType.h`), and a decision plan's claim is a `DecisionClaim`. `DataSchemaRegistry::Register` refuses a schema whose record repeats a key. **Shell input.** `InputContextDefinition::IsShell` is
`Shell`, an `InputShellContext`: the shell's Back is always live, its directions and Accept only while it has suspended
play, and `PauseMenu::Navigate` drives the open menu with them. No save, scene, wire or cooked format changes.

## v171

**Sounds have definitions.** `sound.definition` (`audio/SoundDefinition.h`) is a new data type, and `SoundPlayer`
(`audio/SoundPlayer.h`) plays it. `AudioSourceComponent` names one in `sound`; `clip`, `bus` and `pan` are gone, and its scene
key `clip` with them, so a level that places a sound must name a definition and be cooked again. `audio.play` and `audio.loop`
take `sound`, `target` and `point` in place of `clip` and `bus`. `AudioSourceRuntime` holds the `SoundPlayer` and the captions.
`BusName` is gone, and `AudioSystem::Update` takes the frame's blend and wall time. `PlayParams` gains `Replaces`. A full
`StealOldest` bus gives up a silent sound first, and refuses one that starts at gain 0 when all of its sounds can be heard.
`CaptionRuntime` gains `ReleaseCaption`. `CameraShakeFalloff` is now `DistanceFalloff` (`math/DistanceFalloff.h`), unchanged in saved files.
`SplitMix64Unit` and a `std::hash` for `Handle` are new. Every cooked scene holding an `AudioSource` must be cooked again; no
save or wire format changes.

## v172

**A sound has a start and an end.** A `SoundVariation` gains `start` and `end` clips, and `SoundDefinition` gains
`actor_time`; all three may be left out, so sounds already written read as before. `PlayParams` gains `Start` and `End`.
`AudioService` and `SoundPlayer` gain `LetGo`, which plays the end clip, or fades out without one. Ending an `audio.loop`
lease and turning off an `AudioSource` now let go of the sound where they stopped it. `AudioService::SetGainAndPan` is
`SetGainPanAndPitch`. No save, scene, wire or cooked format changes.

## v173

**Buses form a tree.** `EngineAudioBusConfig` and `AudioBus` gain `Parent`, `LowPassHz` and `SliderLabel`, and `AudioBus`
gains `PlayerVolume`; all may be left out of an engine config. `AudioService` gains `SetPlayerVolume`, `GetPlayerVolume`,
`BusSliders`, `SetMuteUnfocused`, `SetWindowFocused` and `GetLowPassHz`. `kUnfilteredHz` moves to the new
`audio/LowPass.h`. `OptionsPage::InstallDefaults` takes the game's volume rows,
which `VolumeRow` makes. `BusSlider` and `EngineConsoleBuiltins::BusVolumeCVar` are new, and so are the settings `audio.mute_unfocused` and
`audio.bus_volume.*`. No save, scene, wire or cooked format changes.

## v174

**A mix can change for a while.** New data type `mix.state` and new `audio/MixState.h`, `MixStateHolds.h` and `MixFader.h`.
`SoundDefinition` gains `HeldMixState` (`mix_state`), which may be left out. `AudioService` gains `SetBusChanges`, taking the
new `BusChange`; `AudioBus` gains `ChangeGain` and `ChangeLowPassHz`; `AudioSourceRuntime` gains `Mix`; `SoundPlayer` gains
`AppendMixStates`. `AudioOperations` provides the new lease `audio.mix`. `SoundDefinition`, `AudioBus`, `AudioSourceRuntime`,
`AudioSystem`, `SoundPlayer`, `AudioOperations` and `RuntimeContent` change size. No save, scene, wire or cooked format changes.

## v175

**A stage is handed the whole asset catalog.** `IAssetStager::LoadStaged` takes a `const AssetCatalog&` in place of
`AssetPathsById`, which is gone; `AssetRegistry`, `AssetSystem` and `DataDocumentStore` give one by `CatalogSnapshot()`
in place of `PathsById()`. `core/assets/AssetRecord.h`, `core/assets/AssetCatalog.h` and `assets/data/DataSourceScope.h` are new.
`AssetRecord` gains `ContentRevision`, `AssetStaging` gains `Sources` and `Catalog`, and `CompiledDataAsset` loses `Sources`.
`AssetRegistry::NoteContentChanged`, `AssetSystem::StageAsync` and `AssetSystem::RecordToRestage` are new.
`DataDefinitionContext::Current` is `Catalog`; `DataAssetLoader` loses `ParsedSourcesHeld` and `ParsedSourceCapacity`.
No save, scene, wire or cooked format changes.

## v176

A pass that draws through one vertex and fragment shader sets them up in one place.
`graphics/vulkan/ShaderPairPipeline.h` is new: the shader pair, the cached pipeline layout over one push block,
and `Build`, which makes a pipeline from a pass's state and attachment formats. `BufferlessPass`, `ParticlePass`,
`ParticleMeshPass`, `LinkedViewSurfacePass`, `UiDrawPass` and `ImmediateBytePipeline` hold one in place of their own
shader, layout and service members. `ImmediatePipelineConfig` names its shaders with one `Name` and takes them as spans,
losing `VertexWordCount`, `VertexName`, `FragmentWordCount` and `FragmentName`. `UiDrawPass` keys its pipelines by
`AttachmentFormatKey`, and `ImmediateBytePipeline` holds the names of its two pipelines. No save, scene, wire or
cooked format changes.

## v177

**A fluid volume changes the mix from inside.** `FluidVolume` gains `SubmergedMix` (`submerged_mix`), a `mix.state`, and
owns its reference to it as other components do. The field may be left out, so scenes already written read unchanged.
No save, wire or cooked format changes.

## v178

**Music.** New data type `music.track`, component `MusicSource` and lease `audio.music`, in the new `audio/MusicTrack.h`,
`MusicSourceComponent.h` and `MusicPlayer.h`. `AssetType::CompressedAudio` is new, with `audio/CompressedClip.h`,
`CompressedClipCache.h` and `assets/audio_clip/CompressedClipAssetLoader.h`. `AudioService` gains `PlayStream`,
`AudioClipCache` and `CompressedClipCache` are both a `ClipCache` (`audio/ClipCache.h`), `AudioSourceRuntime` gains `Music` and `RuntimeAssets` gains `CompressedClips`. `audio/MixStateHolds.h` is gone:
`presentation/DataAssetHolds.h` does the same for any kind of data asset, `HoldDataAsset<MixState>` in place of `HoldMixState`.
An `.ogg` cooks to itself in place of a `.sclip`, so each is cooked again. No save, scene or wire format changes.

## v179

**Hits say what was struck is made of.** `Collider` gains `SurfaceKind` (`surface`), which may be left out, so scenes already
written read unchanged. `BodySurface` gains `Kind` and `BodyDesc` gains `SurfaceKind`; `RaycastHit` and `ShapeSweepHit` gain
`SurfaceKind`, and `BodyContact` gains `FirstSurfaceKind` and `SecondSurfaceKind`. `ProjectileHit::SurfaceKind` is the seventh
`projectile.hit` payload field, and `PhysicsTraceAnswer::SurfaceKind` the sixth of `physics.trace`. `CollisionShapeCache::LoadBlob`
takes the kinds a mesh's triangles index and `LoadZoneCollision` takes a `Logger&`. `MaterialDescription` gains `Surface`.
The cooked `.smap` is version 4: recook levels. No save or wire format changes.

## v180

The lean of a view after a tilted crossing is the lean of any drawn pose. `world/transform/PoseLean.h` is new and
takes these from `camera/CameraRightingState.h`: `ViewLean` as `PoseLean`; `RigCrossing` as `BodyCrossing`, with
`BodyRotationBefore`, `MappingRotation`, `BodyTurn` and `BodyShift`; and `LeanAfterCrossing`, `ShareEasedOff`,
`EaseLean` and `LeanedPose`. `LeanFollower` and `TimedCrossing` are new there: the crossings of one pose and their
easing, which `ViewRighting` held itself; `Ease` answers with an `EasedLean`. `ViewRighting` changes size.
`SerialBefore` moves from `world/relocation/RelocationTurns.h` to `RelocationSerial.h`. Every view is drawn as before,
but where a client is told of two crossings it draws its body past in one frame: the second is carried whole.
No save, scene, wire or cooked format changes.

## v181

The rim of a floor opening catches who falls through links and steers for its edge. `LinkCrossing` gains
`FellThrough`, sent to the owner, so the net protocol is 17. `AdvanceLinkCrossing` takes the wish direction,
`CrossingAction` gains `CatchOnRim` and `ApertureSight` `CanCatchOnRim`, and `RoomOnRimSteeredFor`
(`movement/CharacterRoom.h`) is new. No save, scene or cooked format changes.

## v182

`SpringArm` (`spatial/arm/SpringArm.h`) is new. `interact.use` reaches through one world link: `FindUseCandidate` takes
the world and the local collision sets, `UseCandidate` gains `Through`, and `InteractUseOperations` and
`EngineVocabularyBindings::BindInteraction` take the sets. No save, scene, wire or cooked format changes.

## v183

A carried prop goes through world links. `DrivenPoseConstraintDesc` gains `TargetFollowsThroughLinks`, which
`PhysicsWorld::IsHeld` does not count, and `TeleportBody` starts a followed driven pose afresh.
`BodyCarrySystem::FollowThroughLinks` is new, and `LinkTraversalSystem::Services` gains `Carry`. `CarryReachOf`
(`carry/CarryReach.h`), `LinkPath` and `OtherEnd` (`physics/LinkPath.h`) and `NearestPointInBounds`
(`math/geometry/3d/AabbDistance.h`) are new, and `OtherSide` moves to `zone/WorldPartitionIds.h`. `CarryOperations` and
`EngineVocabularyBindings::BindCarrying` take the `BodyCarrySystem`. No save, scene, wire or cooked format changes.

## v184

**Steps, landings and what a cue happened on.** `SupportState` and `CharacterSupportResult` gain `SurfaceKind`, and
`SupportState` gains `ArrivalSpeed`. `ActorScaleNow` is new in `time/ActorTimeSystem.h`. New components
`Footfalls` and `FootfallState` (`movement/components/Footfalls.h`) are in `MovementComponents`, with `FootfallSystem` and the
World resource `FootfallLog`. `CueOccurrence` gains `SurfaceKind`, `CuePresentationEntry` and
`CuePresentationLibrary::Presentation` gain `BySurface`, and `CuePresenter` takes the World and, if there is one, the
`PhysicsWorld`. `AbilityPresentationSystem` gains `SetPhysics`. What `SupportState` sends is unchanged, but its size is part of
the replication hash, so builds before and after this refuse each other. No save or cooked format changes.

## v185

**A zone's collision, probes and navigation are assets its scene names.** `SmapContents::Collision` is now `Sidecars`, a
`SmapSidecars` of references, and `SmapCollision::BlobPath` is `Shape`. Gone: `ReadSmapFile`, `ReadSmapMetadataFile`,
`ReadZoneProbeFile`, `ReadZoneNavigationFile` and `BuiltinAssetKinds`. `physics/ZoneCollisionLoader.h` is
`ZoneCollision.h`: `AttachZoneCollision` takes the shape's bytes and answers with a `CollisionShapeLease` to hold.
`EncodeProbeVolumeFile` and `DecodeProbeVolumeFile` replace the reader and writer. New: `physics/CollisionFile.h`,
`app/StagedSidecars.h`, `world/serialization/StoredComponentSchema.h` and `RegisterScanOnlyAssetKind`.
`AsyncZoneLoader::BeginLoadScene` takes the `AssetPreloader` in place of a preload, `BeginSceneDependencies` takes the
dependencies, `ZoneSceneRecipe` holds references, and `CancelLoad` drops a load that is running. `BeginLoad` takes no preload, and
`AssetPreload::IsCancelled` is gone.
`ComponentSchemaFingerprint` no longer moves with a field's offset or size.
The cooked `.smap` is version 5 and `.sprobe` 2, and `.scol` has a header: recook levels. `HashedChunkFileFormat::Version` is
`NewestVersion`. No save or wire format changes.

## v186

**What the authority's content presents reaches every machine.** `VerbInvocationSource` gains `RelayToPeers`, and
`VerbDispatcher` gains `SetCosmeticLog`. `CosmeticVerbLog` (`authored/CosmeticVerbLog.h`), `NetCosmeticVerb` and
`NetCosmeticRelay` (`net/`) are new; `Engine` gains `Cosmetics`, `NetStatusSources` gains `Cosmetics`, `NetTrafficKind` gains
`Cosmetic`, and `NetPayloadKind` gains `CosmeticVerb`, so the net protocol is 18. `EffectReactionSystem::Services` gains
`Verbs`, through which it shakes a view. A channel sends a frame's reliable datagrams before its unreliable
ones and gains `ReliableWindowUsed`. `TicksToCover` (`time/SimClock.h`) and `AuthoredElementOf` are new. No save,
scene or cooked format changes.

## v187

**The options menu is laid out in sections.** `OptionsPage` (`app/OptionsPage.h`) becomes `OptionsModel`
(`app/OptionsModel.h`): `RegisterRows` takes the section and, optionally, the cvar to follow, a row is named by its cvar
instead of a position, a slider's value is its number of steps from 0, `Present` returns sections and rows, and
`Rows`, `Describe` and `InstallDefaults` are gone. The rows the engine offers come from
`data/options.sdata`, of the new data type `options.catalog` (`core/console/OptionsCatalog.h`). `Engine::OpenOptions`,
`DescribeOptionsScreen` and `MakeOptionsPage` (`app/OptionsScreen.h`), `PauseMenuModel::Describe` and `UiRow::Group` are
new. `PauseMenu::Page` gains `IsStale`, `OnAction` replaces `Activate`, and `Push` does not keep a page
whose screen does not open. An options document reads `sections`,
`active_section` and `row.key`, and raises `options_set(row.key, value)` in place of `options_activate`. No save, scene,
wire or cooked format changes.

## v188

**A drawn body turns upright after a tilted link.** `WorldTransformHistory` gains `Stance` (the new `DrawnStance`) and
`Lean`, a `PoseLean`, and grows by 28 bytes; it is neither saved nor sent. What a pose is drawn at moves from
`world/transform/TransformHistory.h` to the new `world/transform/PresentationPose.h`: `PresentationPoseOf`,
`PresentationSampleOf`, `PresentationSample`, `PresentationRootOf`, `IsDrawnBeforeTiltingCrossing`,
`ResolvePresentationPose` and `ResolvePresentationPosition`. They give the leaning pose. What aims, places a view or
measures from a body asks `PlacedPoseOf` or `PlacedSampleOf` there instead, or a camera's view leans twice.
`ResolvePlacedPose`, `PoseResolver`, `IsDrawnLeaning` and `LeanOffPlacedPose` are new there, and `ShiftNotYetDrawn` is gone
from the headers. `EndRighting` and `CrossingMappingOf`, `world/transform/PresentationLeans.h`, `PropagateUprightBelow`,
`RunExtractionPhase` (`app/PresentationPhase.h`), `FrameRelocations::Find` and `TimedCrossingOf` are new.
`LeanFollower` holds at most `kMostCrossings`; `QueueCrossing` takes the serial the body is drawn after and answers whether
it had room. `ViewRighting::Refused` counts those it had none for and `CameraRightingState::ReportRefusals` logs them.
`LeanFollower`, `ViewRighting`, `CameraRightingState` and `PropagationOrderCache` change size. `PresentedFrame::Placed` is
the camera's place without its body's lean. No save, scene, wire or cooked format changes.

## v189

**The player's pawn, steering, cameras and streaming are opt-in engine kits.** `pawn/` is new: `PawnKit`
(`AddPawnKit`, `RegisterPawnSystems`, `PawnSettlementSystem`), `PawnSettings` (`pawn.settings`), `PlayerStart`
(the `arrival.start` tag on an `ArrivalPoint`), `PawnOperations` (`pawn.return_to_start`), `PawnStreamingSystem`,
`MovementInputBinding`, `PawnSteeringSystem`, `OrbitSteeringSystem`, `OrbitCameraSystem`, `FirstPersonCameraSystem`
and `AuthoredCameraSystem`. `controller/LocalLookFollowSystem.h` and `NameNetSpawnPrefab` are new. The templates' own
spawn, start, settings, look follow, camera and steering types are gone, and their input action sets with them.
`RegisterPawnSteering` and `RegisterOrbitSteering` give steering a logger (`UnboundSteeringNotice`), and a kit
installed by half stops startup (`PawnKitAdded`, `HasPawnVocabulary`); `FirstPersonCameraSystem` requires
`LocalLookFollowSystem`. `inventory.remove` is a new verb and settles what wore the entry, `equipment.equip` takes a
`definition`, and `decision.*` and
`navigation.order_over` are new queries. The `render.crt.*` settings are registered only for a game that asks, and
level collision is connected when physics is registered, without a game call. Scenes place starts as tagged arrival
points; the templates' `game.settings` gives way to `pawn.settings`. No save, wire or cooked format changes.

## v190

**A mirrored body turns upright after a tilted link too.** `RelocationSerial` gains `LeanTurn`, sent with it, and grows from
4 to 20 bytes, so `kNetProtocolVersion` is 19 and the replication table hash moves. `AdvanceRelocationSerial` writes both.
`FrameRelocation` gains `Root`, the member of its group that comes first.
`FrameRelocations` gains `RecordMirrored`, `Mirrored` and `FindMirrored` for the new `MirroredCrossing`, with
`RecordMirroredCrossing`, a `TimedCrossingOf` for one, and `WasKeptStandingThroughTiltedLink`.
`ReplicationInterpolation::Present` is no longer const. Its `PresentedPose` holds the whole `RelocationSerial` as `Serial`
and gains `FirstOfTrack`.
`IsDrawnBeforeTiltingCrossing` is also true after a correction made such a crossing, until the next capture.
`LeanFollower::QueueCrossing` takes a crossing with the serial of the last. `PresentationLeans` lets a body and its parts
lean together or not at all. No save, scene or cooked format changes.

## v191

**Small verbs a game no longer writes for itself.** `world/EntityDestruction.h` is new: `entity.destroy`
(`EntityDestroyOperations`), `RequestEntityDestroy` and `DestroyRequestedEntities`, run by the frame after the logic
pass and its events, before physics; `PendingEntityDestroys` is a new World resource. `app/BlockingScreen.h` is new: a
screen that holds the game paused through `PauseState::Hold`, which answers a `PauseHoldLease`; `PauseState` is an
`ILifetimeOwner` and changes size. `ShellActionId` and `ShellActionFired` are new in `input/ShellInputActions.h`;
`PauseInputSystem` loses its `BackAction` member. `ConsoleEntity` and `kConsoleSelf` are new in
`app/VocabularyCommands.h`, and the console gains `ability.list` and `attribute.list` (`app/ActorReadoutCommands.h`).
`ability.grant` changes nothing when the ability is already granted under that key. An ability's `invoke` op takes
`on_fail`: `AbilityOpDecl::ContinueOnFail` gives way to `OnFail` (`AbilityOnFail`), `AbilityOp::ContinueOnFail` to
`EndsOnFail`, and `AbilityEndReason::InvokeRefused` is appended; the data warns `refused_after_commit`. Ability
parameters are typed (`AbilityParameterType`, `AbilityParameterDecl::Type` and `DefaultText`); a grant parameter may
carry `Text`; `AbilityGrantEntries::Parameters` answers `AbilityParameterValue`s; a tag condition names tag parameters
(`ParameterAll`, `ParameterNone` on the declaration and the compiled condition). A saved grant parameter is written as
`text` when it is one, and an older save reads as before. The new end reason crosses the wire, so the net protocol is
20. No cooked format changes.

## v192

**A surface's triangles can be clipped to a decal's box.** New: `render/DecalClip.h` (`ClipToDecalBox`, `DecalSurface`,
`DecalBox`, `DecalGeometry`) and `math/geometry/3d/ConvexPolygonClip.h`, the polygon clip under `ClipConvexPolygon` for
any type of corner. Gone, with no replacement: `render/TextureProjectionPolicy.h`. No save, wire, scene or cooked format
changes.

## v193

**A zone's acoustics are cooked and loaded with it.** `AssetType::Acoustics` and the `.sacoustic` file are new, and
`SmapSidecars` and `StagedSidecars` gain `Acoustics`. New headers: `spatial/acoustic/` (`AcousticZone.h`, `AcousticCells.h`,
`SolidSpans.h`, `AcousticZoneFile.h`, and `ZoneAcoustics.h`, whose `AcousticZones` is a World resource),
`assets/cook/AcousticBake.h`, `core/containers/UnionFind.h`, `jobs/ForEachIndex.h`, `math/IsFinite.h` and
`math/geometry/3d/Triangle3d.h`. `BakeBvh` is `TriangleBvh` (`math/spatial/TriangleBvh.h`) and `BakeTriangle` is
`Triangle3d`; the tree gains `AppendCrossings`, `DistanceToNearest`, `AirSegmentOccluded` and `Triangles`. `ProbeHaloZone`
gains `Solids`, `GrownBy` joins `AabbDistance.h`, and `FindTags` resolves a list of tag names. The cooked `.smap` is version 6:
recook levels. `CookedCacheIndex` keeps an entry for each target of a source: `Find` takes the target, `OfSource` gives
them all, and `Entries` is keyed by `CookedEntryKey`. No save or wire format changes.

## v194

**A material can be a decal.** `MaterialAlphaMode` gains `Decal` and `ShaderPassId` gains `ForwardDecal`; `CastsShadow` in
`render/Material.h` answers for both a material's flag and its mode. `StaticMeshComponent` gains `DecalOrder` and grows.
`RenderQueueItem` gains `DecalOrder` and `DrawWith`, which sets its material, pass and pipeline together. `RenderQueue::Add`
takes the place of `AddOpaque` and `AddTransparent` and puts an item in its list by its pass, and `Sort` takes the place of
`SortOpaque`; the queue gains `Decals` and `ClearDecals`, and `SortedOpaque` and `SortedDecals` take the place of
`OpaqueOrder` and `OpaqueRuns`: each answers a `SortedMeshLayer`, a layer's `MeshLayer`, items, order and runs together.
`MeshForwardPass::DrawOpaqueThenDecals` takes a view's queues in place of `DrawOpaque`, which took one, and `Draw` takes
several too. `kTransparentPipelineCount` and `TransparentPipelineIndex` are
`kOverOpaquePipelineCount` and `OverOpaquePipelineIndex`. `OverlayDepthBias` is in
`graphics/vulkan/DepthState.h`, `DrawsDecals` in `render/RenderLight.h`. `ScratchTag::DecalInstanceData`,
`RenderFrameHealth::DecalsDropped` and `RenderStats::DecalsDropped` are new, and the render capture's schema is 18.
`render/ViewScratchNeeds.h` is new and holds `ScratchNeedsOf`, which was in `LinkedViewRenderFeature.h`, `BlendedScratchNeed`
and `DecalsThatFit`; `MeshLayerPipelineState`, `MaterialComposite` and `CompositeOf` are new in
`render/pass/MeshForwardPass.h`. The shader constant `MATERIAL_BLEND`, a bool, is `MATERIAL_COMPOSITE`, an int with a
value for each way a colour meets what is under it. A material shader that writes through `MeshOutput` must be compiled
again: its glow is scaled by alpha when its material is a decal.
A `.smat` may say `"alpha_mode": "decal"`, which an older engine refuses to load, and a scene's `StaticMesh` may carry
`decal_order`, 0 when it is not there. No save, wire or cooked mesh format changes.

## v195

**Each character stores which way is down for it, and nothing falls by it yet.** `GravityFrame` (`world/GravityFrame.h`)
is new, in `WorldComponents` and among what `CharacterMovement` owes, so every character grows by 16 bytes. With it come
`GravityOf(world, entity)`, `GravityIn`, `SetGravityFrame`, `CanonicalGravityFrame`, `FallsAsTheWorldDoes`, `SameFrameBytes`,
`Gravity::Down`,
`MakeGravityFrameSerializer`, and the query `entity.gravity` (`world/GravityQueries.h`, `EngineVocabularyBindings::BindGravity`).
It is replicated and predicted, so `kNetProtocolVersion` is 21 and the replication table hash moves.
An entity record also says which components it introduces, and leaves out their runs at the default:
`ReplicationIntroduces`, `ReplicationStageDefaults` and `ReplicationSnapRunsToWire` are new, `ReplicatedComponent::WireDefault`
and `ReplicatedList::ElementDefault` are snapped to the wire's precision and mixed into the table hash, and `ReplicationSnapshotWire` gains `IntroducesBits`,
`SeesOwnerFieldsBits` and `ComponentIntroducedBits`.
`ReplicationInterpolation` stages it with the pose and the serial, together as `PoseCompanions`: a `PresentedPose` holds
them as `With`, `Intercepts` is new, and `CommitCompanions` and `TryAuthoritativeCompanions` take the place of
`InterceptsSerial`, `CommitSerial` and `TryAuthoritativeSerial`. A replicated float that is not finite refuses its snapshot, so the authority does not publish the component it is in:
`ReplicationSnapToWire` answers whether every float was finite, and `ReplicationChangeStore::NotFinite` and
`ReplicationRuntime::ReportNotFinite` are new. A default that is not finite is `ReplicationLayoutError::NotFiniteDefault`. A save or a scene
without it reads as the world's gravity.

## v196

**Attributes have limits and thresholds, and settle once a tick.** `AttributeRegistry` gains `AttributeBounds`,
`SetBounds`, `Bounds`, `BoundOrder`, `BoundsAnother`, `SetThresholds`, `Thresholds` and `WatchesThresholds`, and
`AttributeDef` gains `Bounds` and `Thresholds`. `AttributeDeclaration` gains `MinAttribute`, `MaxAttribute` and
`Thresholds`, read from the optional `min_attribute`, `max_attribute` and `thresholds` (type version unchanged), and
`DeclareAttributeLimits` is the second pass after `DeclareAttributes`. `ClampAttributeSet` is new in
`attributes/AttributeResolve.h`, and the clamps now hold Base as well as Current within range and bounds. New:
`effects/AttributeSettle.h` (`AttributeCrossing`, `SettleAttributes`, `RetryAttributeCrossing`),
`logic/AttributeCrossed.h` (the engine event `attribute.crossed`) and `RefusedNanAttributeWrites` in
`effects/EffectSystem.h`. `AttributeResolveSystem` and `EffectLifetimeSystem` run on the authority only, and
`EffectRestoreSystem` (`effects/EffectRestoreSystem.h`) now puts a loaded entity's kept effects back, before the
resolve, in place of `EffectLifetimeSystem`. No save, wire, scene or cooked format changes; the net protocol is
unchanged.

## v197

**A loaded mesh keeps its triangles in main memory.** New: `assets/static_mesh/MeshTriangles.h` (`MeshTriangles`,
`CopiedTriangles`, `FacingPointQuery`, `FacingPoint`), `math/spatial/BoundsTree.h`, the tree that was inside `TriangleBvh`,
and `render/static_mesh/StaticMeshCVars.h`. `StaticMeshCache` gains `Triangles`, `ReloadCount` and
`SetMaxKeptTriangleBytes`, and changes size with `StaticMeshEntry`; `CreateFromData` and `Adopt` take the triangles to
keep, none unless given, and `ReloadInPlace` takes them always. `StaticMeshAssetLoader` stages a `StagedStaticMesh` in
place of a `MeshGeometry`. `BoundsInSurfaceSpace` joins `render/DecalClip.h`, and `CentroidOf` and `FacesDirection` join
`math/geometry/3d/Triangle3d.h`.

`MeshInstanceData` moves from `render/pass/MeshForwardPass.h` to `render/MeshInstanceData.h`, and `MeshViewUniforms` with
its shadow blocks to `render/MeshViewUniforms.h`; `graphics/vulkan/MeshViewUniforms.h` is
`graphics/vulkan/MeshViewUpload.h`. No save, wire, scene or cooked format changes.

## v198

**A character knows the friction of what it stands on.** `SupportState` and `CharacterSupportResult` gain
`SurfaceFriction`, `MovementLayerCondition` and `BoundMovementLayerCondition` gain `SurfaceFrictionAtMost`, and
`MovementResolveContext` gains `SurfaceFriction`. It is replicated to the character's owner, so `kNetProtocolVersion` is
22 and the replication table hash moves. A `movement.profile` layer may say `surface_friction_at_most`, which an older
engine refuses to load. No save, scene or cooked format changes.

## v199

**The cook's two mesh steps can be called on their own.** `AppendMeshSection` joins `assets/static_mesh/MeshGeometry.h`,
and `WeldIdenticalVertices` joins `assets/cook/MeshCook.h`. Nothing that was there changes, and no save, wire, scene or
cooked format does.

## v200

**The acoustics of attached zones can be asked how sound gets about.** `AcousticQuery`, `AcousticWalk` and `AcousticWay`
join `spatial/acoustic/`. `LoadedAcousticZone` gains `Ways` and `Joins`. `AcousticZones` can no longer be copied or moved,
its `Put` takes the zone's docks and so does `AttachZoneAcoustics`, and it gains `All` and `Version`. `AcousticZone.h`
gains `FindNearestAir`, and `ApertureFrame.h` gains `AperturePoint`, `NearestPointInAperture` and `ApertureFromBehind`. No
save, wire, scene or cooked format changes.

**What is in the way of a sound muffles it.** `AudioService::SetGainPanAndPitch` becomes `Set`, which takes a
`VoiceSettings`, now in `audio/AudioVoice.h`, and `PlayParams` gains `LowPassHz`. `SoundPlayer` changes size, and its
`IsInReach` is also false for a sound too well shut off to hear. `spatial/acoustic/AcousticQuery.h` gains
`DirectionHeard`, and `MixArrivals` weighs an arrival from within a metre less in `Toward`. No save, wire, scene or
cooked format changes.

## v201

**A character stands, falls and walks along its own up.** `GravityOf(world)` is `WorldGravityOf(world)`, and `GravityOf`
takes an entity. `LocomotionStepInput` holds `Intent` by value, its wish rotated out of the character's gravity frame
into world space (`movement/IntentInWorld.h`), and `Fall` is the character's own, so a mode's step compiles and reads as
it did; `MovementIntent::WishDir` itself is in the frame. `LocomotionOutput::UpAxis` and `MotionRequest::UpAxis` are zero
until set: a mode that says no up gets the character's own, and one of another length is made unit (`RunLocomotionStep`,
`UnitUpOr`). New: `UpOf` and `UnitRotationOf` in `world/GravityFrame.h`, `ShortestTurnFromUp` and `CapsuleReachAlong` in
headers of their names under `math/geometry/3d/`, `CharacterMoverConfig::Up` and `CharacterMover::StandAlong`.
`CharacterHasRoomAt` takes the capsule's up before its centre. `ZoneCrossingRow` and `DockCrossingOptions` gain
`CapsuleUp`, and `WorldPartitionRuntime::SetFocusCapsule` takes an up. `SetGravityFrame` takes a `GravityFrameCause`, kept
in `world/GravityFrameChanges.h`; the verb `entity.gravity.set` (`world/GravityVerbs.h`) and the cvar `gravity.debug.draw`
(`debug/GravityFrameLines.h`) are new, `EntityGravityAnswer` gains `Changed`, and `EngineVocabularyBindings::BindGravity`
takes the verb dispatcher. `DebugLineDrawing` (`debug/DebugLineDrawing.h`) is new, held by `ResolvedLinksSystem` and
`LinkTraversalSystem`. No save, wire or cooked format changes.

## v202

**What stands in a doorway muffles it.** New: the `SoundBlocker` component (`spatial/acoustic/SoundBlocker.h`, scene
chunk `SBLK`), `SoundBlockerSystem`, `MeasureBlockers` and `ecs/EntityOrderedMerge.h`. `AcousticLoss` moves to a header of
its own. `AcousticWay` gains `Rectangle` and `BlockedLoss`, `WaysWithin` numbers rectangles from what it is given,
`AcousticZones` gains `Block`, `BlockedRectangles` and `BlockingVersion`, and `AcousticTurn` gains `Rectangle`. `PhysicsQueries`
gains `RaycastBody`. No save, wire or cooked format changes, and a scene without a `SoundBlocker` is written as before.

## v203

**A cooked world is an asset.** `AssetType::World` is new. `zone/CookedWorldFile.h` is new: a world cooks to a `.swmap`,
read through the mounted content like a scene. `ZoneHeader::CookedSceneRef` and `WorldPartitionManifest::CookedWorldSceneRef`
are `AssetRef`s where they were path strings, and both types lose `operator==`. `CookedAssetOf` is new in
`world/LevelReference.h`. `LoadedLevel` changes size: it holds a world scene's light probes, which load now. `ZoneProbeResidency`
is `PartitionProbeResidency`, and `ProbeVolumeSet::AddVolumes` returns nothing: a volume that finds no slot waits. The cooked
manifest `.cooked/worlds/<name>.sworld.json` is no longer written or read, so every world is cooked again. Authored
`.sworld` files, saves and the wire do not change.

## v204

**Enemy content that does not fit is reported by name.** `DescribeSelectionTrace` takes the table, so it can name what it
describes, and `SelectionConsideration` gains `Reads`. `DecisionRecord` leaves `logic/decision/DecisionAgentSystem.h`;
`DecisionAgents::Describe` is how a game reads it. An option whose ability its agent is not granted is ruled out before
`OptionChosen`, so a game cannot grant it there. An option whose start is refused is ruled out for a while, and has
`OptionEnded` called only if it had run. New: `AbilityRequestRefusals` (a World resource, `abilities/AbilityRequestRefusals.h`),
`IsAbilityGranted`, `JoinText` (`core/text/JoinText.h`), and `CandidateEvaluator::Fits` is public. A data file that does not
load is always named in its error. No save, wire or cooked
format changes.

## v205

**A placed door parts the air where it stands.** `AcousticBakeInput` and `ProbeHaloZone` gain `Partings`, and
`AcousticBakeResult` gains `PartingsLeftOut`. `BlockedRectangle` gains `From`, `To` and `Along`, how far past its
`Frame` the blocker stands, and `AcousticZones::Block` takes that. `StandingBlocker` gains `Strongest`, `AlongSum` and
`Along()`, and its `Covered` counts all it covers. No save, wire, scene or cooked format changes; a level with a
`SoundBlocker` in it bakes its acoustics again.

## v206

**What is inside a sensor is remembered while its zone sleeps.** `SensorOverlaps` gains `SuspendIf` and
`AnnouncedPairs` and loses `ForgetOccurrencesIf`. A zone that leaves physics suspends its pairs where it forgot them: what
is still inside when the zone wakes, or when the sensor's own zone comes back after it unloaded, publishes Stay and not a
second Enter. `ResponsesSystem` changes size. No save, wire, scene or cooked format changes.

## v207

**The room the listener is in rings.** `AudioBus` settings gain `Rings`. New: `audio/RoomSound.h`, `audio/ListenerRoom.h`,
`spatial/acoustic/AcousticSurroundings.h` and the cvar `audio.room_strength`. `AudioService` gains `HasRoom`, `SetRoom`,
`GetRoom` and `SetRoomStrength`; `PlayParams`, `VoiceSettings` and `SoundPlacement` gain `RoomShare`; `SoundPlayer` changes
size. `kHighsHz` moves to `audio/LowPass.h`. `BuildProbeRayTable` is `EvenDirections` in
`math/geometry/3d/EvenDirections.h`. No save, wire or cooked format changes.

## v208

**A mix state can make its buses waver, as sounds do under water.** `MixChange` gains `WaverSemitones` (`"waver"`),
`BusChange` and `AudioBus` gain `Pitch`, and `MixFader` keeps the time that has passed. No save, wire or cooked format
changes; a mix state without `waver` is as it was.

## v209

**Decals keep their order across the queues of a view.** `MeshForwardPass::DrawOpaqueThenDecals` draws the decals of all
its queues by `DecalOrder`, where it drew each queue's in turn; a view of one queue, as the game's is, draws as before.
New: `OrderDecalsOfQueues`, `PartOfRunWithin` and `DecalStretch` in `render/RenderQueue.h`, `render/TakesDecals.h`, and
`graphics/UndrawnDecalLog.h`, through which `Renderer` logs lost decals and counts them into `RenderStats` in place of
`MeshRenderFeature`. `DecalBox` compares equal. `Renderer`, `MeshForwardPass` and `MeshRenderFeature` change size. No
save, wire, scene or cooked format changes.

## v210

**A fluid's surface is always cut into squares.** `FluidVolume::SurfaceCell` of 0 no longer leaves the surface whole: like any
value under 0.1 it is cut into squares of 0.1 m, with the warning `fluid.surface.cell`. Lights without a shadow light the
surface at the squares' corners. No type changes size, and no save, wire or cooked format changes.

## v211

**Content says what each surface does to sound.** New: the data type `acoustic.materials` and the World resource
`AcousticMaterials` (`spatial/acoustic/AcousticMaterials.h`). `SolidLoss` is gone, and `SolidLossDecibels` and
`AcousticQuery::Ask` take the materials. `AcousticSurvey::Step` and `ListenerRoom::Follow` take them too, and
`AcousticSurroundings` gains `Absorbs`, `AbsorbsHighs` and `EchoAbsorbs`. `TriangleBvhHit` gains `Triangle`, and of two
triangles met in one place that face the same way the first counts. New: `gameplay_tags/TagRows.h`. A `cue.presentation`
with a `by_surface` row that one above it always answers before is refused. No save, wire, scene or cooked format changes.
A project without the asset sounds as it did, but for halls over 26 m from wall to wall on average: their highs ring a
little longer.

## v212

**A designer can overrule how a place sounds.** New: the components `AcousticRoom` and `AcousticEdge`, and
`AcousticVolumes`, which `AcousticZones` gains as `Volumes`. `AcousticQuery::Ask` takes from every arrival what the edges
between the two take, so a Direct one can have a loss. `ListenerRoom::Follow` returns the placed room where there is one, and
returns a room only when it differs from the last it returned. `RoomSound` gains `==`, and `audio/RoomSound.h` has
`kLongestEchoSeconds`. New in `physics/CollisionShape.h`: `CollisionShapeHolds` and `CollisionShapeVolume`. Scenes gain the
chunks `ACRM` and `ACED`. No save, wire or cooked format changes otherwise, and a level without either component sounds as
it did.

## v213

**The CPU puts probe volumes in order of precedence.** `VolumePrecedence` (`render/VolumePrecedence.h`) is new.
`ProbeVolumeSet::AppendActive` appends a view's volumes in that order, and a shader takes the first that covers a point, so
anything else that calls `RenderLightSet::AddProbeVolume` must add in that order too. `GpuProbeVolume` keeps its size and
loses the priority, volume and index it carried: `BiasPriority`, `UvwMinVolume` and `UvwMaxStableIndex` are now `Bias`,
`UvwMin` and `UvwMax`. `MakeGpuProbeVolume` takes only the grid and the slot. No save, wire, scene or cooked format changes.

## v214

**A component's id is found in a fixed table.** `ComponentIdTable` (`ecs/ComponentIdTable.h`) takes the place of `World`'s hash
map from type to id, and `World::GetComponentIdByType` and `IsRegistered` are inline, so `World` changes size. `ResourceStore`
hashes each type once. Agents released from a hold together decide at once, as before, and then each at its own time
again. `DecisionRunSettings::PlaceRuns` becomes `PlaceWork`: a tick starts place
runs until they have done that much work, which `CandidateRunResult::Weighed` counts, so a game that set four runs drops
the setting or names the work it allows. The `backstop` measure now runs with the measures that cast rays, and `crowding` with
the arithmetic ones unless its bearing is by route. No save, wire or cooked format changes.

## v215

**The player hears through world links.** `AcousticZones::JoinLinks` joins zones through links as it does through docks, and
`AcousticLinkSystem` (`spatial/acoustic/AcousticLinkSystem.h`), which every host runs before the simulation, hands it the
active ones. `AcousticWay` gains `Mapping`, `AcousticRoute` `PassesLink`, and `AcousticTurn` `ContinuesFrom` and
`LinkExitNormal`. `AcousticQuery::Ask` can return Around arrivals beside a Direct one, and `MixArrivals` measures from the
nearest arrival, which can be nearer than the straight line. When the listener, or what plays a sound, moves over 3 m in
one frame, the sound is heard as it is there at once. `math/geometry/3d/ApertureFrame.h` has `CarriedAperture`, and
`zone/WorldTopologyCook.h` `AuthoredApertureFrame`. No save, wire, scene or cooked format changes. A level without links
sounds as it did.

## v216

**Characters hear round and through what is in the way.** The hearing pass asks `AcousticQuery` how far off a stimulus
seems, and hears it when that is within its radius times the ear's sensitivity. In the open, and where nothing was cooked
with acoustics, that is what it was. Behind a wall characters hear less than they did, and through a world link more.
`PerceptionSystem::LastHearingStats` and `HearingStats` replace `LastStimuli` and `LastHeard`. New: `SeemsAsFarAs` in
`spatial/acoustic/AcousticLoss.h` and `AcousticQuery.h`, `AcousticZones::MetresToLink`, `EarPosition` in
`perception/HearingSensor.h`, and how far to walk as a last argument of `AcousticWalk::StandAt` and `AcousticQuery::StandAt`.
No save, wire, scene or cooked format changes.

## v217

**Placed colliders that never move are walls to sound.** They are once a level is cooked again. The bake takes their
shapes, not their meshes. New: `AppendShapeTriangles` (`physics/CollisionShapeTriangles.h`), which was navigation's own,
and `AppendSolid` in `assets/cook/StaticCollisionGeometry.h`. No save, wire, scene or cooked format changes.

## v218

**A sensor reports that something left, however it left.** What was inside and is gone when the sensor can next check
publishes Exit: it left while the zone slept, its own zone unloaded, it was destroyed, it was carried through a portal, or a
load did not bring it back. Such an Exit's activator is a dead entity, or none. `SensorOverlaps` loses `AnnouncedPairs` and
`ForgetSeedsIf` and gains `Heard`, `ResumeIf` and `DiscardObservationsIf`; `RestoredBodies` gains
`LocalSpawn`, and a level change is `BodiesRestored` only once the restored body being spawned has landed, also when the
participant had none before. `LevelChange` gains `UnderWay`, `AsyncZoneLoader` gains `IsLoadingAny` and `LoadedLevel`
gains `SettleMissingOccupants`. The saved `occupied` list keeps its layout and version, and now also names a sensor
whose occupant will not be back, with an occupant id of 0. No other save, wire, scene or cooked format changes.

## v219

**A room can be given a reflection volume.** New: the component `ReflectionVolume` (`RFVL`), which `RenderComponents`
registers after `IrradianceVolume`, and `ReflectionCaptureSchedule` and `HashReflectedContent`, which decide when its
picture is taken. Nothing shows one yet. No save, wire or cooked format changes, and no scene changes without the component.

## v220

**Tables and places are fed by authored queries alone.** `selection.table` loses `inputs`, and a consideration names a
`query`; `DecisionAgents::RegisterInput`, `DecisionInput`, `DecisionMoment`, `SelectionSource` and `SelectionContext`'s
inputs are gone. A `candidates.evaluation` slot names the `query` that fills it; `RegisterSlot`, `DecisionSlotQuery` and
the slots filled by name are gone. A game declares its facts with `SENCHA_QUERY` and names them in its content.
`DecisionAgents::Services` loses `Physics`. New queries: fifteen `decision.*`, and `attribute.fraction`
(`attributes/AttributeQueries.h`). `CandidatePoint` moves to `spatial/candidates/CandidatePoint.h` and may be answered by a
query. The `navigation.*` queries answer for the latest order given, even before navigation has taken it up. The two
authored forms change with no conversion, and both are cooked again; no save or wire format changes.

## v221

**A sensor can be told what to sense by gameplay tag.** `physics/components/SensorFilter.h` is new, and
`PhysicsComponents` registers it. `gameplay_tags/EntityMatch.h` gains `EntityHoldsTag`. No save, wire or cooked format
changes, and a scene without the component is as it was.

## v222

**A player faces the way their start is turned.** `PlayerStartPosition` is `PlayerStartPlace`, which returns a
`Transform3f`: the start's place, or the default facing the identity. `controller/Aim.h` gains `FaceYaw`.
`ParticipantBodySpawns` changes size: a body it spawns fresh stands upright, turned as its request's `Root` is about
world up, aim and body both, so a tilted start still stands a player upright; a restored one keeps the aim it was saved
with. `pawn.return_to_start` turns the character to the start's facing. No save, wire, scene or cooked format changes.

## v223

**Places take parameters, the way abilities do.** A `candidates.evaluation` may declare `parameters`, and
`DecisionOptionPlan::PositionParameters` (`position_parameters`) gives them values. `AbilityParameterDecl`,
`AbilityParameterType` and `AbilityGrantParameter` become `AuthoredParameter`, `AuthoredParameterType` and
`AuthoredParameterValue` (`authored/AuthoredParameters.h`); a given number is now a `std::optional<double>`, and `Path` is
`AbilityParameterPath`. `ParseAbilityGrantParameters` and `AbilityGrantParametersSchema` become `CheckAndReadAuthoredData`
and `AuthoredParameterValuesField`, and `CheckDataTypeValue` becomes `CheckAuthoredData`. New: `SENCHA_STABLE_KEY`,
`SENCHA_DECLARED_KEY` (`DataReferenceConstraints::KeyDeclaredElsewhere`), `DataSchema::NumbersNameParameters` and
`DataParameterName`. `CompositionDetail::IsUnder` becomes `DataPathIsUnder`. `CandidatePrepareContext` gains
`GenerationAttempts`: a grid of more points than that no longer compiles. A score of weight 0, here or in a selection
table, is left out where it was refused. No save, wire, scene or cooked format changes.

## v224

**A saved grant whose ability was deleted is dropped.** A requested grant (`"kind": "request"`) whose ability nothing
defines and no mounted content root has is left out when it loads, with a warning; an authored grant is kept as it was.
`world/identity/PersistableRef.h` gains `EntityNameForLog`, which the physics bindings kept to themselves as `NameForLog`.
No save, wire, scene or cooked format changes.

## v225

**An enemy may list tactics.** `DecisionProfile` gains `Name`, `Tactics` (`DecisionTacticUse`) and `SwitchMargin`, and its
`table` may be left out: it chooses from one or the other. New asset type `decision.tactic` (`DecisionTactic`), and
`DecisionRule`, a selection table's consideration read into a record. What an option does moves out of
`DecisionOptionPlan` into `DecisionAction`, held as `Action`, which also has `Tags`; the file's keys stay where they were.
`DecisionHooks::OptionEnded` and `OptionChosen` are given a `DecisionOption` (its name and tags) in place of the name, and
`DecisionAgents::OptionName` is `OptionAt`. New: `DataFieldSchema::OpenMembers`, `CheckAndFillAuthoredParameters`,
`CompileSelectionConsideration` and `MakeSelectionConsiderationField`. A key that `selection.table` or
`candidates.evaluation` does not know is now an error, where it was ignored; a query's or operation's own arguments are
checked as before. A selection table's score of weight 0 is checked with the rest when the table binds, so it needs its
curve. No save, wire or scene format changes.

## v226

**A character looks, aims, faces and crosses a doorway along its own up.** A link still leaves which way that is as it
was. `LookOrientation`'s yaw and pitch are measured in the entity's gravity frame, as `MovementIntent::WishDir` is, so a
system that turns either into a direction of its own asks `AimOf`, or `FrameToWorld` in `world/GravityFrame.h`. That header gains `GravityFrameOf`, `FrameToWorld`,
`WorldToFrame`, `TurnInFrame`, `StandingRotation`, `StandingYaw`, `TurnsNothing`, `UpOf(world, entity)`,
`GravityFrameAt` and `SetGravityAndTurnBody`, which turns the body with its gravity; `SetGravityFrame` still leaves the
body as it lies. `IntentInWorld` applies a frame turned only about up. A system that makes a wish in world axes takes it
through `WorldToFrame`. A navigation executor still steers in the World.

`PoseMappingAbout` takes the up it keeps. `YawAboutWorldUp` is `YawOfRotation`, and `KeepsOwnUp` joins `RigidMapping.h`.
`FrameRelocation` and `BodyCrossing` gain `Up`, which has no default. `FrameRelocation::AimRotation` and
`RelocationTurnRecord::AimRotation` are `AimTurnInFrame` and `RelocationTurns::AimRotations` is `AimTurnsInFrame`, all in
the entity's own frame; `RigidRelocation` and `RelocationFrame` hold the World's. `OrbitBoom` and `LeanedBoom` take the
frame. `PawnOperations` takes the simulation clock, and `ReturnToStart` its invocation. `NavAgentFailure` gains
`NotAlongWorldUp`. `ArrivalPointPlace` and `ParticipantBodySpawnRequest` gain `Frame`, and `PlayerStartPlace` returns
the whole `ArrivalPointPlace`. `FaceYaw` and a fresh body's turn are about the entity's own up,
and `ParticipantBodySpawns::PrepareBody` takes a `SpawnedParticipantBody`, whose `Facing` the pawn kit turns the aim to. `AimFacingSystem` keeps
its query and changes size.

A player's body starts in its start's frame whatever its prefab authors. For anyone whose frame is the identity every
value is what it was. No save, scene or cooked format changes. The wire's bytes and their layout do not either: a turned
character's yaw, pitch and turns are the same numbers read in its own axes.

## v227

**An enemy may have states.** `DecisionProfile` gains `States` (`DecisionState`, `DecisionExit`), `Start` and
`FromAnyState`, and chooses from one of its states, its `Tactics` and its `Table`; `DecisionTacticUse` moves to
`logic/decision/DecisionState.h`. `DecisionAgent` changes size: it gains `State` and `StateSeconds`, neither of them saved.
New query `decision.state_seconds`. `SENCHA_UNITS` may stand on a query, for its answer (`AuthoredQueryDefinition::Result`).
`logic/selection/SelectionEvaluator.h` is `SelectionRun.h`, and `SelectionEvaluator::Evaluate` is `SelectionRun`, which
weighs an option when asked of it and chooses among a `SelectionGroup`; `WholeTable` is the group of every option.
`SelectionMode` gains `First`, and `DescribeSelectionTrace` takes a group. No save, wire, scene or cooked format changes.

## v228

**A material's textures can be asked for.** `MaterialCache::TexturesHeldBy` is new, and Kyusu starts a decal in its
picture's proportions with it. No save, wire, scene or cooked format changes.

## v229

**A room's picture is taken.** The view block grows to 8064 bytes: `RenderLightSet` and `MeshViewUniforms` gain
`ReflectionVolumes`, and `EngineGraphicsConfig::ScratchViewFloorBytes` is 72 KiB. The reflection cubes are binding 3 of the
lighting set, and the uncompared shadow maps of profiling builds move to 4 and 5.

`DefaultRenderPipeline` gains `ExtractReflections` and `InvalidateReflections` and changes size, as do `RenderStats` and
`AssetSystem`, which gains `ReloadCount`. `ZonePlacement` gains `ZoneHeldIn`, `RenderExtractionSystem` `ExtractStill`,
`ShadowResidency` `RenderedSpotSlotOf` and `RenderedPointSlotOf` (`RenderedShadowSlot`), and `PresentationPose.h` `StandsStill`.
`ReflectionCaptureFeature`, `ReflectionCaptureExtraction` and `FitsBesideMainView` are new. `MakeLinkedViewScopeDesc` and
`MakeLinkedViewPassContext` are `MakeSceneViewScopeDesc` and `MakeSceneViewPassContext` in `SceneViewScope.h`, and
`kProbeVolumeEdgeMargin` is `kVolumeEdgeMargin`. New: the cvar `render.reflections.faces_per_frame`, the command
`render.reflections.invalidate`, the debug view `reflections`, a GPU scope, a CPU scope and three counters.
No save, wire, scene or cooked format changes. Render captures are schema 19.

## v230

**Play can leave marks on surfaces.** `DecalMarks` is a World resource on a machine that presents, with `DecalMarkDefinition`
(the data type `decal.mark`) and `LeaveDecalMark` beside it in `render/decal_marks/`. `RenderQueueItem::Mark`,
`RenderExtractCaches::Marks`, `EmitMarkPieces`, `CpuScope::DecalMarks` and three counts in `RenderStats` draw and measure them, and
the constructor of `MeshRenderFeature` takes the marks' buffers last. `RenderExtractionSystem` lost the `Extract` that took each cache on its own;
the one that takes `RenderExtractCaches` is left. `CachedQuery::In` takes a const World where the query only reads.
`SectionsByMaterial.h`, `SectionsThatTakeDecals`, `ClipMeshToDecalBox` and `MovedByPhysics` came to the engine from Kyusu.
`RegisterLiveLimit` and `LogReachedLimits` were the particle system's own. `CornersOf` in `AabbCorners.h` lists a box's corners. No save, wire, scene or cooked format changes; `decal.mark` is a new kind of
data asset. Render captures are schema 20.

## v231

**A link may carry gravity.** `WorldLink` and `ResolvedLink` gain `Gravity`, a `LinkGravity`: `Preserved`, which is the
default and what a file without it means, leaves which way is down for a character as it was; `Carried` takes it through the
link's mapping. A character that goes through one keeps its look, its wish and its velocity in its own axes, and nothing it sees
turns.

`RigidRelocation` gains `GravityCarriedBy`, a `GravityFrameCause`: a relocation given it turns each member's gravity frame and
the body with it, and is given neither `PoseMapping` nor `AimRotation`. `RelocationFrame::AimRotation` is gone. A rule that turns
something measured in its owner's own gravity frame asks `RelocationFrame::TurnsOf(member)`, which answers a `TurnsInFrame` worked
out before any rule ran. `world/GravityFrame.h` gains `CarriedGravityFrame`, and `RigidMapping.h` `SameUp`, `NeedsRighting` and
`MappingTurnedBy`. `ApertureFrame.h` gains `ApertureMappingKeepsWorldUp`.

`ResolvedLink::MinimumExitRise` is `ExitRise`, zero for a link that carries gravity: `ExitRiseOf(link)`, beside `WorldLink`
with `HelpsOutOfAFloor(link)`.

`BodyCrossing::Up` is `NeedsRighting`, a bool with no default. `RelocationTurnRecord` gains `NeedsRighting` and `RelocationTurns`
the same as `NeedsRightingBits`, which takes the ring to 300 bytes. `TurnAt` is `TurnRecordAt` and returns the whole record, and
`WasKeptStandingThroughTiltedLink` is `NeedsRighting`. `FrameRelocations` gains `CurrentTick`. `OrbitCameraState` gains
`FrameLastFollowed` and `FrameBeforeLastRelocation`, and `DrawnOrbitFrame` says which its angles are measured in.

A gravity frame stored from here on is put on a world axis from 0.25 degrees off it (`kFrameTiltSnapCosine`), where it was
0.256. A scene and a save load as before; a scene that holds a link is cooked again. Net protocol 23: an owner is told after which of its
relocations what is drawn of its body needs righting.

## v232

**Moving bodies touch through a link.** `KeyedAperture` gains `Exit`, an `ApertureExit`, which `LinkTraversalSystem`
fills in. `BodyInOpening` (`physics/BodyInOpening.h`) is new, and `PhysicsWorld` gains `SetBodiesInOpenings`, which
`BodiesAtApertures::BeforeStep` calls, and `LinkContactCount`. `ContactEvent::EstimatedImpulse` of a contact through a
link is the impulse the solver applied. No save, scene, wire or cooked format changes.

## v233

**Characters and queries meet the half of a body that is through a link.** `PhysicsWorld` gains `BodyCameThrough`,
which `BodiesAtApertures::CameOutOf` calls, and `LinkImageCount`; what `SetBodiesInOpenings` is told now stands until it
is told again. `RaycastHit` gains `SticksOutOf`, which `CarryReachOf` reads, and changes size. A character is stopped
by that half, stands on it and pushes it, a query strikes it, and a query passes the half behind the near wall, which
it struck before. No save, scene, wire or cooked format changes.

## v234

**A cue can leave a mark.** The cosmetic verb `decal.place` (`DecalMarkOperations`, `render/decal_marks/DecalMarkVerbs.h`) is
new, bound by `EngineVocabularyBindings::BindDecalMarks` on a machine that presents. `LeaveDecalMark` takes the path of a
`decal.mark` rather than its definition, `DecalMarkAnswer` gains `NotAMark` and an `EnumSchema`, and `RegisterDecalMarks`
returns the marks.

A relayed verb no longer waits for an entity no other machine will ever be told of: `NetVerbNames` gains `WillBeNamed`,
`NetEncodeCosmeticVerb` takes the `VerbDefinition` rather than its name, and `IsReplicated` in `ReplicationSnapshot.h` is the
one rule for it. `SENCHA_OMIT_UNREPLICATED` (`DataReferenceConstraints::OmitUnreplicated`) marks an argument that is
left out for such an entity; a verb that names one in any other argument is not sent. `IsFinite` takes a `Vec2d`. No save, wire, scene or cooked format changes.

## v235

**A body that moves into a character strikes it by mass.** The two exchange momentum, where the character was carried
along at the body's speed before. `CharacterController` gains `Mass` and `PushStrength` (`mass`, `push_strength`), and
`CharacterMoverConfig` gains `PushStrength`. `CharacterMoveRequest` gains `TimeScale`. `CharacterMoverPool::Step` takes a
`CharacterTime`, which holds the seconds it took before and that scale. `PhysicsWorld` gains `CharacterBlows`, a list of
`CharacterBlow` (`physics/PhysicsContacts.h`). A scene that names neither field has the
values the mover used before. The schema fingerprint of `CharacterController` changes, so cooked scenes that hold one
are cooked again. No save, scene or wire format changes.

## v236

**A game mounts a content root by reading one file.** `.cooked/manifest.sidx` lists every asset of the root, and the cook
writes it (`docs/assets/architecture.md`, "The content manifest"). `MountContentRoot(root, assets)` is called as before, returns
a `ContentMountResult`, and mounts nothing from a root that has no manifest: a test that mounts files nobody cooked calls
`RefreshContentManifest` first. Opening a project in Kyusu, or cooking it, writes the file; nothing is baked again.

`ScanContentRoot`, `RegisterCookedContent`, `MountCookedFile`, `ScanAssetsDirectory`, `RegisterCookedAssets` and
`RegisterImportedAssets` are gone, and `ImportAssetsOnDemand` takes no registry. `AssetRegistry::RegisterOrVerify` is
`RegisterOrUpdate`, which brings a held record up to date where it refused one. `RegisterAssetFile` moved to
`assets/cook/AssetFiles.h`, `kCookedCacheDirName` to `core/assets/ContentFolder.h`,
and `IsHiddenContentFolder` is inside `VisitContentFiles`, the one walk over a root's files.

`AssetRecord` lost `Version` and gains `Data`, a data asset's type and whether it is abstract. `PeekDataAssetSubtype` and
`PeekDataAssetEnvelope` are gone: ask the record, or `ReadDataAssetHeader` of a text. `AssetKindRegistration` gains `Reads`, the
format versions this build reads, which `RegisterAssetKind` takes from the loader's `kReads`. `RegisterScanOnlyAssetKind` is
`RegisterListedAssetKind` and takes them too. `RuntimeAssets` gains `Logging`. No save, wire, scene or cooked asset format changes.

## v237

**A pose can be asked for by the simulation, with or without a window.** `AnimPoseConsumer` is
`AnimDrawnPoseConsumer`, posed where the machine draws, beside the new `AnimSimulatedPoseConsumer`, posed on every machine.
`AnimPosePool::Slot` holds two `AnimTickPoses`, `Simulated` and `WithPresentation`, in place of `Current`, `Previous`,
`Tick` and their flags, and `Drawn()` is the one to show. `EvaluateAnimPose` is `EvaluateSimulatedPose` and
`EvaluatePresentationPose`; a rig's presentation layers compose after every other, wherever it lists them, in the new
`AnimPresentationPoseSystem`. `AnimRigRequiredParts` is `ComposedFor`, `AnimRigComposition` gains `Plays`, and
`ShouldRunAnimationLogic` is gone, with the `presentsPose` that the gather, select and content systems were given, and
`AnimationHost::PresentsPose` is `MachineDraws`.
A skinned mesh is culled by its pose: `SkinnedMeshCache::CreateFromData` takes the skeleton's data, `Adopt` takes joint
boxes, `StraddlingMeshTable::Build` takes `RenderExtractCaches`, `MatchSkinnedPose` is in
`render/extract/SkinnedMeshPose.h`, and `PosedWorldBounds` is gone. `MarkSurroundings` gains `Skeletons`. No save, wire, scene or cooked format changes.

## v238

**Characters are in each other's way.** They stop, slide along each other and can stand on each other, where they passed
through before: `kCharacterCollision` meets the `Character` channel. `CharacterMover` gains `SetAside`, which the pool
sets for one that is seated. `CharacterMoverPool::Drive` moves only what `IsSimulatedHere`, so on a
client another player is where the authority says and no longer held where they appeared. They meet through a link too:
`CharacterMoverPool` gains `Watch`, which `LinkTraversalSystem` gives the apertures (`WatchApertures`, before
`WatchBodies`), `CharacterMover` gains `StandAtOpening`, and `KeyedAperture` is in `physics/BodyInOpening.h`. A
game that wants characters to pass through each other gives them a profile that does not meet `Character`. No save, scene,
wire or cooked format changes.

## v239

**Particles leave marks.** `ParticleCollisionDefinition` gains `ContactMark`, `ParticleSettings` `MaxContactMarks`,
`ParticleUpdateStats` and `RenderStats` a count of them and of those refused, and `ParticleRuntime` `ContactMarks`.
`ParticleSources` gains `Marks` and `Materials`. `ParticleDraw::ContactEffect` is now `Contact`, for it draws for both.

**Some marks give way to others.** `DecalMarkPriority` is new, a member of `DecalMarkRequest` and `DecalMarkPlace`, and
`LeaveDecalMark` also takes the handle of a `decal.mark`. An effect may name a `contact_mark`; those saved before load as they
did. No save, wire, scene or cooked format changes. The render capture's schema is 21.

## v240

**A body can be made of parts, and a shot names the one it struck.** `PhysicsWorld` gains `AddBodyOfParts` and
`PlaceBodyOfParts` (`physics/BodyParts.h`), `SetCollisionFilter`, which changes what a living body meets, and
`PairFilterCount`. A character moves and is sensed by its body's filter. `RaycastHit` and `ShapeSweepHit` gain `Region` and
`OnStaticBody`. `IsLevelGeometry(world, entity)` is `StruckLevel(world, hit)`, asked of the body struck: one that moves is
not the level whatever its entity carries.

`physics.trace`, `physics.overlap` and `physics.clear_path` take an optional `profile`, `physics.trace` answers `region`, and
the engine declares the profiles `Shot` and `Sight`, so content that declares either name with another filter is reported and
keeps the engine's. `PhysicsQueryOperations::Trace`, `Overlap` and `ClearPath` take it last, with a default. An authored method
may take any id whose vocabulary registers names. No save, wire, scene or cooked format changes.

## v241

**One evaluator reads every authored value and answers every condition.** `AuthoredEvaluator`
(`authored/AuthoredEvaluator.h`) takes the place of what `VerbSequenceRunner` and `AbilityPass` each had.
`CompiledSequenceValue`, `CompiledSequenceCondition`, `AbilityValue` and `AbilityCondition` are `CompiledAuthoredValue` and
`CompiledAuthoredCondition`, `AbilityCompare` is `AuthoredCompare`, and `AbilityDefinition` gains `Inputs`, the list its
values and conditions read by index. `AuthoredQueryStatus` gains `NotYetKnown`. `CompileAuthoredConstant` takes a placed
entity. `UnwrappedField` and `AuthoredElementOf` are `UnwrapDataField`, in `core/metadata/DataSchema.h`, and
`SequencePortFits` is `AuthoredFieldTakes` of a `SequencePortField`. A response's conditions gain `value` with a comparison,
`all`, `any` and `not`, and an ability's gain `compare`. Content that reads means what it did, but for two things: `not` of
a query that could not be asked no longer passes, and an ability's activation reads its actor's real `time.scale` and has no
phase or pulse where it read zero. What does not read is reported as before and no longer lets more run: a condition was
dropped and is now one that never passes, a binding with a member it does not have, or one that does not read, answers
nothing, a `require` takes only its own members, and a command fails in its turn. No save, wire, scene or cooked format
changes.

## v242

**What a link does to who goes through it is asked in one place.** `StancePast` (`movement/StancePastLink.h`) says which way is
down for somebody past a link and where they look, and `RelocationThrough` (`zone/CrossingAdmission.h`) what the link does to
whatever goes through it, its gravity included. The rule of a link that tilts who arrives is `LinkRule::ArrivesTilted`, with the others.

**A shot falls the way whoever fired it falls.** A `GravityFrame` is no longer only on characters: `InheritGravityFrame` gives a
copy to what something launches and `EnsureGravityFrameForTilt` one to what a relocation takes the gravity of, both only where up
is not the World's. A relocation given `GravityCarriedBy` may therefore add a component to its root. No save, wire, scene or
cooked format changes: `GravityFrame` was already saved and sent, for any entity that has one.

## v243

**Verb relays are gone, and an engine event is an annotated struct.** `VerbRelay`, `VerbRelaySystem`,
`VerbRelayBindingStore`, `VerbRelayAuthoring` and their serializer are removed: a relay's one binding is a response,
`ResponsesSystem::Deliver` of a declared event in place of `VerbRelaySystem::Activate`. `AssetType::Script` is removed and
its number, 7, is not given out again; `AssetTypeFromNumber` reads a stored one.

`SENCHA_EVENT_INSTIGATOR` names the field of an event that is who is responsible, an event's members take `SENCHA_TOOLTIP`,
and `DeclareAuthoredEvent<E>` declares one in a scope already held. The functions that declared the engine's events by hand
are gone, `DeclareCounterVocabulary` and `DeclareInteractUseVocabulary` among them. `AttributeCrossed::Fell` is `Direction`,
a `ThresholdDirection`. The sensor events are structs in `logic/SensorEvents.h`. `kAuthoredEventName<E>` is an event's name,
in place of a constant for each, such as `kAttributeCrossedEvent`. The names, fields and choices content uses
are as they were; `counter.changed` states the range its value always had.

A cooked level that places `verb_relay` is refused, for it carries a component the engine does not have; nothing in the
templates or in Loss Function does. A content manifest that lists a kind no asset has is refused too. No save, wire or
cooked format changes.

## v244

**An edited collider reaches its body.** Writing a `Collider`, a `RigidBody` or a scale on an entity that has a body acts
on the next tick: the body is changed, or made again with a new `PhysicsBodyId`. A character follows its
`CharacterController.Profile`. `RigidBodyBinding` gains `SyncBodies` and `HeldPartitions`, and `PhysicsStepSystem`
`SyncBodiesBetweenTicks`, which a client runs before it replays its pawn. `Collider` and `RigidBody` compare with `==`.
A game that wrote one of these and relied on nothing happening will see it happen. No save, wire, scene or cooked format changes.

## v245

**The cook left the engine library.** What was under `assets/cook/` and `assets/hotreload/`, with
`zone/WorldTopologyCook.h` and `zone/WorldLinkValidation.h`, is in `sencha_cook` (`sencha::cook`), under the same include
paths. A tool that includes one links that library; `sencha::testing` brings it to a game's tests. `SENCHA_ENABLE_COOK` is
no longer defined for anything, and an engine built without the cook has the ABI of one built with it.

`RuntimeContent::SourceReload` is gone: a host that wants edited sources reloaded registers `SourceReloadSystem`, and
`Application::Run` takes a function that is given the engine before the game sees it. `CookConvexHullTriangles` is
`ConvexHullTriangles`, in `physics/CollisionShapeBuild.h` beside `BuildTriangleMeshBlob`, and
`navigation/tooling/NavMeshSnapshot.h` is `navigation/NavMeshSnapshot.h`. No save, wire, scene or cooked format changes.

## v246

**How long ago an agent did something is the engine's to say.** `DecisionAgent` gains `SinceTactics`, a `TacticClocks` that
times the last tactic with each of its `tags`, and rules read it with the new queries `decision.seconds_since_tactic {tag}`
and `decision.running_tactic {tag}`. A game that kept a timer of its own for a rest between attacks can drop it. A relocated
agent keeps its clocks.

An agent holds a claim for as long as the option it covers runs. It let go when it chose another, even if that one then
found nowhere to go and the first ran on, so a second agent could take the place. `DecisionAgent` loses `ClaimOption`;
`ClaimBoard` gains `CanTake` and `MoveTo`.

`CompileAuthoredQueryCall` takes the World's `GameplayTagRegistry`, so a selection table, a candidate slot and a candidate
measure can ask a query about a tag, written `{ "tag": "<name>" }` as a verb's argument is. All three refused one before.
`CompileAuthoredTag` (`authored/AuthoredTag.h`) resolves it for them and for verbs.

`line.retract` and `RetractKeptContactLines` also draw home a kept line its thrower let go of while it was still in the
air. No save, wire, scene or cooked format changes.

## v247

**A room's picture is blurred for the roughness of what will show it.** Each reflection cube has seven levels
(`kReflectionCubeLevels`), and `RenderDebugView` gains `ReflectionBlur`. `LightBindings::GetReflectionCubesImage` is
`GetReflectionCubes` and returns the handle. `VulkanImageService` takes a mip chain for a cube array, `RecordMipChain` is
public, and `GetPartView` gives a view of one level of some layers, which `LightBindings` kept for the point shadow cubes
itself. No save, wire, scene or cooked format changes.

## v248

**An event is announced once, and whoever listens hears it.** `AuthoredEventDispatcher::Announce(entity, event,
{.Cause, .HappenedAt})` replaces both `AuthoredEventDispatcher::Publish` and `ResponsesSystem::Deliver`; a producer that
called both calls it once. It returns an `AuthoredEventReceipt`: `Outcome` in place of `Publish`'s bool, `Admitted` in place
of `Deliver`'s count. `Compose` makes an announcement nobody hears, `AnnounceAtEach` one at several entities, and `Receive`
offers a system each announcement as it is made. What nobody listens for is neither encoded nor queued, and says `Unheard`.
A subscription hears what is announced after it was made, and no longer what was already waiting.

Producers take an `AuthoredEventDispatcher` where they took a `ResponsesSystem`: `JointBreakSystem`, `BodyCarrySystem`,
`ContactLineSystem`, `ProjectileSystem`, `LinkTraversalSystem`, `InteractUseOperations`, `AnnounceAttributeCrossings` and
`EngineVocabularyBindings::BindInteraction`. `DeliverLinkCrossed` is `AnnounceLinkCrossed`. Those that run on a client
announce there too; responses still run on the authority alone.

`RegisterResponsesSystem` takes a `ResponsesSystem::Services`. Sensor events and `SensorInteractions` are in
`logic/SensorEventSystem.h`, registered with `RegisterSensorEventSystem`. `ResponsesSystem::Counters` has `Offered` in place
of `Delivered`, and no `Encoded` (`AuthoredEventDispatcher::EncodedCount`), `InvalidPayloads` or `SensorOverflows`.

A response binding may say where it listens, with `from`, and its sequence reads a `source` port. Bindings written
before mean what they did; an engine older than this refuses one that says `from`. The port `source` hides a
payload field of that name, as `self` always did, and a binding to such an event is now reported.

An event that was only published before, such as `counter.changed` at its holder, now reaches a response at that entity. One
announced once per entity to reach many bindings is announced once, and those bindings say `"from": "anywhere"`.

**A load over a component the entity has replaces it.** `OnRemove` runs for the value that was there, where it was
forgotten and what it held was kept for good. `SceneSerializationContext` gains `Rows`, which a batch importer sets to
`LoadedRow::Unwritten` for a row it made without a value, and `TypedComponentSerializer::Place` takes the context. No
save, wire or cooked format changes.

## v249

**Part of a fluid's surface can turn solid and back.** The verb `fluid.solidify` names a prefab whose root carries the new
`FluidSolid` and a `Collider`. The engine keeps where it is solid in a new saved and replicated component,
`FluidSolidTile`, on spawns of that prefab (`docs/physics/fluid-volumes.md`, "Solid patches"). `PhysicsStepSystem` gives them
their collision. `ReplicateSpawnedPrefab`, `AssetSystem::IdOf` and `AuthoredPrefabRoot` are what projectiles did for
themselves. `CollisionShapeLease` moved to its own header. The replication table's hash changes, so a build refuses an older
peer. Nothing already saved or cooked changes.

## v250

**`selection.table` is not an asset any more.** A profile chooses among states or one list of tactics: `DecisionProfile`
loses `Table`, `Options`, `PlanFor` and `AddOption`, `DecisionOptionPlan` is gone, and `Name` is required. A file that
names a `table` is refused when it loads. `SelectionTableData.h`, `SelectionTableBinding`, `CompileSelectionTableDesc` and
`MakeSelectionTableSchema` go with it.

A `SelectionGroup` alone says how its options are chosen among: `SelectionTableDesc` and `SelectionTable` lose the mode, the
switch margin, the band width and the interrupt, and `WholeTable` is gone. `SelectionRun` takes no `World`. A state may
`choose` `near_best`, with a `band_width`, as a table could with `pick_from_band`. Only `best` takes a `switch_margin`.

An edit of a tactic's file that changes its ability or claim stops an agent running it at its next decision. It went on
with the old one until it next chose another. No save, wire, scene or cooked format changes.

## v251

**A hold says how it stands, and ends with its holder in one place.** `SENCHA_LEASE_STANDING` replaces
`SENCHA_LEASE_HOLDS`: a lease answers `LeaseStanding` (held, completed or failed) where it answered a bool, and
`VerbDispatcher::StandingOf(world, lease, owner)` replaces `LeaseHolds`. The dispatcher keeps every hold it accepted
(`HeldLeases`) and `ReleaseAbandoned` lets go of those whose holder has ended, at the start of each fixed tick. The sweeps
providers had are gone: `AudioOperations::Sweep`, `ClaimBoard::Prune`, and `RetireHeldEffects`, which is now
`DropExpiredEffects` and takes no World. `ClaimBoard`'s other calls take none either. A game that holds something
without a verb lets go of it itself.

**A scene can be made by a verb.** `scene.spawn_hold` and `scene.spawn` (`SceneSpawnOperations`, `HeldSceneSpawns`), bound by
`EngineVocabularyBindings::BindSceneSpawns`, and the events `scene.spawned` and `scene.spawn_failed`. `GainedSpawnRequest`
holds `New`, `AskedAtEntity` and `Replicated`, `GainedMemberSpawns` takes the event dispatcher, and `RequestGainedSpawn` asks
for one. The console commands `scene.spawn` and `scene.despawn` are `spawn` and `despawn`.

`joint.motor_hold` drives a joint over its own motor, so `JointOperations` and `BindJoints` take a `JointBinding` they may
change. `sensor.occupants` counts what is in a sensor. A query may answer an `AuthoredQueryAnswer<T>`, which can say that
the answer is not known yet. `NavAgentSystem::SetEvents` lets an agent announce `navigation.arrived` and
`navigation.failed`, and `NavAgentRequest` keeps `Ended` and `Failure`. A loaded order has no id until the follower takes
it up, so `ComponentTraits<NavAgentRequest>` is gone, and `ReadLatestNavigation`, `IsTakenUp` and `NextOrderId` are new. `IsReplicated` moved from
`net/ReplicationSnapshot.h` to `net/NetReplicationComponents.h`.

A save gains optional keys on what a zone gained (`new`, `asked_at_entity`, `replicated`) and on a navigation order (`ended`,
`failure`). Older saves load as they are, but for a solid fluid tile saved at v249 or v250, which comes back solid but unnamed: other
machines do not see it, and a later `fluid.solidify` does not count it. An older build ignores the keys. No wire or cooked
format changes.

## v252

**A character is struck where its pose is.** An `anatomy` (`anatomy/AnatomyData.h`, `docs/gameplay/anatomy.md`) is a new data
asset that says what parts a character has. `animation.rig` gains an optional `anatomy`, `AnimRigData` `AnatomyPath` and
`AnimBoundRig` `Anatomy`. `PosedHitBodySystem` and the component `PosedHitBody` keep the parts, and hosts publish
`AnatomyBindings`. A character whose rig names no anatomy is struck on its capsule as before.

`HitRegionResolver` gains `RegionStruck`, which takes a `HitStrike`. A game's gun should ask it, where it called `Resolve`
with two metres added: that misses the region a part names. **It also has to ask as a shot**: `kShotQuery` as the query's
`Collision`, or the `Shot` profile for `physics.trace`. A ray on the default filter still strikes the capsule first and
names no part.

`PhysicsWorld::SetCollisionFilter` on a character's capsule no longer lets shots through a character that has an anatomy,
since its parts are struck instead. A `CharacterController::Profile` that does not meet `Shot` does, on both.

`AssetStaging`, `DataAssetCompileResult` and `DataDefinitionStaging` gain `OptionalDependencies`, what an asset loads
without (`docs/assets/pipeline.md`, "Without a dependency"). A compile that fills none in works as before.
`AssetSystem::LoadFailure` gains `Sources`, what the failed attempt read, and `AssetSystem` gains `WhatCouldMend`.
`CollisionShapeDistance` joins `physics/CollisionShape.h`, and `ImmediatePipeline` loses `MaxScratchVerticesPerSubmit`: a
submission with no room for all of it draws what fits.

`physics.debug.draw` draws every body (`debug/PhysicsBodyLines.h`), from `CollectBodyPrimitives` (`physics/BodyPrimitives.h`).
`WireCircle` and the wire shapes are in `math/geometry/3d/WireShapes.h`, `SkeletonJointNames` in `anim/SkeletonJointNames.h`,
and `ZoneResidencyChange` gains `LeavesPhysics`. `JsonValue` gains `TextOr`, and `NearestAtOrAbove`
(`world/transform/NearestAbove.h`) finds what an entity hangs from. No save, wire, scene or existing cooked format changes.

## v253

**Every authored list of steps has one form.** A response's commands are `LogicStepDesc` and compile into a
`CompiledLogicSteps` table, in place of `SequenceCommandDesc` and `CompiledSequenceCommand`. Each kind of step is one
`LogicStepKind`, listed by `LogicStepKinds()`. `SequenceValueDesc`, `SequenceConditionDesc` and what goes with them are
`AuthoredValueDesc`, `AuthoredConditionDesc` and `AuthoredArgumentDesc` in `authored/`, compiled by `AuthoredValueCompiler`.
`VerbSequenceEnvironment` holds a `LogicStepEnvironment`, and `SequenceOutcome` a `LogicFlowOutcome` in place of its counts.

**The `logic.graph` asset** is read, checked and compiled (`LogicGraphDesc`, `MeasureLogicGraph`, `CompileLogicGraph`);
nothing runs one yet. `AuthoredEventDispatcher::AnnounceAuthored` announces an event authored data names, and
`logic.signalled` is the one a `signal` step announces. A command may branch on why it was refused, with `on_refused`;
responses written before mean what they did, and one holds at most 4,096 commands (`kMostTableSteps`). A graph's slot names
a component by its identity, and a graph does not compile when the World has no such component. No save, wire or cooked
format changes.

## v254

**Aiming at a target is the engine's.** A new component, `TargetAim`, says how fast a deciding entity turns its look, how
far it leads, how far off it is at first, the projectile it aims for and the tag that holds its look
(`docs/gameplay/target-aim.md`). A game registers its system with `RegisterTargetAim`, after `RegisterPhysics`, and orders
its own decision system before `TargetAimSystem`.

New: `ThrowAngleTo`, `AimAlong`, `StepAim` and `NavAbilityCrossingOf`. `MotionPredictionShape` gains `Up`,
and `decision.predicted_position` follows its target along the target's own ground. No save, wire or cooked format changes.

## v255

**Particles fall the way what gives them off falls.** Each state of particles has a `GravityFrame`, a member of that
name: in `ParticleEmitterFrame` for an emitter's own, in `ParticleLinkedState` past a link, and in `ParticleSpawnRequest` to
start with. `ParticleEmitterView` names it, and `upright` and `flat` quads go by it. A request with no normal faces its up.
`GravityFramePast` (`zone/CrossingAdmission.h`) says what a link leaves of a gravity frame, and `PresentationSample` gains
`BeforeLatestJump`. A drawn pose keeps the up its root had before the crossing it is blended over: `WorldTransformHistory` gains
`CrossingRootUpBefore` (12 bytes), `PoseCarry` and `RelocationFrame` gain `RootUpBefore`, and `RootUpBeforeCrossing` answers.

**A cosmetic verb can be told which way things fall.** `VerbInvocation` and `VerbInvocationSource` gain `GravityFrame`, for when it
is not the way the producer falls, and `CueOccurrence` and `AbilityCueEntry` gain the same. `ParticleOperations::Emit` takes the
invocation. No save, scene or cooked format changes, and what is sent stays the same: an `AbilityCueEntry` goes without its `GravityFrame`. The log's size in memory is a part of the replication
table's hash, though, so a build refuses an older peer.

## v256

**Logic graphs run.** The components `LogicGraph` and `EntitySlots`, run by `LogicGraphSystem` on the authority, with
`graph.waiting` and `graph.history` on the console. A response's `from` and its conditions may name an entity slot.

**Whoever answers an event says whether it would.** `AuthoredEventDispatcher::Availability(source, event)` asks every receiver
and returns an `AuthoredEventAvailability`, in place of `ResponsesSystem::Availability` and `ResponseAvailability`.
`Receive` takes the call that judges beside the one that takes, and `Compose` is no longer public. `FindUseCandidate`,
`InteractUseOperations` and `BindInteraction` take the dispatcher and no `ResponsesSystem`.

**A holder's leases are a range of keys.** `LeaseKeys` gives the owners one holder may hold under, and
`VerbDispatcher::LeasesUnder` and `ReleaseLeases` answer for the range. An ability no longer keeps its own list:
`AbilityHeldLease`, `kAbilityRecordLeaseCapacity` and `AbilityRecord`'s `Leases` and `LeaseCount` are gone, and
`AbilityLeaseOwner` is `AbilityLeaseKeys`.

**An editor lends a module's components to what the engine loads.** `Engine::SceneSerializers()` can be written to, and
`LentComponentSerializers` (`world/serialization/`) takes a module's serializers back, for `Engine` as for the editors.

`OrderBeforeCommandsAreApplied` and `OrderAfterCommandsAreRun` are the declared places of a system that runs commands.
`BoundedRing::Push` takes its value, and `ListPool.h` gains `HeldList`. A save
gains the `sencha.entity_slots` component of an entity that has it. No wire or cooked format changes.

## v257

**What a graph and a response were doing is saved.** A `LogicGraph` saves where it stands (`LogicGraphSnapshot`,
`LogicGraphProgress`), and `Responses` what waits and what is cooling (`ResponseMemory`), so both go on after a load, after
their zone unloads and comes home, and after an edit in the editor. `ResponsesSystem` keeps its queue and its cooldowns in
that memory, and is no longer copyable.

`IComponentSerializer::SavedFormFromRowAlone` is given the row, so that a component can answer for one entity and not for
its type. `SnapshotOf` takes the `VerbDispatcher` and `LogicGraphProgress` keeps a pointer to it, so that a save asks each hold how it
stands. `World::EnsureResource<T>` finds a resource or adds it. `JsonWholeNumber<T>` reads a whole number that fits, or
none. Older saves load, and what they do not say starts afresh; an older build ignores the new keys. No wire or
cooked format changes.

## v258

**What is solid of a fluid's surface is drawn.** A prefab that `fluid.solidify` takes may carry a `StaticMesh`, whose mesh
`FluidSolidMeshSystem` replaces with the slab the tile collides as, and waves turn back at it. `FluidRippleSurface` gains
`IsSolid`. `StaticMeshCache::Create` and `UploadMeshGeometryToGpu` take where the mesh's buffers live, device memory unless
told.

**A material shader can use the built-in lighting.** `standard_lighting.glsli` is new among the shader includes: a shader
fills in a `LitSurface` and calls `StandardLighting`. No save, wire or cooked format changes.

## v259

**Lit surfaces and fluids in a reflection volume reflect the picture of their room.** The SDK installs
`reflection_sampling.glsli`, with which a game's own material shader does the same (`ReflectRoom`, `RoomReflectance`), and
`ReflectionVolume` is on Kyusu's create list. A shader that calls `StandardLighting` reflects too, and has to
include `reflection_sampling.glsli`, after `probe_sampling.glsli`.

A material with no ORM texture is as metallic as its `metallic_factor` says. It was never metallic before, whatever the
factor, which is 0 unless a material sets it.

A finished picture goes into its slot in the frame after its last face, as a job of its own: `ReflectionCaptureJob::FillsSlot`
takes the place of `CompletesThePicture`, and `ConfirmJobDone` that of `ConfirmFacesDrawn`. `CubeOf` and
`ReflectionCaptureExtraction::AppendPictured` take a `ViewDrawn`: whether the view is drawn before that job or after it.

The mesh pass draws a view with `RenderLightSet::NeedsReflectionPipelines` by pipelines of their own.
`MeshLayerPipelineState` takes a `MeshDrawVariant` where it took whether items are drawn in part. No save, wire, scene or cooked
format changes.

## v260

**A client is told what lasts.** Network protocol 24. The authority names lasting facts (`NetFactPublisher`), and a client
keeps the latest of each (`NetFactStore`), whenever it joined. Two things are told so: a cosmetic lease that is held,
which a client holds as well (`PresentedHolds`, `NetHeldVerbPresenter`), and where a logic graph stands, so that a client can
answer questions about it. `Engine::LastingFacts()` reaches both ends.

**A cosmetic lease names what it is on.** One with an `EntityId` argument needs `SENCHA_TARGET` on it, and its provider
an `AuthoredWorld()`, or the generator refuses it. `ParticleRuntime::Release` takes the World as well. `NetSession::Send`
and `NetChannelSet::Send` take whose share of the reliable window a message comes out of (`NetReliableUse`).

`NetVerbNames` is `NetWireNames`, with `Find` for a placed entity, in `net/NetAuthoredValue.h` with `NetWriteAuthoredValue`
and `NetReadAuthoredValue`. `NetVerbEncode` and `NetVerbDecode` are `NetEncodeResult` and `NetDecodeResult`, which tell too long
(`OverLimit`) from what never travels, and an entity that is not here (`Absent`) from a tag this build lacks (`Unknown`). An ability's
sustained presentation is held through `PresentedHolds`, so `kAbilityMaxPhasePresents`, `kAbilityMaxSustainedPresentations`,
`kAbilityNotSustained` and `SustainedPhase` are gone. No save or cooked format changes.

## v261

**A client follows the bodies the host simulates.** In a session a dynamic body is the host's: `SharedBodies`
(`app/SharedBodies.h`) marks it to be sent, and on a client it is kinematic and goes where it is told (`IsFollowedHere`,
`MotionHere`, `physics/BodyFollowing.h`). Before, each machine simulated its own copy and nothing compared them.
`BodyDesc` gains `IsFollowed`, `PhysicsWorld` the same question of a body, and `CollectDynamicBodies` is
`CollectLooseBodies`. A client makes no joint to a followed body and no vehicle of one. `BodyCarry` is sent, as which body
and not how (`BodyCarryWire`), and `CarriedPairs` is new. Net protocol 25. No save, scene or
cooked format changes.

## v262

**What an agent's group is doing is asked of the engine.** `DecisionAllies` is a World resource each decision pass writes,
read through `AlliesOf`, `SecondsSinceGroupSaw` and `AllyNearestTarget`, and by content through the `decision.allies.*`
queries and `decision.arrived`. `DecisionProfile` gains `ally_radius`: a game's own profile that inlines it and has a field
of that name drops its own. `HasArrived` says whether an agent stands where it was going.

A decision state may have an empty list of tactics. `DecisionRunStats` gains `AlliesLeftOut`. `DecisionHooks::Prepare` and
`Bound`, `DecisionAgents::GroupMembers` and `HasBound`, and both `CollectGroupMembersWithin` are gone; a fact a decision
needs is a query. No save, wire or cooked format changes.

## v263

**The edge of a solid patch can be uneven.** `FluidSolid` gains the optional `unevenness`, which is 0 unless authored. A
scene that holds one is cooked again. No save or wire format changes.

## v264

**A fluid mirrors what is on screen first,** and its room's picture where the mirrored ray meets nothing there.
`RenderPhase::Mirrored` comes between `MainColor` and `Blended`, so the values after it move, and `GpuScope` gains
`PhaseMirrored`. A material shader may bring a second fragment stage that draws what its surfaces mirror
(`MaterialShaderDesc::MirroredFragmentSpirv`), which the SDK's new `scene_reflection.glsli` reads. `SceneReads` gains `Mirrored`,
which registration sets, and `FrameContext` gains `MirroredBindless`.

`RenderViewFrame` gains `MirrorsSceneOnScreen`, off by default: a host that fills its own view sets it to get the search, and
registers `MirroredMeshRenderFeature`, without which its water mirrors the ambient light alone. A view without perspective is
never searched. `ScratchTag` gains `MirroredViewUniforms` and `MirroredInstanceData`, so
`ImmediateVertices` and the values after it move. `MeshDrawVariant::RoomReflections` is now `Reflections`, a `ReflectionSource`,
and `kRoomReflectionVariantCount` is gone.

In the shader includes `REFLECTS_ROOMS`, a bool, is now `REFLECTION_SOURCE`, one of three: a game's shader that tested
`REFLECTS_ROOMS` now tests `REFLECTION_SOURCE == REFLECTS_ROOMS`. `render.reflections.on_screen` turns the search off. A render capture is
of schema 22. No save, wire, scene or cooked format changes.

## v265

**What an effect falls by is told to every machine.** `AbilityCueEntry::GravityFrame` is a `GravityFrame` and no longer
optional. `AppendAbilityCue` and `AppendSourcedCue` take it as an argument, and assert that the entry holds none.
`AbilityRecord` gains `LastGravityFrame`, the actor's at its latest pulse, and `PhaseGravityFrame`, the actor's as it entered a
phase that presents something. The codecs of `AbilityCueLog` and `ActiveAbilities` send these as lists, so both take a
`ReplicationImage`. `CosmeticVerbRecord` and `NetCosmeticVerb` gain `GravityFrame`, and `CosmeticVerbLog::Record` and `NetEncodeCosmeticVerb` take it.

`VerbDispatcher::SetAuthority` is now `SetWorld`: the dispatcher also reads there which way a cosmetic verb's effect falls.
`VerbInvocation::GravityFrame` is set for each instant cosmetic verb it calls, so an operation reads it and never asks
the producer. It is null for a lease: what one shows falls as the thing it is on. `GravityFrameOfRoot`
(`world/GravityFrame.h`) finds the frame of what an entity hangs from, `GravityFrameForEffect` leaves out a turn that is only
about up, and `net/NetGravityFrame.h` puts a frame into a message. `PresentedHolds::Take` asserts that its source names no
frame. `kNetProtocolVersion` is 26 and the replication table hash moves. No save, scene or cooked format changes.

## v266

**A shot starts on the side of a link its muzzle is.** `RayStartFromOwner` and `RaycastFromOwner` (`zone/OwnedRay.h`) are
new: where what somebody fires or aims starts when it is past an opening they are not. `ProjectileSystem::Launch`,
`physics.trace`, `physics.overlap`, `FindUseCandidate`, `CarryReachOf` and contact lines ask them, so a game that hands one an
origin leaves it in its owner's space. A game that casts a ray of its own from an `AimOf` calls `RaycastFromOwner` in place of
`RaycastThroughLinks`. `HeldPointFromOwner` is the same for a point, within `kHeldOriginReach` of its owner, and
`GravityFrameOfOwnerPast` the way something falls from there. `ContinuationPast` (`zone/ResolvedLinks.h`) is the rest of a
segment past the end it crosses. `IsOpenTo` (`zone/RecentLinkExits.h`) takes a `LinkEntry` and replaces `ShowsWayThroughTo`,
which is it with `LinkEntry::Shown`. `ForgetLinkExit` is new. `LinkPath` gains `IsOnly`, and `EyeMeetsBodyBy` (`carry/CarryReach.h`) is new.

`AbilityPort` gains `AimStart`, authored `aim.start`: where a shot of the actor's sets out, for a cue. `AimDirection` and the
values after it move. `AbilityHost` gains `FindHeldPoint`, an `AbilityHeldPointFn`, which answers it, and `AbilitySystem`
`SetFindHeldPoint`. A game's muzzle cue at `aim.origin` moves to
`aim.start`; what it launches or traces keeps `aim.origin`. `DataFieldSchema` gains `HeldPoint`, written `SENCHA_HELD_POINT` on
an argument of type `Vec3d` that its operation takes past a link's openings itself: a game marks its own, and an ability that
gives such an argument `aim.start` is refused (`past_openings_twice`, `WouldPassOpeningsTwice`). A contact line thrown on through an opening is accepted and
cut there, with its cue.

`PhysicsAuthoredQueries.h` is in `logic/` and no longer in `physics/`: its trace asks what the zone layer knows.
`InheritGravityFrame` takes the frame and not its maker. `ContactLineSystem::Services` gains `LocalCollision`. No wire,
save, scene or cooked format changes.

## v267

**A kind of step declares what it is written with.** `LogicStepKind` holds a `LogicStepMember` for what says which kind it is
and for each other member, in place of bare names, and `LogicStateExitMembers()` does the same for a state's exits, of which
`kHeardOfEvent` names those that are about the event. The reader and Kyusu read one declaration. `LogicStepResults` answers
which earlier answers a step can read. `VerbSequenceNames` and `LogicGraphNames` list what each may read, and
`CompileLogicGraph` takes a graph that is in no file yet.

A `LogicGraph` brings `EntitySlots` with it, as a derived component. `SetLogicGraphSettings` is new.

`PatchFrom` takes the patch it replaces and keeps what that states and the result still holds. A field that names an
entity is described by `EntityReferenceField.h`, so `PersistableRef` needs no adapter in the editor, and `RuntimeField` gains
`EntityReference`, which changes its layout. No save, wire or cooked format changes.

## v268

**What a name means can be read as a sentence.** `SENCHA_PHRASE` on a verb, a query, an event or a kind of step says how it
reads with its arguments in place, and `SENCHA_EVENT_ANSWERED_BY` names the query that still answers for an event once it is
over. The definitions gain both, component codegen checks them, and its format version moves. `SayAuthoredPhrase` writes
one out. A logic graph's elements may say where their box was drawn (`drawn_at`), which nothing that runs reads.
`kLogicAnyReason` is the exit taken for any refusal, and `IsHeardAnywhere` tells an event heard anywhere from one heard at
something. No save, wire or cooked format changes.

## v269

**A setting says what it is.** `AuthoredParameter` gains `Label`, `Summary`, `Units`, `Min`, `Max` and `Whole`; a default or a
given value past a limit, or a fraction of what is whole, is refused wherever parameters are checked. `DataReferenceConstraints::ParametersOf`
(`SENCHA_PARAMETERS_OF`) says which asset declares what a list of `AuthoredParameterValue` gives, so an editor can show
that asset's settings in its place, and `AuthoredParameterValuesField` takes it. `ReadDeclaredParameters` reads what a
definition declares. `SENCHA_TITLED_BY` names the member a list's records are titled by. `UiRow` gains
`Changed`. Files written before load as they did; no save, wire or cooked format changes.

**A yes or no is worth a weight and never a curve.** `ConsiderationRule` gains `Expect`, the answer that earns its weight, and
`CompileConsiderationRule` loses its curve message: `ConsiderationScoreProblem` says why a rule cannot score what a
`MeasuredKind` measures. `CandidateValueKind` is gone for `MeasuredKind`, `CandidateCriterion` loses `Value`, and
`CandidateMeasureDefinition` gains `KindOnceBound`. `DataReferenceConstraints` gains `NamedIn`, the catalog a String field
names something in. A selection table or candidate evaluation that scored a yes or no by a curve, or by nothing, is refused
and says to write `expect`. No save, wire or cooked format changes.

## v270

**An anatomy can be read before it is sound.** `ReadAnatomy` (`anatomy/AnatomyData.h`) turns an anatomy asset's `data` into an
`AnatomyData` whatever is wrong with it, for an editor to draw. `FaultsOf` says what is wrong with one, as an `AnatomyFault` for each
part and for the whole: a kind, the part, a sentence and the field. Loading refuses the first of them, which is what it refused
before, in plainer words. `UnitsPerMetreOf`
(`anatomy/AnatomyBinding.h`) and `JointInMetres` (`anatomy/PosedAnatomyShapes.h`) are the size the exporter left on a bone taken
out, which was inside the binding. `math/geometry/3d/LongestAxis.h` and `SwingTwist.h` are new. Nothing is renamed or removed, and
no save, wire, scene or cooked format changes.

## v271

**Packages.** `assets/package/PackageFormat.h` and `PackageReader.h` read a content root packed into `.spak` files, over
`core/io/ByteRange.h`, bytes read by position from any thread. `core/compression/Zstd.h` compresses and decompresses, and
`core/io/StagedFile.h` writes a file in parts beside the one it replaces. Nothing mounts a package yet.

`AssetRegistry::AddMount` answers nothing once `kMaxContentMounts` (256) roots are mounted, so what it returns is optional.
No save, wire or cooked format changes.

## v272

**A mesh can wear a tint.** `mesh.tint` and `mesh.tint.hold` ([mesh-tints.md](../renderer/mesh-tints.md)) are new, over
`MeshTints` (`render/MeshTints.h`). `MeshDrawInstance`, `RenderQueueItem` and `RenderExtractCaches` carry it, and
`MeshPushConstants` grows by two words to 124 bytes. A material shader built against the old `mesh_material_values.glsli`
still runs, untinted.

**A mesh can be swept.** `mesh.sweep.hold` ([mesh-sweeps.md](../renderer/mesh-sweeps.md)) is new, over `MeshSweeps`
(`render/MeshSweeps.h`), and a shader registered with `MaterialShaderDesc::ReadsSweep` reads it with `MeshSweep()`.
`MeshDrawInstance`, `RenderQueueItem` and `RenderExtractCaches` carry it. `TakeUpHold` and `DropEffectsOfDeadEntities`
(`presentation/HeldEffects.h`) are what it and the tints share.

**A particle quad can go by the normal.** An emitter gains `facing_axis` (`ParticleFacingAxis`), `up` when it is left out.
`ParticleEmitterView` gains `Axis`.

**Timing is not the camera's.** `presentation/EffectTiming.h` takes the place of `camera/CameraEffectTiming.h`:
`EffectTiming`, `EffectEnvelope`, `PresentationClock` and `EffectTickOf` were `CameraEffectTiming`, `CameraEnvelope`,
`CameraEffectClock` and `CameraEffectTickOf`. Whose view an effect is for is its own `Subject`, on `CameraShakeInstance`
and `CameraFovPulse`, and no longer an argument of `Once` and `Held`. `CameraEffectStep` and `CameraViewIsOwnedBy`
are in headers of those names. `camera/CameraEffectArguments.h` is gone. `kReducedFlashingRampSeconds` moved with the timing.
`PresentEffects` and `EndHeldEffects` (`presentation/EffectResources.h`) are for any World resource of effects, and
`PresentAttachedLights` is gone. `MeshForwardPass::DrawContext::Tint` is `BaseColorScale`.

**A hold told over the network is taken at no tick.** A client took it at the authority's, which its own clock is not on,
so what it showed could stay hidden or outlast its release.

**A light held again as it fades goes on from the brightness it shows.** It was a second light beside the first.
`AttachedLightState::Hold` takes the length of a tick, as every other hold does.

`SENCHA_RANGE`, `SENCHA_MIN` and `SENCHA_MAX` bound each component of a vector, where they were refused on one.

**A response keeps loaded what it names.** `ResponseDefinitions` gains `Assets` (`logic/ResponseAssetHolds.h`) and is made
only by `ResponseDefinitionsOf`. `StartAnswering` and `StopAnswering` were `StartListening` and `StopListening`.
`WaitingResponse` gains a hold of its own, and `AssetStoreTable` gains `TryAcquireResident`. An entity that is spawned
loads what its responses name, through the new `AssetSystem::LoadNamed`. A zone holds what its scene names until it goes
(`zone/ZoneSceneAssets.h`), where it was let go once the entities were in, so a mesh no entity shows any more stays loaded
that long. So does a loaded level with what its world's scene names, and `NetPrefabSpawner` with what a prefab names, for
as long as it held the prefab before. `ParticleRuntime::Enqueue` takes an optional lease on the effect, and
`RuntimeContent::Disconnect` takes the `RuntimeWorld`.

`NavigationGeometry` can be authored (`Nav Geometry`, chunk `NVGM`), additive to scene formats. `EncodeRgb9e5`
(`math/Rgb9e5.h`) was the cook's `EncodeBakedDirectRgb9e5`. No save, wire or cooked format changes.

## v273

**Strikes are delivered in one place, and made by verbs.** `StrikeDelivery` (`strike/StrikeDelivery.h`) applies a
strike's effects and announces `projectile.hit` for projectiles, contact lines and `strike.trace` alike, names the
region struck with `HitRegionResolver::RegionStruck` and scales it; `ApplyStrikeEffect` and `TakesStrikeEffects` are the
one rule for what a strike's effect reaches. `FindStruckInArea` (`strike/StrikeArea.h`) finds what a splash or
`strike.area` reaches. `ProjectileSystem::HitScale` and `ProjectileSystem::NextSeed` are gone: every launch and trace
draws from `NextShotSeed` (`strike/ShotSeeds.h`), a World resource, and `ProjectileOperations` takes the World it seeds
in. The verbs `strike.trace` and `strike.area` (`StrikeOperations`, `strike/StrikeVerbs.h`) are authority-only, and
announce through the `AuthoredEventDispatcher` their `Services` name; `EngineVocabularyBindings::BindStrikes` takes it.

`movement.impulse` takes `along_ground`, and its `speed` may be less than zero: speed along the direction.
`MovementOperations::Impulse` takes `alongGround` last.

**A mesh stretched between two ends is a `Span`.** `Span` and `SpanEnds` (`span/Span.h`, scene chunk `SPAN`) replace
`ContactLineSpan` (`CLSP`), and `PlaceSpans` replaces `PlaceContactLines`; a contact line runs its prefab's spans from
its tip to its thrower's aim. `AimPointOf` (`controller/Aim.h`) is the point an offset from an aim names, which
`ContactLineRoot` now answers with. `SpanReachBeforeLinks` stops a span at the first link aperture it passes. A scene
that named "Contact Line Span" names "Span", and a map cooked with one is cooked again.

**A held lease may take new arguments in place.** `LeaseStep::Update`, `VerbDefinition::Updates` (part of the
contract), `SENCHA_UPDATES` and `VerbDispatcher::UpdateLease`. `PresentedHolds::Follow` updates a held one that
declares it when the arguments it reads change, which `AbilityPresentationSystem` asks each frame, and `PresentedHolds`
updates such a hold taken again where it acquired it again. An update records the hold again, so one moved onto another
target is held on that one (`HeldOn`).

**Beams.** `vfx.beam` and `vfx.beam_hold` (`BeamOperations`, `beam/BeamVerbs.h`) and the `BeamState` resource every
runtime World carries (`beam/Beams.h`); `PlaceBeams` runs each frame before `PlaceSpans`. `LeaseMesh`
(`attach/LeasedMesh.h`) leases a mesh and its material, for `presentation.attach` and the beams. A held beam whose
holder ends is let go by `ReleaseAbandoned`, as every hold is.

No save or wire format changes.

## v274

**A decision can be made outside an agent.** `TacticTable.h`, `DecisionStateGraph.h`,
`DecisionTransition.h` and `assets/data/LeasedBinding.h` move from the engine's sources to its installed headers, so the
editor decides by the same code as the game. `ChooseTactic` is the exits, the hold and the choice of one decision;
`HoldsWhileItLives` says whether what an agent runs holds it, and `GoesOn` whether what it chose is what it already does.
`SelectionOptionBit` is an option in `SelectionContext::Unavailable`. The questions about how far, how high and how fast a
target is say their units. No type that was public changes, and no save, wire or cooked format does.

## v275

**A trace says which triggers end it.** `physics.trace` and `PhysicsQueryOperations::Trace` take `triggers`
(`TraceTriggers`) last: `all`, as before, `fluids`, for a fluid volume where the ray goes through its surface, or `none`.
On a miss the answer's `point` is where the ray ended; it was zero. `physics.ray_end`
(`PhysicsQueryOperations::RayEnd`) answers that point alone. `FluidQuery.h` gains `FluidSurfaceAlong`. No save,
wire, scene or cooked format changes.

**A view model answers for its body's sockets.** `sencha.socket_stand_in` (`SocketStandIn`) is a new runtime component,
`Attachment::Mount` at a socket is the entity whose rig has it, and `Attachment.h` gains `WornOn`. `vfx.beam` and
`vfx.beam_hold` take `without_socket` before `width`, and `BeamSpec` gains `WithoutSocket`.

## v276

**What an agent lacks can be asked before it decides.** `FindDecisionAgentLacks` (`logic/decision/DecisionAgentLacks.h`)
holds an entity against its decision profile and names each thing missing. `AbilityDefinition` gains `ActorComponents`,
the components its operations act on in whoever runs it.

**A claim's share is of the agents in the group.** `DecisionAgents` counts them by `ObservationSharing`
(`DecisionAllies::MembersOf`) and no longer by gameplay tag, so `GroupRoster` and `DecisionRunStats::GroupCounts` are
gone. An enemy that carried a tag only to be counted needs it no more; `claims.hold` still counts by tag.

`DecisionAgent` brings `ObservationMemory`, and `TargetAim` has it through the agent it brings. `SelectionContext` is now
`SelectionRunInput`. No save, wire or cooked format changes.

## v277

**What ran in play is recorded in one format.** `PlayRecordingSourcesOf(world)` lists what keeps a history, and `PlayRecorder` writes
them all to a `.playrec` file (`docs/gameplay/play-recordings.md`): graphs, abilities and traced rigs. `WriteAnimTrace` and the
`anim.trace.export` command are gone for `WriteAnimDecisions` and `recording.start`. `AbilityTraceWords.h` puts an ability's
records into words, which its preview did for itself.

A compiled graph's part names its asset. `LogicGraphRecord` says when it was so already, and `LogicGraphDid` gains what happens
to a hold, a branch and a wait. `CompiledLogicStep` keeps the names of its exits. `BoundedRing::ForEachSince` visits what a
reader has not seen. `FileSeries` names and prunes the files of a series, for logs and recordings.
`ConsoleService::AdvancePhase` answers what came of what was deferred, and `JsonParse` refuses what nests deeper than 256. No save, wire or
cooked format changes.

## v278

**An effect can be asked for in a colour.** `vfx.emit` and `vfx.attach` gain `color`, last and optional, and
`ParticleEmitterComponent` gains `Color`, white when a scene leaves it out. `ParticleSpawnRequest`,
`ParticleEffectInstance` and `ParticleEmitterView` carry it, and `ParticleRuntime::SetColor` changes it while an effect
plays ([particles.md](../gameplay/particles.md)). `VecOps::ScaledBy` multiplies two vectors component by component. Wire
and save formats are unchanged; scenes gain one optional field.

A static or kinematic solid made at run time wakes the sleeping bodies it meets
([rigid-bodies.md](../physics/rigid-bodies.md)).

## v279

**Debris is each machine's own.** `RigidBody` gains `simulated_by` (`BodySimulator`), `server` by default. A dynamic body
that says `each_machine` is simulated by every machine for itself and is never sent (`IsDebris`, `physics/BodyFollowing.h`).
It is on the engine's sixth channel and profile, Debris, and meets World and Debris alone, so it moves and stops nothing that
machines have to agree about.

A kinematic body that names no profile is on World as well as Prop (`kPlatformCollision`), so debris lies on a lift. A game's own
profile that meets World and not Prop now meets one too. A sensor that is no fluid does not meet Debris
(`DefaultSensorFilter`), nor does `kAnyQuery`. A game whose content declares a channel or a profile named "Debris" of its own has
to rename it.

`CarryRefusal` gains `IsDebris` and `JointFault` `Debris`, both before values that were there. Scenes and saves without the
field read as before. No wire or cooked format changes.

## v280

**Each cue of a pulse has a place of its own.** `AbilityRecord` loses `LastPoint`, `LastNormal`, `LastTarget` and
`LastGravityFrame`, and gains `PulseCues` (`AbilityPulseCues`): for each of up to `kAbilityPulseCueCapacity` cues of a
phase's pulse its `AbilityCuePlace` and in how many pulses it was given, with which of them was given last. A pulse with more cues
than that is refused (`capacity`). A cue whose `when` failed is no longer shown. `AbilityOp::Pulsed` is now `PulseCue`, the
cue's number, and `AtHit` is new. A cue at a whole hit is given its normal, which was
zero, so `by_surface` rows answer for it, and one of a pulse the entity struck as well.
`AbilityPresentationState::Shown` counts each cue in place of the pulses.
A record received from the authority no longer says how often it pulsed: `AbilityRecord::Pulse` is 0 there. A discrete cue
over a target list names each target that is replicated in its entry, which was empty.

`AbilityHeldPointFn` answers an `AbilityHeldPoint`, the point with which way something falls there, so a host that sets
`AbilityHost::FindHeldPoint` gives both, as the engine does (`FindHeldPointsPastOpenings`, `app/AbilityHeldPoints.h`), and what
a cue at `aim.start` shows falls the way of the side it is on. `HeldPoint` and `RayStart` gain that `GravityFrame`, and
`GravityFrameOfOwnerPast` is gone. `RaycastFromOwner` answers an `OwnedRaycastHit`: the `LinkedRaycastHit` it answered before as
`Ray`, and the one or two straight stretches it ran along, each with the opening it is past and which way something falls there. `LinkPath::MaxHops` is 5, and a held point is taken through
`kMostOpeningsToAHeldPoint`. `GravityFrameWithUp` (`world/GravityFrame.h`) is new.

`PhysicsTraceAnswer` gains `Up`, and `physics.trace` answers it as `up`: which way is up at its point, struck or not. A trace that starts past an opening and comes back out by it
ends on its owner's side. On a miss, or in a search for a fluid, it used to run on behind the wall. A query of a game's own that
fills a hit local may answer it too. `AbilityLocalValue` keeps it as `GravityFrame`, for a cue at the hit or at a local set
from its point, `AbilityHitLayout` gains `Up`, and `AbilityHitField` too, authored `field: up`.
`strike.trace` starts on the side of an opening the aim's origin is on, and its `impact_cue` falls the way things do where it struck.

`IsReplicated` answers alike on a client: a snapshot marks what it makes or recognises there with `NetReplicated`, and
`UnmarkReplicated` takes the mark off what the client keeps and has no name for any longer.
`ReplicationRuntime::Reset` takes the World, to do the same for all of them when a session ends.

`AbilityCueAfter` is now `AbilityCountAfter` (`abilities/AbilityWrappingCount.h`).
`kNetProtocolVersion` is 27 and the replication table hash moves. No save, scene or cooked format changes.

## v281

**A polished floor mirrors what is on screen, as water does.** `PolishedMeshRenderFeature` draws the smooth opaque
meshes again before anything blends over them, and adds what they mirror on screen in place of their room's picture.
`MayBePolished` (`render/Material.h`) says which materials are, up to `kRoughestPolished`; `RenderQueueItem` carries it
and `RenderQueue::MayBePolishedCount` counts them. `RenderViewFrame` gains `PolishedMirrorsSceneOnScreen`, from
`render.reflections.polished_on_screen`, and `ScreenCanBeSearched`. `MeshForwardPass` gains `DrawPolished` and
`PolishedReadsOfScene`. A material shader of a game's own that shades an opaque surface goes on showing the picture
alone until it brings the new `MaterialShaderDesc::PolishedFragmentSpirv`, written with `polished_surface.glsli`; its
first stage may start from `SurfaceOfMaterial`, now in `standard_lighting.glsli`.

**The scene's alpha says how much of an opaque surface its decals leave to be seen**: `MeshOutput` writes 1 for an opaque
surface, whatever its material's alpha, and a decal lowers it. What is shown on a display is opaque.

`scene_reflection.glsli` looks again more finely where a ray meets something, for water too, and gains `PlainnessOf`.
`GpuScope::ForwardPolished` is new, and render captures are schema 23. No save, wire or cooked format changes.

## v282

**What a running graph listens for can be asked.** `LogicGraphSystem::EventsListenedForBy(entity)` answers a
`LogicGraphListening` for each event that would bring its graph on if it happened now: where, and with what in its
payload. `EventsLogicGraphListensFor` (`logic/graph/LogicGraphWaiting.h`) does so for a run. No save, wire or cooked
format changes.

## v283

**A content root is a folder or a package.** `MountContentRoot` takes one path, and `ReadContentRoot`
(`assets/runtime/ContentRoot.h`) lists what is there; `ContentRootPaths` and `ResolveContentRoot` are gone.
`RuntimeContent::Roots` is `LooseRoots`, the mounted folders. `AssetRegistry::RegisterListed` notes an asset that a
package lists and another holds, and `PackageReader::OtherGroups` gives them. The package table is version 2, so a
package written before has to be written again.

**A failed read says why.** `IAssetContent::Read` and `ReadAssetBytes` take the string the reason goes in.
`AssetStaging::ReadBytes` reads a stage's record and words its error.

**The engine's content is `share/sencha/engine.spak`** beside the folder the engine's library is in (`ShippedFolder`),
or what `SENCHA_ENGINE_CONTENT` names, which is no longer passed over when nothing is there. `RootsAGameMounts` is the
order a game mounts in. `DecodeMaterial` reads a material from bytes, and `AssetsNamedBy` lists what a cooked scene names.

No save, wire, scene or cooked format changes.

## v284

**Kyusu's perspective viewports show the reflections of rooms.** What decides which rooms are pictured and fills the faces is
`ReflectionCapturePlanner`, apart from the ECS walk that is left in `ReflectionCaptureExtraction`, whose `Planner()` now has
`AppendPictured`. `StillLights::Gather` takes the still lights found rather than a World, and `ReflectedZone` is `ReflectedPart`:
what a host hashed, and its bounds. `ReflectionCaptureFeature` takes the scratch to keep free as a function in place of the
main view, and logs the volumes without a cube, as `DefaultRenderPipeline` did, which changes size.
`FitsBesideMainView` is `FitsBeside`, `ScratchNeedsOf` takes a `RenderQueue` too, and `LinkedViewScratchNeeds` gains `Whole`.
`EngineConsoleBuiltins` gains `ReadReflectionFacesPerFrame`, and `SkyRenderFeature.h` `SkyGradientOf`. No save, wire, scene or cooked format changes.

## v285

**A joint can grip, and a cone can be wider one way than the other.** `HingeConstraintDesc`, `BallConstraintDesc` and
`SwingTwistConstraintDesc` gain `Friction` in newton metres and `SliderConstraintDesc` in newtons, `PhysicsJoint` gains `friction`,
and `JointFault::Friction` is the last of its kind. It is nothing unless it is asked for. `SwingTwistConstraintDesc` and
`PhysicsJoint` gain `MaxSwingAcross`: `MaxSwing` is now the lean toward the frame's `Normal`, which in a level is the joint's
right, and the new one the lean square to it. Code that set `MaxSwing` alone sets both for the cone it had. No level in Sencha or
Loss Function has a swing and twist joint, so there is nothing to migrate.

`AnatomyJoint` gains `SwingAcross` and `Toward`, written `swing_across` and `toward`. An anatomy that says neither is as it was: as
wide across, and measured from a way worked out from the axis (`PlainTowardOf`). `math/geometry/3d/SwingTwist.h` gains `AxisLean`
and `SwingLimit`, which say how far a turn leans an axis, which way, and how far an oval cone lets it, and loses `SwingFrom`.
`WireCone` in `WireShapes.h` says where one is drawn. `math/geometry/2d/ConvexOutline.h` is new.

A scene and a save now write both `max_swing` and `max_swing_across`. One that has the first and not the second loads with 45 degrees
across, whatever its `max_swing`; no level or save in Sencha or Loss Function has such a joint. A scene that holds
a joint is cooked again. No wire format changes.

## v286

**An actor's time can be stopped from content.** An effect's `time_scale` and the `time.scale` lease take zero, and an
effect that stops its target and ends by itself must count in the simulation's time. `IsActorStopped`
(`time/ActorTimeSystem.h`) asks it and `AbilityRefusal::Stopped` is why such an actor starts nothing. `ability.cancel` may
leave its `ability` out, which ends every one (`AbilityOperations::Cancel` takes an `optional`). `DecisionHooks::Turn` is
given seconds of the agent's own time, and `TargetAim` turns in it. No save, wire, scene or cooked format changes.

**A verb in an ability's pulse may run on some of its pulses.** An `invoke` in `while` takes `every_pulses`
(`AbilityOpDecl`, `AbilityOp`: `EveryPulses`).

## v287

**A turn the authority makes reaches the owner.** `FaceYaw` (`controller/Aim.h`) is a relocation in place and answers
its `RelocationOutcome`, so the turn advances the serial and is recorded in `RelocationTurns`
([relocation.md](../gameplay/relocation.md), "A turn in place"). `ReplicationStageDefaults` takes the runs to stage
instead of whether the peer owns the entity; `ReplicationShownFields` names the runs an introduction shows, an
owner's owner-local runs among them, and `ReplicationCopyRuns` copies runs between component heads.

Protocol 28: an introduction to an entity's owner carries its owner-local runs (networking.md, section 6.3). No save or
cooked format changes.

## v288

**A particle effect can play once on an entity.** `vfx.emit_on` (`ParticleOperations::EmitOn`) plays a finite effect
on a target, or one of its sockets, until it ends by itself; it is a transient instance with an anchor. What is placed each
frame is now a held or placed instance, as before, or a transient one whose `ParticleAnchor::Entity` is set
(`ParticleRuntime::IsPlacedEachFrame`).
`ParticleAnchor` gains `WithoutSocket`, and `vfx.attach` takes `without_socket` after `rotation`: where on the target to
play while its rig lacks the socket. `vfx.emit_on` takes `color` last, as the other two do. No save, wire, scene or cooked
format changes.

## v289

**A rigid body falls by its own gravity frame.** `BodyDesc` gains `Up`, before `GravityScale`.
`PhysicsWorld::SetBodyGravity(id, scale, up)` replaces `SetGravityScale`, and `GetUp`, `GetFallAcceleration` and
`OwnUpCount` are new. A body with a `GravityFrame`, or whose root has one, falls along that frame's up
([rigid-bodies.md](../physics/rigid-bodies.md)), and a link that carries gravity gives one to a body that goes through.
`RigidRelocation::PoseMapping` may be given with `GravityCarriedBy`, turned as `Mapping` is.

A body in fluid is lifted by its gravity scale, where it was by the square of it. So one with a scale of 0.5 or 2 floats
as high as one with 1, and one with a scale below zero, which falls up, is pressed down. `vehicle.lean` and
`vehicle.flip_upright` go by the vehicle's own up. No save, wire, scene or cooked format changes.

## v290

`ObservationSharing::Group` and `ObservationMemory::Prefer` are `GameplayTagId`, not text. Scenes keep the same
text, but one that names a tag nothing declares in either is refused, as with any other tag field; it used to do nothing.
`NamedIdVocabulary` gained `Keep`, last.

## v291

**What a first use waited for is ready before it.** `NetPrefabSpawner::PrepareAhead` makes a prefab resident, and the
host calls it for every prefab an ability names. A material's own shader builds only the pipelines its surfaces are
drawn with (`OnDemandPipelines`), when the material comes and not when it is first in view.
`INetPrefabSpawner::RootComponent` answers a pointer into the prefab's root, which is read once and again after a
reload.

A solid patch's shape is a `FluidSolidSlab`, whose points are shared; `FluidSolidTriangles` is gone.
`CollisionShapeCache::BuildMesh` also takes triangles that share points. `BeamSpec` names its mesh and its material
instead of holding them, so a held beam looks them up only when they change.

No wire, save or cooked format changes.

## v292

**A projectile can be seen to leave its launcher's muzzle.** `Projectile` gains `muzzle_socket` and `joins_path_within`,
both optional in a scene, and `ProjectileMuzzleSystem` draws children that inherit the root's `PresentationOffset` from
that socket until the shot has joined its path ([projectiles.md](../gameplay/projectiles.md), "Leaving the muzzle").
`ProjectileMuzzle` is this machine's own and neither saved nor sent.

**An ability binding can listen back for a press nothing answered.** A binding gains `buffer_ticks`
([abilitykit.md](../gameplay/abilitykit.md), "A press that waits"), and the waiting presses are in the new
`AbilityPressBuffer`, neither saved nor sent. `AbilityPredictionJournal::Track` takes the last tick a guessed start could
begin on. `SetPresentationOffset` is one function for the camera's targets and shots.

**A one-shot asked for again can start over.** An animation behavior gains `on_repeat`, `continue` unless authored
([animation.md](../gameplay/animation.md), "Content resolution"). It is part of a rig's timing identity.

**A shot can be placed in its spread, and a beam can stay where it was fired.** `projectile.launch` takes `across` last
([projectiles.md](../gameplay/projectiles.md), "Launching one"). `vfx.beam` takes `start_stays` and `draw_in` last, and
`BeamSpec` gains both ([beams.md](../gameplay/beams.md)). `TurnedRight` (`controller/Aim.h`) is new.

**A mesh's materials can change over some time.** `MaterialFade` and `MaterialBetween` (`render/MaterialFade.h`,
[material-fades.md](../renderer/material-fades.md)) are new, over `MaterialCache::Change`, which gives a resident
material another value.

No save, wire or cooked format version changes: a grant entry writes its window only when it has one.

## v294

**An animation can say who plays it.** A binding's input named `self` is the animated entity, for a clip's events and for
those of behaviors and sections ([animation.md](../gameplay/animation.md), "Events"). `AnimBoundEvent` gains `SelfInput`,
and a clip event that supplies a value named `self` is refused. No wire, save or cooked format changes.

## v295

**What a character holds, drops and spawns is under its gravity.** `CarrierYaw`, `CarryHeadingOf`, `CarryTarget` and
`CarryOrigin::Follow` (`carry/CarryHold.h`) take the carrier's `GravityFrame`, which a hold is measured in, and the body's
root is given it ([carrying.md](../gameplay/carrying.md), "Whose gravity"). `DrivenPoseTarget` gains `LimitAxes`, before
`Teleported`: the axes that the limit on force is along.

`inventory.drop`, `scene.spawn` and `scene.spawn_hold` give what they make the gravity of whoever drops it or it is spawned
at, and put it past an opening that lies between. `InventoryOperations` and `SceneSpawnOperations` take the local collision
sets, and `HeldSceneSpawns::Take` the gravity. `PlaceFromOwnerAt` and `LastOpeningPassed` (`zone/OwnedRay.h`) and
`SetSpawnedRootGravity` (`runtime/spawn/SceneSpawnOverlay.h`) are new.

No save, wire, scene or cooked format changes, and an older save loads; but `BodyCarry::Turn` is now measured in the
carrier's frame, so one made while someone with a turned frame carried holds that body turned another way.

## v296

**A loop can begin anywhere in its clip.** `SoundDefinition` gains `StartsAnywhere` (`starts_anywhere`), `SoundTake` and
`PlayParams` `LoopBeginsAt` ([sound-definitions.md](../audio/sound-definitions.md)). No wire, save or cooked format changes.

## v297

**A worn item can be seen from inside its wearer's body.** An item's `equip.view_model` names a `view.model` data asset
(`view_model/ViewModelDefinition.h`: mesh, materials, rig, named placements, `shown_seated`); `ItemDeclaration` and
`ItemDefinition` gain `ViewModel`, its path. `RegisterViewModel` (`view_model/ViewModelSystem.h`) registers the system
that shows it as a child of the camera, the archived setting `view_model.placement` that picks its placement by name,
and `ViewModelShown`, which names the shown entity for a pass that draws it apart
([view-models.md](../gameplay/view-models.md)).

`SocketStandIn` is `BodyStandIn` (`sencha.body_stand_in`), moved to `presentation/BodyStandIn.h` with
`BodyStandInOf` (`presentation/BodyStandInOf.h`). `anim.present` on a body plays on its stand-in when the stand-in's rig
has the intent. `BoundRigOf` (`anim/AnimRigBinding.h`) is the rig an entity draws with. `LeaseMesh` takes a span of
materials and leases a static or skinned mesh, as its reference says; `LeasedMesh::Material` is a list and
`SkinnedHandle` gives a skinned mesh's handle. No save, wire, scene or cooked format changes.

**A worn item has modes.** An item's `equip.modes` names the ways it works, each with a key, an optional Infinite
effect, a group, a requirement and a default mark ([equipment.md](../gameplay/equipment.md#modes)). `ItemDefinition`
gains `Modes` (`ItemMode`: `Key`, `WireKey`, `Effect`, `Group`, `Require`, `HasRequire`) and `DefaultMode`, and
`ItemDeclaration` gains `Modes`; `ItemModeOf`, `ItemModeNamed`, `WornEffects` and `EveryWornEffect`
(`inventory/Inventory.h`) read them. `EquipmentRecord` gains `Mode`, the selected mode's `NameWireKey` with 0 as the
default, so the record's layout moves. `Equipment` gains `SelectMode` and `NextMode`, `ItemModeAllowed` says whether a
wearer meets a mode's requirement, and `FallBackToAllowedModes` runs in the equipment pass. New verbs
`equipment.mode.select` and `equipment.mode.next` and the query `equipment.mode`, all authority-only and unpredicted, as
`equipment.equip` is. Equipping derives the default mode's effect beside the item's, and the worn grant entries cover
every mode's effect. Formats: the net protocol goes to 29 and the replication table hash moves, since a record's wire words gain the mode; the
`sencha.bodies` save section goes to 3 and still reads 2, whose records are in the default; the scene format stays 3, as
a record's `"mode"` is optional and its absence is the default.

A view model is dressed for its item's mode. `view.model` gains `modes` (`ViewModelMode`: a mode's key and its
materials) and `mode_fade`; `ViewModelDefinition::MaterialsIn` reads them. The model is drawn with a `MaterialFade`, so a
change of mode fades its materials in place and keeps the entity; `ShownViewModel` gains `Mode`, the key of the mode it
is dressed for, and `ModeShare`. The `ViewModelSystem` constructor takes the material and material set caches, and
`RegisterViewModel` takes `RuntimeAssets`. `LeaseMaterials` (`attach/LeasedMesh.h`) is the material half of `LeaseMesh`.

New query `attribute.value` (`AttributeQueries::Value`): an attribute's current value, its lasting effects included, so
ability data reads a number a mode's effect sets.

## v298

**A projectile can spread as a front.** `Projectile` gains `FrontHalfAngle` (`front_half_angle`) and `ProjectileMotion` `Spread`
and `OpenRays`, both optional in a save, so an older one loads ([projectiles.md](../gameplay/projectiles.md), "A front"). Every
projectile is now launched level with its launcher's floor; before, its roll was whichever the shortest turn gave.

**A beam can bend.** `vfx.beam_hold` and `BeamSpec` gain `bend` ([beams.md](../gameplay/beams.md)), and `CubicBezier` is new.
`strike.trace` gains an optional `direction`, and `AimQueries` (`aim.turned_toward`) is new.

**A jump can be heard.** `Footfalls` gains `JumpCue` (`jump_cue`), `FootfallCause` `Jump`, and `FootfallState` `Jumped` and
where the character last stood. Whatever steps a character says whether it jumped (`NoteJumped`).

No wire or cooked format changes.

## v299

**Whoever sits in a vehicle is under its gravity.** `SeatSystem` gives an occupant the `GravityFrame` of what they sit in,
where that falls, and a link that carries gravity turns them with it ([seats.md](../gameplay/seats.md), "Whose gravity").
`FallingBodyUnder` (`seat/SeatRelations.h`), `VehicleGravityToOccupant` (`seat/SeatsThroughLinks.h`) and a `GravityFramePast`
that takes an opening (`zone/CrossingAdmission.h`) are new. The seat turns an occupant's look the way it faces as it puts
them in it, in the tick of `seat.enter` and no longer within that call.

`SetDrivenPoseTarget` asserts that `LimitAxes` has length one.

No save, wire, scene or cooked format changes. In a save made at the wheel of a vehicle that falls another way than its
driver did, the driver takes the vehicle's gravity on loading.

## v300

**A shot can scatter over its own part of a flat spread.** `projectile.launch` gains `scatter_across` and `scatter_up`
([projectiles.md](../gameplay/projectiles.md)), and `ProjectileOperations::Launch` the two arguments. `TurnedRight`
(`controller/Aim.h`) is now `TurnedRightAndUp`. A launch that names neither scatters as before.

**A sound's pitch can follow an attribute.** `SoundDefinition` gains `PitchFollows` (`pitch_follows`), and `SoundStart` and
the `audio.play` and `audio.loop` verbs an `of` ([sound-definitions.md](../audio/sound-definitions.md)). `AttributeFraction`
(`attributes/AttributeFraction.h`) is what `attribute.fraction` answers, for native code. A sound that names none is unchanged.

**View models let go before the caches do.** `ViewModelSystem` gains `Close`, which the schedule calls at the end.

No save, wire, scene or cooked format changes.

## v301

**A correction replays held motion as it ran.** `MotionBurst` and `Tether` gain `Hold`, which names a taking of the slot
by its holder's key and tick (`HeldMotionHold`, `movement/components/HeldMotion.h`); `MotionBurst::RemainingSeconds` is
`Seconds`, how long the burst lasts, no longer counted down. New components `MotionBurstProgress`
(`sencha.motion_burst_progress`) and `TetherProgress` (`sencha.tether_progress`), replicated owner-only and predicted,
which every character carries. `HeldMotionKinds` (`movement/HeldMotionKinds.h`) lists the kinds a step walks, and
`HeldMotionHistory` (`movement/HeldMotionHistory.h`) records what held the predicted pawn on each tick and how far it
had run, so a replay keeps the client's own progress for a hold the authority's does not name; both are World
resources `InstallMovementVocabulary` adds (`InstallHeldMotion`). `LetGoOfFinishedHeldMotion` empties what a live step
finished, which `StepHeldMotion` no longer does. `HeldMotionSystem::Step` takes the tick. `ExpectReplayMatchesLive`
(`sencha/testing/ReplayMatchesLive.h`) checks a pawn's replayed ticks against its live ones
([movement.md](../gameplay/movement.md#held-motion-on-a-predicting-client)). Formats: protocol 30, and the
replication table hash moves; no save, scene or cooked format changes.

## v302

**A sound's pitch can follow any number the game answers.** `SoundPitchFollow` holds an `AuthoredQuestion`
(`authored/AuthoredQuestion.h`: `query` and `arguments`), `from` and `to` in place of `Attribute`
([sound-definitions.md](../audio/sound-definitions.md)). `"attribute": "X"` is now `"query": "attribute.fraction", "arguments":
{ "attribute": "X" }`; a sound that still says `attribute` is refused. `SoundPlayer` takes the query dispatcher, null for none, and
`SoundPitchQuestions` is new. `SoundStart::AttributeHolder` is `PitchAsker`.

**Asking a query for one entity has one implementation.** `AskedQueryCall`, `CompileAskedQueryCall`, `AskFor` and
`AskerArgumentLeftOpen` (`authored/AuthoredQueryCall.h`) are new, and `CandidateEvaluation::SlotQuery` holds an `AskedQueryCall`.

**An attribute nobody declares is refused.** `AttributeQueries` takes an `AttributeId`, so `attribute.fraction` and
`attribute.value` given a name nothing declares answer that they cannot be asked. A condition on one is then not known, where it
was no. `AttributeFraction` is gone; it is `AttributeQueries::Fraction`.

`physics.speed` (`PhysicsQueryOperations::Speed`) is new.

No save, wire, scene or cooked format changes. A sound's authored form changes as above.

## v303

**A cue can be given at each of several.** A `cue` op takes `targets` in an ability's file, and is given at each entity of
the list ([abilitykit.md](../gameplay/abilitykit.md), "A cue at each of a list"). In a pulse as well such a cue goes to the
actor's `AbilityCueLog` and is none of `AbilityRecord::PulseCues`. The op lists of an `AbilityPhase` are each an
`AbilityOpSequence`, which says whether it gives such cues.

`kAbilityCueLogCapacity` is 16 where it was 8. `AbilityCueEntry` gains `TargetName`, the target's `NetEntityId`, by which
`AbilityCueOccurrence` matches a guess; `Target` is set for one that is not replicated too. What an owner has shown of its
guesses moves from `AbilityPresentationState` to `AbilityPredictedCues`, and is 64 occurrences where it was 16.
`AbilityHost` gains `NameOnTheWire`, which `ReplicationRuntime::NameOf` answers for the engine. `SightTargetPointOf`
(`spatial/sight/SightPlacement.h`) is new: the point of an entity that whoever looks for it aims at.

Formats: the net protocol goes to 31 and the replication table hash moves, since the cue log is sent as one list of its
entries. No save, scene or cooked format changes, and an ability's file as it was reads the same.

## v304

**A client's input runs on the tick it names.** `NetPeerCommandBuffer` is no longer a queue: `Take(tick)` replaces `Next`,
`RanThrough` `ConsumedThrough`, and `LeastLead`, `FilledTicks` and `LateRecords` say how the input arrives. Its depth target,
and `PeerCommandRuntime`'s, are gone, and so is `AckFor`. `NetClientClock` replaces `NetTickEstimator`: ticks are commanded one
by one, and `Pace` keeps them early enough through `RuntimeFrameLoop::SetClockPace`. `HasJoined` replaces `HasEstimate`.
`AuthorityTickOf` on a client is the newest authority tick it has heard of, without the flight time it used to add, so what
animates of others starts with the snapshot that brought it. `ClientPrediction` counts the corrections over a centimetre and
keeps the worst. `net.command_slack` is how many ticks early a client's input should come, at most eight. The network protocol
is version 32. No save, scene or cooked format changes. A game that uses only `RegisterNetSystems` changes nothing.

**A client's pawn reads this machine's devices.** Since 2026-09-06 it had no input source, so a client simulated its own pawn
without its player's input. `SessionParticipantProjection` gives it one as the client takes control and takes it back
(`ReleaseClientControl`). `AssignInputSource` and `ReleaseInputSource` (`input/InputActionSource.h`) are what does it, for
participants too. A game that worked around it by adding an `InputActionSourceRef` to its pawn on a client can stop.

## v305

**Curves are placed in levels.** The `Spline` component (`spline/Spline.h`, "sencha.spline") is new in the engine's set, with
`SplineStore`, `SplineCurveOf`, `SplineKnotsOf` and `SetSpline`. `SplineKnot` compares for equality, and
`IsWithinReach` says whether a curve can be made through it. `TypedComponentSerializer` has `HoldsLists`. See `docs/gameplay/splines.md`.

A scene can hold a "Spline". No existing save, wire, scene or cooked form changes.

## v306

A host is told what it runs (docs/gameplay/launch.md). `RunGameHost` and `ConfigureGameHost` take a
`LaunchDescriptor`, and what the launch says comes after the game's `OnConfigure`: a game can no longer choose its
content roots, or open a window in a headless process. `EngineRuntimeConfig::ContentRoots` is empty by default where it
was `assets` in the working directory. `EngineAppConfig` gains `Id`, `Version` and `Build`, and `ApplicationFolderName`
names the folder settings, saves and logs go in. An empty `EngineWindowConfig::Title`, now the default, takes the
application's name. `CVarArchive::FileFor` and `DebugWindowFile` take the application instead of its name.
`Application::Run` no longer takes a `beforeRun`. `app` needs `--game` and `--content-root`, or a `launch.json` beside it.

## v308

**Things travel splines.** The `SplineFollower` component (`spline/SplineFollower.h`, "sencha.spline_follower") moves its entity along
a spline, by `SplineFollowSystem` and the travel maths in `spline/SplineTravel.h`. The host sends its pose: `SharedBodies` is
`SharedMotion` (`app/SharedMotion.h`). A character stays on ground that rises as fast as it does, where one on a platform that
climbed and tilted fell off.

A scene can hold a "SplineFollower". No existing save, wire, scene or cooked form changes.

## v309

**Followers stop at named places.** The `SplineStops` component (`spline/SplineStops.h`, "sencha.spline_stops") is new, with the verbs
`spline.go_to_stop`, `spline.start` and `spline.halt`, the event `spline.arrived` and the queries `spline.is_at_stop` and
`spline.distance`. `CubicSpline` answers `DistanceNearest` and `LeastScaledBy`, and `SplineStore`
`LeastScaledBy`. `SplineTravel::Speed` is signed in place of `Backwards`, and `SplinePace` has `Braking`.

A scene can hold "SplineStops". No existing save, wire, scene or cooked form changes.

## v310

**An anatomy names limbs, and they find the ground, look and reach** ([anatomy.md](../gameplay/anatomy.md), "Limbs").
`AnatomyData` gains `Limbs` and `AnatomyBinding` their bound joints. `PoseGoalSystem` poses them between `AnimPoseSystem` and
`PosedHitBodySystem`, and an anatomy that names none is posed as it was. `anim.look` and `anim.reach` are leases that give a limb its
goal, kept in the component `LimbGoals`; `PosedLimbs` keeps how far each limb has come. `ReachWithTwoBones` and `TurnChainToFace`
(`anim/LimbSolver.h`) are the mathematics, `JointRange` how far a joint turns, and `WherePlaceAppears`
(`zone/LinkedAppearance.h`) where a place is seen through one opening. `ForEachIndex` can also tell which worker runs an index.

Protocol 33: `LimbGoals` is sent. It is not saved. No scene or cooked format changes.

## v312

**A client's own player rides what the host moves.** `PawnReplayRequest` takes `Ground` (`ReplayedGround`), which the engine fills
from its new `GroundHistorySystem` (`prediction/GroundHistorySystem.h`). `PhysicsWorld` has `GetBodyMotion` and `StandBodyAt`, and
`CharacterMoverPool` and `CharacterMover` have `FindContacts`. `PhysicsQueryFilter` takes
`IncludeStatic`. See [movement.md](../gameplay/movement.md#moving-ground-on-a-predicting-client).

No save, wire, scene or cooked form changes.

## v313

**A game has a program of its own** ([launch.md](../gameplay/launch.md), "A game's own executable"). `RunShippedGame`
(`app/ShippedGame.h`) is all of it. `RunGameHost` takes the `HostArguments` its caller took, and a `HostProgram` in place of a `beforeRun`, and `ConfigureGameHost` the program's build.
`IsApplicationId` says what an id may be. `EngineContentRoot` finds `engine.spak` beside the engine's library.

**Render profiling and shader hot reload no longer change what a module sees**, so a module of a shipping build loads in an engine
built with both. `RenderLightSet::DebugView`, the raw samplers of `LightBindings` and the debug members of `MeshForwardPass` are
always there, `RenderDebugViewsAreBuilt` says whether they do anything, and `Engine` keeps its capture stores out of its header.

The templates no longer name themselves: `project.senchaproj` states `id`, `name`, `version` and `icon`. A package can state its
build in a new chunk of its table of contents, which an older reader passes over. No save, wire, scene or cooked form changes.
