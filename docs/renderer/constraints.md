# Constraints, Limits, and Traps

## Hard limits

Compile-time constants. Changing one is a multi-file change; see the sync rules
in [shaders.md](shaders.md#keeping-cpu-and-gpu-structs-in-sync).

| Limit | Value | Constant | Also declared in |
|---|---|---|---|
| Forward lights per frame | 64 | `kMaxForwardLights` | `mesh_view.glsli` `MAX_LIGHTS` |
| Spot shadow slots | 8 | `kMaxSpotShadows` | `MAX_SPOT_SHADOWS` |
| Point shadow slots | 4 | `kMaxPointShadows` | `MAX_POINT_SHADOWS` |
| Point cube faces | 6 | `kPointShadowFaceCount` | implicit |
| Active probe volumes | 8; one more waits for a slot, drawn with the hemispheric fallback until then (`WorldProbeResidency`, `presentation_tests`) | `kMaxActiveProbeVolumes` | `MAX_PROBE_VOLUMES` |
| Probe volumes per zone file | 65536; the cook refuses to write more, and the loader to read more | `kMaxVolumes` (`ProbeVolumeFormat.cpp`) | |
| Probe SH channels | 3 | `kProbeVolumeChannelCount` | `PROBE_VOLUME_CHANNELS` |
| Bindless sampled images | 1024 | `VulkanDescriptorCache::kBindlessImageCapacity` | `BindlessTextures[1024]` |
| Mesh sections | 32 | `kMaxMeshSections` | `StaticMeshComponent::SectionMask` width |
| Spot atlas extent | 2048 | `kSpotShadowAtlasExtent` | |
| Spot tile tiers | 256 / 512 / 1024 | `ShadowResolutionTier` | |
| Spot guard band | 8 texels | `kSpotShadowGuardTexels` | |
| Spot filter reach | 7 texels | `kSpotShadowFilterReachTexels`, asserted `< guard` | |
| Point face extent | 512 | `kPointShadowFaceExtent` | |
| Shadow softness clamp | 0.5 to 4.0 texels | `kSpotShadowSoftnessMin/MaxTexels` | clamped again in GLSL |
| Light images per view | 8 | `kMaxLightImages` | `mesh_view.glsli` `MAX_LIGHT_IMAGES` |
| Light image record | 112 bytes | `sizeof(GpuLightImage)`, asserted | `mesh_view.glsli` `GpuLightImage` |
| Reflection volumes with a cube | 8, those nearest the eye; the rest look as with no volume and are counted by `VolumesWithoutSlot` | `kMaxReflectionCubes`, tested by `ReflectionCaptureSchedule.TheNearestEightHaveCubesAndTheRestAreCounted` | |
| Reflection images | one cube array of 128 x 128 RGBA16F with seven levels, 8 MiB, a working cube of 1 MiB with its own, and one face's colour and depth, held from the first picture taken; none in a game without reflection volumes | `kReflectionCubeExtent`, `kReflectionCubeLevels`, `kMaxReflectionCubes`; surfaces reflect no room when they cannot be made, logged once | |
| Faces of a room's picture drawn in a frame | 1, live, 0 to 6 | `render.reflections.faces_per_frame`. Put off, counted in `reflection_faces_put_off_count` and logged at each end, when the main view, or the meshes of all of Kyusu's viewports, and the faces do not fit the frame scratch together or a shadow was dropped: `ViewScratch.ViewsBesideTheMainViewFitWholeOrNotAtAll` | |
| How far a reflection volume's picture sees | 200 m; a zone further off, or in Kyusu a block of 32 m, puts no picture out of date | `kReflectionReach`, tested by `ReflectedContent.StaysAsItIsWhenThePictureWould` | |
| View UBO size | 8064 bytes | `sizeof(MeshViewUniforms)`, asserted | |
| Push constant size | 124 bytes | `sizeof(MeshPushConstants)`, asserted | |
| Post effect push constants | 120 bytes | `sizeof(PostEffectPush)`, asserted under the guaranteed 128 | `post_effect.glsli` |
| Any push constant block | 128 bytes, Vulkan's guaranteed `maxPushConstantsSize`, and all that many AMD and Intel devices offer | `kGuaranteedPushConstantBytes` (`graphics/vulkan/PushConstantLimit.h`). `ShaderPairPipeline` (under `BufferlessPass`, both particle passes, `LinkedViewSurfacePass`, `UiDrawPass` and `ImmediatePipeline`) and `FullscreenPass` refuse a larger block at `Setup`, log an error and draw nothing; a pass that builds its own layout asserts its block against it | every `layout(push_constant)` block |
| Editor grid push constants | 128 bytes | `sizeof(GridPushConstants)`, asserted | `grid_push.glsli` |
| Joint boxes of a skinned mesh | one of 32 bytes for each joint that moves a vertex, so at most 256 and 8 KiB a mesh; a skeleton with more joints is refused when it loads | `SkinnedJointBox`, `kMaxSkeletonJoints`, tested by `SkinnedMeshBounds.TheLargestSkeletonIsBoundedToItsLastJoint` | |
| Fixed shadow memory | 20 MiB (8 atlas + 12 cubes) | derived | |
| Particle instance record | 32 bytes | `sizeof(ParticleRenderInstance)`, asserted | `particle_billboard.vert.glsl` inputs |
| Particle push constants | 32 bytes | `sizeof(ParticlePushConstants)`, asserted | `particle_billboard.vert.glsl` |
| Particle texture index | 12 bits (`0xFFF` none) | `kParticleNoTexture`, asserted above the bindless capacity (1024) | `kNoTexture` |
| Particle emissive | half float | `ParticleRenderInstance::EmissiveShape`, the compiler's bound 1000 | `unpackHalf2x16` |
| Particle quad axis | two 12-bit octahedral coordinates | `PackOctahedral` | `OctahedralUnit` |
| Particle soft edge | 1 cm steps to 2.5 m, in 8 bits | `kMaxParticleSoftMetres`, asserted to fit | `kSoftStepMetres` |
| Particle stretch | half float metres, at most half of 100 m | `max_stretch`, compiler | `unpackHalf2x16` |
| Ribbon joint life (texture v) | 16-bit unorm | `ParticleRenderInstance::EmissiveShape` high half | `particle_billboard.vert.glsl` |
| Ribbon upload | the stream plus one zeroed record | `ParticlePass::Draw` | binding 1 reads one record on |
| Mesh particle record | 32 bytes | `sizeof(ParticleMeshInstance)`, asserted | `particle_mesh.vert.glsl` inputs |
| Mesh particle turn | four 16-bit normalized quaternion components | `ParticleMeshInstance::Rotation` | `unpackSnorm2x16`, normalized |
| Mesh particle push constants | 112 bytes | `sizeof(ParticleMeshPushConstants)`, asserted | `particle_mesh.*.glsl` |
| Emitters per effect, bursts, curve keys | 8, 16, 16 | `kMaxParticleEmitters`, `kMaxParticleBursts`, `kMaxParticleCurveKeys` | compiler |
| Particles per emitter | 16384 | `kMaxParticlesPerEmitter` | compiler |
| Flipbook grid | 16 x 16 | `kMaxParticleFlipbookCells` | packed in 4 bits a side (less one), the frame in 8 |
| Linked views per frame, every depth together | 8 | `kMaxLinkedViews` | view records `kMaxRenderViews` = 9 (the main view's built in, the other 8 allocated together, 57 KiB, by the first view drawn), target slots and dependency points 8; `render.linked_views.max` is clamped to it |
| Linked view depth | 8 | `kMaxLinkedViewDepth`, asserted no more than `kMaxLinkedViews` | `render.linked_views.max_depth` is clamped to it |
| Linked-view surface record | 64 bytes | `sizeof(LinkedViewSurfaceInstance)`, asserted | `linked_view_surface.vert.glsl` inputs |
| Linked-view surface push constants | 88 bytes | `sizeof(LinkedViewSurfacePushConstants)`, asserted | `linked_view_surface.*.glsl` |
| Immediate-mode push constants (debug lines, editor overlays) | 88 bytes | `ViewPushConstants` in `ImmediatePipeline.cpp` | `colored*.vert.glsl`, `editor_wideline.vert.glsl`, `editor_solid.vert.glsl` |
| Linked-view target side | 16 to 4096 pixels | `LinkedViewTargetSize` | |
| Opening cut record | 64 bytes | `sizeof(OpeningCut)`, asserted | `mesh_view.glsli` `OpeningCut` |
| Tint of a drawn mesh | 8 bits a channel, the colour stored as its square root, and the glow as RGB9E5 | `PackedMeshTint` | `mesh_material.glsli` `TintCovering`, `TintGlow` |
| Tint flashes at once | 256; one more ends the one with the least time left, unreported. Held tints are not counted | `MeshTints::kMaxFlashes` | `MeshTints.PastTheLimitTheFlashThatEndsSoonestGivesWayAndNoHeldOneDoes` |
| Depth of an opening's cut | 1 mm either side of its plane, and eight float spacings at its farthest coordinate, taken as at least 200 m (0.12 mm; 2 mm at 4 km): a face along the plane that lies nearer it inside the opening is not drawn | `MakeOpeningCut` | `mesh_material.glsli` `LiesInOpening` |
| One step of depth, float | 0.0003 mm at 3 m and 0.006 mm at 100 m in perspective with the game's planes; 0.06 mm at the near plane of an orthographic view of the same depth | `math/ClipDepth.h` | [depth.md](depth.md), "Resolution" |
| Carried eye to exit plane | nearer than the main camera's near distance (1 cm when it names none), the view keeps the main projection instead of clipping at the plane | `NearPlaneDistance`, `kLinkedViewMinPlaneDistance` | |

Runtime budgets, all cvars: `render.shadow.max_spot` (8),
`render.shadow.max_point` (4), `render.shadow.max_views_per_frame` (12),
`render.shadow.min_invalidated_views_per_frame` (1),
`EngineGraphicsConfig::FrameScratchBytesPerFrame` (3 MiB per slice),
`EngineGraphicsConfig::SkinnedPoseDispatchesPerFrame` (128),
`EngineGraphicsConfig::FramesInFlight` (2), `render.particles.max_instances`
(65536 particles drawn per frame, quads and ribbon joints) and
`render.particles.max_mesh_instances` (16384 mesh particles drawn per frame).

### Linked views

Each has a default, an overload behaviour, a counter and a boundary test.

| Limit | Default | Set by | Past it | Counted in | Tested by |
|---|---|---|---|---|---|
| Linked views per frame, every depth together | 4: two facing pairs at two levels each, or one corridor four deep; each view is a culled extraction and a forward pass over its scissor, about 7 microseconds of GPU time and 1.2 of extraction for each further one in a small scene at 1280x720 (`docs/plans/evidence/spatial-portals/nested-view-cost/`) | `render.linked_views.max`, live, 0 to 8 | the requests with the least of the screen draw the flat surface in the view they are seen in, deepest levels first since each is smaller than the view it is seen in; the budget is also bounded by `kMaxLinkedViews`, which the records hold, and is zero with no target extent, so no chosen request goes without a record, and one that did would be counted with these | `linked_views_dropped_count`; logged once at each end of a run of frames with drops | `LinkedViewSelection.PastTheCapTheLowestRankedAreDrawnFlatAndCounted`, `.AFacingPairShowsAChainAsDeepAsTheBudgetAndTheDepthAllow`, `LinkedViewExtraction.EveryRequestIsAViewOrCountedPastTheCap` |
| View depth | 4: a view inside a view, to three levels inside the first | `render.linked_views.max_depth`, live, 1 to 8; 1 is one hop, choosing exactly the views the one-hop selection chose at the same `render.linked_views.max` | deeper apertures draw the flat surface | `linked_views_depth_limited_count`, not a drop | `LinkedViewSelection.AFacingPairShowsAChainAsDeepAsTheBudgetAndTheDepthAllow` |
| Nested projected area | 0.001 of the screen, about 2,000 pixels at 1080p: smaller than that a level does not read as a place | `render.linked_views.nested_min_area`, live, 0 to 1; levels below the first only | the flat surface | `linked_views_below_area_count`, not a drop | `LinkedViewSelection.TheNestedAreaFloorEndsAChainWhereItsLevelsGrowTooSmall` |
| A view inside one not drawn whole | none: a view is drawn only into the target of a view drawn whole | structural | the inner view draws nothing and reserves no scratch | `linked_views_dropped_count`, its own cause in the log | `LinkedViewScratch.AViewInsideOneNotAdmittedWholeIsDroppedWithoutTakingScratch`, `LinkedViewDrawPlan.ViewsRecordAfterTheViewsSeenInThemAndOnlyInsideAViewDrawnWhole` |
| Target scale | 1.0 | `render.linked_views.scale`, live | clamped to 0.25..1, each side to 16..4096 | `linked_view_target_pixels_count` | `LinkedViewTargetExtent.IsTheMainExtentScaledAndClamped` |
| Target bytes | extent x (8 + depth texel bytes) per view drawn, at every depth, at scale 1: about 32 MiB for one 1920x1080 view with a 64-bit depth, 24 MiB with a 32-bit one, so 127 MiB or 95 MiB at the default four views and 253 MiB or 190 MiB at eight; about 127 MiB or 95 MiB (133 MB or 100 MB) for one 3840x2160 view, so 506 MiB or 380 MiB at four views and 1013 MiB or 759 MiB at eight. The default rose from 2 to 4, which doubles the worst case for a game with links: 63 MiB to 127 MiB at 1080p, 253 MiB to 506 MiB at 2160p, with a 64-bit depth | derived from the budget and the scale | a view whose target cannot be made draws flat, holds no frame scratch, and the views inside it are not drawn | `linked_view_target_bytes`, `linked_view_targets_resident_count`, `linked_views_dropped_count` | `LinkedViewScratch.AViewWithoutATargetReservesNoScratchForItselfOrTheViewsInsideIt`; windowed: `GoldenImage.ALinkedViewChangedWhileLiveRecovers` |
| Particle viewers | not a cap: the presented camera plus every request of a selection with the whole budget, so at most 1 + 2 x active links x (1 + `kMaxLinkedViews`), 1 + 18 per active link; 1 + 2 per link at `max_depth` 1. Each costs a distance check per anchored effect per update and, for a pausable effect no earlier viewer may see, a frustum test, so the update grows with effects x viewers | derived from the active links and the `render.linked_views.*` settings | nothing is dropped: the bound is the links' | not counted; the renderer's own requests are `linked_views_requested_count` | `LinkedViewParticleViewers.AFacingPairHasAViewerAtEveryLevelTheRendererMayDraw` |
| Projected area | 0 (any nonzero share) | `render.linked_views.min_area`, live | no request: the flat surface | `linked_views_below_area_count`, not a drop | `LinkedViewSelection.BelowTheAreaThresholdTheApertureIsDrawnFlat` |
| Displaced entities | 256 group members (each member of a crossing group counts, not each projectile) stored in one zone and standing in another; every view's collection (mesh, light and caster extraction) is at most that many checks, and its stray set at most that many entities | `kMaxDisplacedEntities` (`zone/DisplacedEntities.h`), fixed | a crossing group past it is not recorded and is drawn only by views of the zone storing it; logged once at each end of a run of frames with refusals | `DisplacedEntities::Refused` | `DisplacedEntities.AtTheLimitAGroupIsRefusedWholeCountedAndLoggedOnceAtEachEnd` |
| Straddling reach | 2.5 m: a root whose presented origin stands within it of an aperture's plane and rectangle is tested for straddling; its meshes may reach any distance | `kStraddlingRootReach` (`math/geometry/3d/ApertureFrame.h`), fixed | a root standing farther is drawn whole even if its mesh reaches through | not counted (`docs/deferred.md`, "Meshes reaching past the mover reach") | `StraddlingMeshes.ARootFartherThanTheMoverReachIsNotConsideredEvenIfItsMeshReachesThrough` |
| Recent link exits | 256 roots that came out of a one-way end and stand within the reach of it | `kMaxRecentLinkExits` (`zone/RecentLinkExits.h`), fixed | a root past it is not recorded and is drawn whole while it steps out of that end; logged once at each end of a run of frames with refusals | `RecentLinkExits::Refused` | `RecentLinkExits.PastTheLimitARootIsRefusedAndCountedAndARecordedOneIsStillReplaced` |
| Light images per view (lights carried through links) | 8: 896 bytes of the view block, which has 512 bytes left under its budget | `render.light_images.max`, live, 0 to `kMaxLightImages` | the lowest ranked are not drawn (`docs/renderer/linked-lights.md`, "Choosing"); ordinary lights keep their 64 slots either way | `light_images_dropped_count`, of `light_image_candidates_count`; logged once at each end of a run of frames with drops | `LightImageCap.ImagesPastTheCapAreDroppedCountedAndLoggedOnceAtEachEnd`, `.ImagesNeverTakeAnOrdinaryLightsSlot` |
| Shadowed light images per frame | 2, one spot atlas tile each, after every ordinary light's; an ordinary light not asked for in 30 frames may lose its slot to one | `render.light_images.max_shadowed`, live, 0 to `kMaxLightImages` | drawn without their shadow, as is an image ordinary lights leave no slot, tile or view for (`docs/renderer/linked-lights.md`, "Shadows") | `light_image_shadows_denied_count`; logged once at each end of a run of frames with any | `LightImageCVar.TwoImagesCastShadowsUnlessTheCVarSaysOtherwise`, `LightImageShadowRequests.ImagesWithoutTheirShadowAreReportedOnceAtEachEnd`, `LightImageShadowSlots.OrdinaryLightsGetExactlyWhatTheyWouldWithoutAnyImage` |
| Slope of a shadowed light image's light | 8 m aside per metre from the aperture's plane | `kSteepestShadowedImageSlope` | steeper light is not carried, whether or not the image holds a tile | not reported: it follows from where the light stands | `LightImageShadowView.AnImageLosesOnlyTheLightTooSteepForAMap` |
| Openings cut out of walls, per view | 16: the eight a view can be behind, and as many flat; 1 KiB of the view block | `kMaxOpeningCuts` (`render/OpeningCut.h`), fixed | openings with a view behind them are cut first; a flat one past the limit is closed, its surface not drawn and its wall whole | `linked_openings_closed_count`; logged once at each end of a run of frames with closed openings | `OpeningCut.AQueueHoldsSixteenAndRefusesTheNextThatTouchesAMesh`, `LinkedViewExtraction.OpeningsPastTheCutsOfAViewAreClosedCountedAndLoggedOnceAtEachEnd` |
| Copy of the opaque scene | one image, 8 bytes a pixel (16 MiB at 1920x1080), held only while a surface that reads it is in view | `PresentationTarget::AcquireSceneCopy`, the scene's size | without it a fluid's surface bends nothing, and fluids and polished surfaces mirror their rooms' pictures | `render.refraction` turns it off | `BlendedSceneReads.AreWhatTheShadersOfTheItemsInViewRead` |
| What surfaces mirror of the screen | one image of half the scene's width and height, 8 bytes a pixel (4 MiB at 1920x1080), held only while a surface that reads it is in view; and in the frame scratch a view block and an instance for each such surface | `PresentationTarget::AcquireMirrored`, `kMirroredImageDivisor`; `MirroredScratchNeed` in the Optional pool, which linked views leave free for every blended item of the main view, whether it mirrors or not | drawn only where it leaves the blended surfaces their own scratch. Without the image a surface mirrors its room's picture, and without the scratch the ambient light | failures of the scratch tag `mirrored_instance_data`; `render.reflections.on_screen` turns it off | `MirroredFits.OnlyWhereTheBlendedItemsKeepTheirRoom`, `LinkedViewScratch.TheMainViewReservesWhatItMirrorsAsOptional` |
| Polished surfaces drawn again | a view block, and an instance for each opaque item of the main view that may be polished | the same need and pool, which linked views leave free too | the same rule: without that room, or without the copy of the scene, polished surfaces show their room's picture. They draw before the particles, which share the pool and then drop what no longer fits | the same scratch tag; `render.reflections.polished_on_screen` turns it off | `LinkedViewScratch.TheMainViewReservesItsPolishedItemsAsOptional` |
| Fluid ripple map | 32 m square, 512 x 512 texels, in four images (4.4 MiB), held only while there are waves | `FluidRippleMap` (`render/FluidRippleMap.h`), `MAP_TEXELS` and `TEXEL_METRES` in `fluid_ripple_state.glsli`, fixed | a wave dies at its edge, and is not shown over the last tenth | not counted: it changes only how fluid looks | `FluidRippleMap.ItPutsAWorldPointOnTheTexelItsWavesAreDrawnAt` |
| Fluid ripple steps a frame | 4, of a sixtieth of a second | `FluidRippleClock::kMostSteps`, fixed | under 15 frames a second the waves run slow | not counted, as above | `FluidRippleClock.ASlowFrameRunsNoMoreThanItsMostAndLosesNoImpulse` |
| Area of one fluid surface, in its cells | 65536, from 0.1 to 4 m across | `kMaxFluidSurfaceCells` (`level/src/document/FluidSurfaceGrid.h`), fixed | cut into wider cells | warning `fluid.surface.cell` at cook | `FluidSurfaceGrid.ALakeIsCutCoarserThanAskedRatherThanIntoTooManyCells` |
| How far a wave moves a fluid's surface | 0.25 m up or down | `kFluidWaveReach` (`render/EngineMaterialShaders.h`), `WAVE_REACH` in `sencha_fluid_surface.vert.glsl` | held at that | not counted: it is a look | `FluidVolumeCookTest.TheSurfacesBoundsHoldItsWaves` |
| Pushes on fluids kept | 64, for half a second | `FluidImpulses::kCapacity`, `kKeptSeconds`, fixed | the weakest goes | not counted, as above | `FluidImpulses.PastItsCapacityTheWeakestGoes` |
| Linked-view surfaces per record | 16 (`kMaxOpeningCuts`) of 64 bytes: 1 KiB in the World pool, whose floor is 401 KiB (400 KiB of instances) | `EngineGraphicsConfig::ScratchWorldFloorBytes` | past the floor surfaces take shared bytes; a record whose surfaces cannot be given scratch, or whose pipeline did not build, draws none and leaves holes | `linked_surfaces_missing_count`; logged once at each end of a run of frames with missing surfaces | `LinkedViewFeatures.SurfacesThatAreNotDrawnAreCountedAndLoggedOnceAtEachEnd`, `LinkedViewScratch.OptionalWorkThatFillsTheSliceLeavesTheSurfacesTheirRoom` |
| Main view-uniform floor | 72 KiB, eight 8064-byte blocks with their worst padding: each queue of a view takes one for its opaque items and its decals, and one for its blended items | `EngineGraphicsConfig::ScratchViewFloorBytes` | the main view's block and three linked views' fit the floor; further linked views take theirs from the shared pool, and one that does not fit beside the main view sheds its particles and decals, then, if what the main view cannot be drawn without would be unservable, is dropped | `linked_views_dropped_count`, `particles_dropped_from_linked_views_count` | `LinkedViewScratch.TheDefaultViewFloorHoldsTheMainViewAndThreeLinkedViews`, `.ViewsAreAdmittedBesideTheMainViewAndTheViewsBeforeThem` |

Dropping logs once when it starts and once when it stops. Particles in a linked
view take what the main view left of `render.particles.max_instances`; the rest
are dropped farthest first and counted in
`particles_dropped_from_linked_views_count`. See [linked-views.md](linked-views.md#limits).

Particle runtime limits, all cvars, the first four fixed at startup:
`particles.capacity` (65536 living particles, 41 bytes each, rounded up to
whole blocks), `particles.block_size` (32), `particles.max_effects` (1024),
`particles.max_spawn_requests` (256), `particles.max_step` (0.1 s, live),
`particles.max_collision_rays` (1024 cosmetic collision rays per frame, about 0.7 ms on the benchmark machine, live,
shared fairly), `particles.max_contact_effects` (32 per frame, live) and
`particles.max_contact_marks` (32 per frame, live; see [Marks](#marks)). The
level of detail's `particles.pause_unseen` (on) and
`particles.far_distance_scale` (1) are live settings, not limits: they skip
steps and thin emission and refuse nothing. Each
refuses and counts past itself; see
[particles/runtime.md](../particles/runtime.md#limits) and
[particles.md](particles.md#budget-and-scratch).

### Debug lines

| Limit | Default | Set by | Past it | Counted in | Tested by |
|---|---|---|---|---|---|
| Lines of `physics.debug.draw` | 12,288, 672 KiB: about half of the 1279 KiB of scratch that every optional draw shares, so that other channels' lines and decals keep room | `kMostPhysicsBodyLines` (`debug/PhysicsBodyLines.h`), fixed | the shapes farthest from the eye are not drawn | `PhysicsBodyLinesSystem::LeftOut`; logged once at each end of a run of frames with any | `PhysicsBodyLines.WhatIsNearestTheEyeIsDrawnUntilTheLinesRunOutAndTheRestIsSaidOnce` |
| One immediate-mode submission: debug lines, editor overlays | none of its own: what the shared scratch still has | structural (`ScratchTag::ImmediateVertices`, Optional pool) | the whole lines or triangles from its front that fit are drawn, and the rest are not | logged by `ImmediateBytePipeline` once at each end of a run of frames that lost some, with how many, and counted with the scratch failures of the frame | `FrameScratchRing.ElementGrantsShrinkToWhatTheSliceHolds` for the grant, `FrameScratchRing.APartialGrantCountsAsAFailureWhereTheRestIsDropped` for the count, `ImmediatePipeline.WhatIsDrawnAloneIsAWholePrimitive` for where it is cut |

### Decals

| Limit | Default | Set by | Past it | Counted in | Tested by |
|---|---|---|---|---|---|
| Decal instances | none of their own: 80 bytes each of the frame scratch's shared space, 1279 KiB at the default slice, about 16,000 of them in all the views together when nothing else asks for it | structural (`ScratchTag::DecalInstanceData`, Optional pool) | the highest orders go first. The opaque world, blended meshes such as glass, and linked views lose nothing to a decal: opaque meshes and links' surfaces are served before decals, decals leave the room their view's blended meshes need, and a linked view short of room sheds its own decals and particles and is not dropped for the main view's. Billboard particles draw after decals from the same space, so they can lose to them. Kyusu's viewports share one slice, and each keeps room only for its own blended meshes | `decals_dropped_count`, `RenderFrameHealth::DecalsDropped`; logged by the renderer once at each end of a run of frames that lost some, whether a game's views, a Kyusu viewport, a thumbnail or a preview lost them | `DecalsThatFit.StopWhereTheBlendedItemsRoomBegins`, `LinkedViewScratch.DecalsPastTheSliceCostNoView`; windowed: `DecalScratch.DecalsLostToAFullScratchCostNoLink` |
| Triangles kept in main memory for decals to be cut from | 32 MiB for every loaded mesh together, about 400,000 triangles | `decals.max_receiver_bytes`, live from the next mesh loaded, 0 to 1 GiB | a mesh that does not fit keeps none until it is loaded again, and no decal can be cut from it while the game runs or shown on it in Kyusu; it draws the same, and decals cooked into a level are untouched. Meshes are served in the order they load | not in the capture: a loaded mesh either has them or has not (`StaticMeshCache::Triangles`); logged when the first is refused, naming it, and with how many were when no refused mesh is left | `StaticMeshCacheTest.TrianglesAreKeptAtTheLimitAndRefusedOneByteUnderIt`, `.RefusalsAreLoggedOnceAtEachEnd` |
| Runs of one decal material, at one order on one surface, that one mesh draws | 32: decals next to each other in the document that share a material are one run | `kMaxMeshSections` (`assets/static_mesh/MeshGeometry.h`), fixed | the cook makes another mesh for the rest. All are drawn, but which of the two meshes lies on top is not promised | warning `decal.crowded_order` at every cook of the level | `DecalCookTest.RunsOfMaterialsPastAMeshsSectionsGoToASecondMeshWithAWarning` |
| Decals that one lies over at one place | 3, which with it is the four layers measured below | `kMostDecalsUnderOne` (`document/DecalCrowding.h`), fixed, Kyusu only | nothing is refused or left out | a warning in Kyusu's problem list, naming the decal | `DecalCrowding.OneOverThreeOthersIsWithinWhatIsMeasuredAndOneOverFourIsNot` |
| Triangles Kyusu keeps of brushes, for decals to be cut from | none: they follow the brushes in the open documents, at the 50 to 85 bytes a triangle below, about 1 KiB for a box | structural (`BrushBakedMesh::Triangles`), Kyusu only | nothing to exceed: each goes with its brush's baked mesh | `BrushBakeCache::RecordCount` | |

No number of overlapping layers is refused: a designer pays for them in time, and Kyusu warns past the four measured. Each decal
lights its pixels again, so the cost follows the pixels covered and not the number of decals.

| Decals over a wall that fills the view | Opaque pass, GPU | Against the bare wall | Spread of the five runs | Recording it, CPU |
|---|---|---|---|---|
| none, baked light | 0.081 ms | | under 0.001 ms | 0.012 ms |
| one placed layer, baked light | 0.175 ms | +0.09 ms | 0.002 ms | 0.015 ms |
| two placed layers, baked light | 0.268 ms | +0.19 ms | 0.001 ms | 0.016 ms |
| four placed layers, baked light | 0.457 ms | +0.38 ms | 0.002 ms | 0.019 ms |
| none, baked light, in a room of six lights | 0.104 ms | | 0.001 ms | 0.012 ms |
| one layer without a lightmap, lit by the six | 0.310 ms | +0.21 ms | under 0.001 ms | 0.016 ms |
| two layers without a lightmap, lit by the six | 0.515 ms | +0.41 ms | under 0.001 ms | 0.019 ms |
| four layers without a lightmap, lit by the six | 0.924 ms | +0.82 ms | 0.010 ms | 0.021 ms |

A placed layer that fills the view, over a wall with baked light, costs 0.09 ms, a little more than the bare wall. The lower four rows
are for a decal on something that has no lightmap, where each pixel is lit by the lights themselves. Its room had six
lights in view and the upper one three, so the two sets do not say what a lightmap alone saves. The decals have a normal
map and the walls are plain. On the reference tier, by the threefold factor used under "Measured state", a layer is about
0.3 ms of MainColor's 6.0 with a lightmap and 0.6 ms without.

Measured 2026-12-23 on an RTX 4060 laptop GPU, windowed at 1920x1052 (`SENCHA_WINDOW_SIZE=1920x1080`), Debug build with
validation off, so the CPU column is an upper bound. Each figure is the median of five interleaved runs' medians, over
the last 400 of 900 uncapped frames, after a run that warmed the pipeline cache. The CPU figures varied by up to 0.003 ms from
run to run. No run dropped a decal or an instance. The upper rows are the render host in `levels/bench_decal_layers` with
`render_host.camera.pose` at `1.5,3,Z,90,0`, where Z is 0 for the bare wall, then -14, -28 and -42 for one, two and four layers. The lower
rows came from decals the test host laid while it ran, before a level could hold any, and that figure is gone.

**What the kept triangles cost.** 50 to 85 bytes a triangle, more where vertices are shared less: 28 for each vertex, 17
for each triangle and about 24 for its share of the tree.

| Meshes | Triangles | On the GPU | Kept | Reading them on the loading thread | And building what is kept |
|---|---|---|---|---|---|
| Loss Function's largest level, `Z-Sanctum-Lunge`: 9 | 3,426 | 309 KiB | 282 KiB | 0.14 to 0.19 ms | +0.4 ms |
| Every static mesh of Loss Function: 327 | 21,405 | 1.6 MiB | 1.5 MiB | 1.6 ms | +1.7 ms |
| One dense grid: 1 | 980,000 | 36 MiB | 47 MiB | 37 ms | +206 ms |

The default holds that level more than a hundred times over and the whole game twenty times, so it is there for a mesh nobody
meant to load, as the third row is. Measured 2026-12-23, compiled with -O2, from copies of the cooked meshes given to
`StaticMeshAssetLoader` with and without a cache; no level was opened, because a process that draws nothing loads no mesh.
Each time is the best of 41.

### Marks

What [play leaves on surfaces](decals.md#marks). A piece is what a mark puts on one section of one thing, and is one draw. The
machine that presents holds them; a server holds none. Each run of frames that reaches a limit is logged once at each end, with how
many marks it cost (`DecalMarkReport`); it ends after 600 frames with room.

| Limit | Default | Set by | Why that | Past it | Counted in | Tested by |
|---|---|---|---|---|---|---|
| Living pieces | 768 | `decals.max_pieces`, 0 to 8192, live, though a run counts no higher than it started with, for the slots are made then | the cost below | the oldest marks go at once, whole, those particles left before any other; a mark with more pieces than the setting is not left, and counted with them | `decal_mark_pieces_count`; logged | `DecalMarkLimits.PastTheMostPiecesTheOldestGoes`, `DecalMarks.TheMostPiecesCanFallWhileTheGameRunsAndNotRisePastWhereItStarted` |
| Marks in one pile: on one thing, with centres nearer than half the smaller one's width | 4 | `decals.max_overlap`, 0 to 64, live | the four layers measured under [Decals](#decals) | the oldest of that pile goes, one that particles left before any other | logged | `DecalMarkLimits.PastTheMostOverlapTheOldestOfThatPileGoes`, `DecalMarks.OnesHalfTheSmallersWidthApartDoNotCountAsAPile` |
| New pieces in a frame | 64 | `kMostNewDecalPieces`, fixed | bounds the cutting and writing of a frame, and the slots kept for frames under way | the rest wait for the next frame, in the order they were left, those of particles last | `decal_marks_waiting_count` | `DecalMarkLimits.PastAFramesShareTheRestWaitForTheNext`, `.FramesWithNoImageMakeNewOnesWaitAndLoseNone` |
| Marks waiting | 128 | `kMostWaitingMarks`, fixed | two frames' share; a mark that lands later than that is late | the new one is refused, and `Leave` says so; but one not of particles takes the place of the newest of theirs | `decal_marks_refused_count`; logged | `DecalMarkLimits.PastTheMostWaitingOneIsRefused` |
| Pieces in one mark | 4, of 32 vertices and 96 indices each | `kMostPiecesInMark`, `kDecalSlotVertices`, `kDecalSlotIndices`, fixed | a hole on a flat wall is one; one round a corner between two things, two to four | the mark is refused: it lies on a surface too detailed for its size | `decal_marks_refused_count`; logged | `DecalMarkLimits.PastTheMostPiecesInAMarkItIsRefused`, `DecalPieces.OnePieceTooManyRefusesItAll` |
| Slots | 768 + 64 for each frame in flight, 2 KiB each: 1.75 MiB with two frames, 2 MiB with four | structural (`DecalSlotsFor`), made once, at the first frame | a slot given up may be drawn from until its frame retires | cannot run out while frames begin. While none does, new marks wait as above | none | `DecalSlotPool.ThereAreEnoughForEveryFrameToReplaceItsWholeShare`, `DecalMarkLimits.ACrowdOfThemDyingMakesNoNewOneWait` |
| Marks from particles in a frame | 32, for every emitter together | `particles.max_contact_marks`, live, 0 to 4096 | most are one piece, of the 64 that may land in a frame | the rest are refused; contact effects have a number of their own, so neither uses up the other's | `particle_contact_marks_refused_count`; logged | `ParticleContactMarks.MarksAndEffectsEachStopAtTheirOwnLimit` |

**Particles' marks are the optional work here, and degrade first.** Their own limit bounds what a frame's contacts ask for. Under the
shared limits each row's rule is the same ([decals.md](decals.md#which-gives-way)): a mark from particles takes room only from
others of its kind and gives its own to any. So however many strike, a weapon's hole lands in the frame it would have
landed in and stays as long as it would have (`ParticleContactMarks.ABurstOfThemCostsAWeaponNoneOfItsHoles`,
`DecalMarkLimits.OptionalOnesLiveOnlyInTheRoomWantedOnesLeave`, `.OptionalOnesOverAWantedOneLeaveIt`,
`.AWantedOneWaitsBehindNoOptionalOne`). Making room looks through the living marks once for each that goes, as the pile's limit
always did.

A mark drawn is an instance like a placed decal's, so past the frame scratch the newest marks are lost first, then placed decals, and
nothing else is. A linked view short of scratch loses all its decals and marks at once.

Measured 2026-12-24 with the `profile` preset (Release, `-O3`), validation off, on an RTX 4060 laptop at 1920x1052: `render_host`
showing `golden_linked_views` with 768 pieces on one wall (`render_host.marks crowd`), against the same view without them. Medians of
the last 400 of 900 uncapped frames, over five runs of each, taken in turn. No frame counted dropped, waiting or refused work.
Other programs kept the machine at a load average of 7 to 8. A second set of five agrees within 0.02 ms in the main view.

| Added by 768 pieces, ms | CPU | GPU |
|---|---|---|
| In the main view | 0.15: `Extract/Meshes` 0.06, `Record/ForwardOpaque` 0.07, `Extract/DecalMarks` 0.02 | 0.08 |
| ...and 1,509 more through eight linked views | 0.69: `Extract/LinkedViews` 0.43, all recording 0.18, the rest as above | 0.11 |

So a piece costs about 0.2 µs of CPU and 0.1 µs of GPU in the main view, where the budget was 0.5 and 1 ms for them all, and each
stays a draw of its own. Integrated graphics has not been measured.

Finding the point a mark lies on (`MeshTriangles::NearestFacing`) took 3.5 µs in the worst mesh tried, 20,000 triangles under
an uneven scale, so a frame's 64 marks spend at most about 0.2 ms there.

## Device floor

The renderer refuses to run on a device missing any of these. See
[vulkan-backend.md](vulkan-backend.md#device-selection-floor) for the full list
and the reason each is required.

- Vulkan 1.3 with `synchronization2`, `dynamicRendering`,
  `shaderDemoteToHelperInvocation`
- The Vulkan 1.2 descriptor-indexing set including
  `descriptorBindingSampledImageUpdateAfterBind` and
  `shaderSampledImageArrayNonUniformIndexing`
- `samplerAnisotropy`, `textureCompressionBC`, `imageCubeArray`, `depthClamp`
- `VK_KHR_swapchain`

`shaderClipDistance` is optional: without it, the halves of a mesh straddling a
link discard their fragments behind the plane instead of being clipped
([straddling-meshes.md](straddling-meshes.md#clip-method)).

`VK_KHR_present_id` and `VK_KHR_present_wait` are optional. They only estimate
latency and never pace a frame; without them the timing sample reports no
latency estimate and no late present wait (`frame.md`, Pacing).

There is one build, and it always contains the renderer. A headless process never
creates it and needs no Vulkan loader ([building.md](../building.md#headless)).

## Invariants

These are the rules a change to the render layer must not break.

1. **The backend never reads live ECS state.** Extraction copies values into
   transient render-domain structures before any command is recorded.
2. **One pipeline family, selected by data.** New visual behavior enters through
   material data, cvars, components, or specialization constants, not through a
   parallel pipeline or a new code path per scenario.
3. **Features cache service pointers in `Setup`.** No service lookup in the hot
   draw path.
4. **Every Vulkan object freed at runtime routes through the deletion queue.**
   Never call `vkDestroyX` or `vmaDestroyX` directly on a resource that a frame
   in flight could still reference.
5. **`GraphicsServices` member order is the teardown order.** Do not reorder
   members, and do not introduce a shutdown sequencer to compensate.
6. **The shadow feature registers before the mesh feature.** Set 2's layout must
   exist before the forward pipeline layout is built, and the offscreen phase
   must record before the main color phase reads its targets.
7. **Slot records describe what was rendered, not what was requested.** Never
   publish a shadow record for content that was not drawn with it.
8. **Scheduling and selection are deterministic.** No unordered container
   iteration, no address-derived ordering, no time-seeded randomness anywhere in
   extraction, selection, or arbitration. Ties break on `RenderEntityKey`.
9. **Counters accumulate at run granularity, unconditionally.** Only the copy
   into `RenderStats` is gated on the instrumentation bundle.
10. **A frame that dropped work must say so.** Any path that abandons draws sets
    `Skipped` and counts the dropped instances.
11. **The render layer reaches the OS only through SDL, VMA, and the Vulkan
    loader.** Guarded by `scripts/check_render_portability.sh`.

## Traps

Things that look fine and are not.

### `TOP_OF_PIPE` as a first synchronization scope

`TOP_OF_PIPE` names no stage, so a barrier using it as the source scope has an
empty first scope and orders nothing. This shipped once: the per-frame depth
barrier meant to order consecutive frames' depth writes named `TOP_OF_PIPE` with
a zero access mask, and one depth image serves every frame in flight while a
frame only waits on the fence two slots back. Name the real stages and accesses.

### The single frame descriptor set

There is one set 0 and both passes write its buffer range in `Setup`. The last
writer wins. See
[vulkan-backend.md](vulkan-backend.md#the-frame-ubo-range-trap).

### Host-visible does not mean coherent

`VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE` asks for write-combine
friendly memory and says nothing about coherency. The frame scratch writes
through its mapped pointer and submits without flushing, so
`VulkanBufferService` requires `VK_MEMORY_PROPERTY_HOST_COHERENT_BIT`
explicitly. Removing that requirement works on every local driver and corrupts
every per-frame uniform on one that exposes a non-coherent host-visible type.

### Undefined image contents are not "whatever, it gets cleared"

A freshly created depth target that is sampled before any view has rendered into
it reads differently on different drivers. `LightBindings::CreateCleared`
clears the atlas and cube pool to the far plane and leaves them in the sampled
layout at creation, precisely so a frame with zero shadow views still samples
defined memory.

### Partial scratch grants are prefixes, not gaps

`AllocateVertexElements` can return fewer elements than asked for. Both passes
treat the grant as a prefix of the draw order and clip runs to it. Treating it
as a sparse set would draw instances against the wrong transforms.

### `Aabb3d::Extent()` is the half extent

Not the full size. This has bitten bake and bounds code before.

### `GetGpuImage` is not stable across hot reload

`TextureCache::ReloadInPlace` swaps the entry's image. Anything holding a view
or descriptor built from it must re-check each frame.

### Sort key bits are truncated

The material and mesh fields in the opaque sort key are masked to 12 and 20 bits
(bit 52 above the material says whether the item is clipped: a half, or cut at an opening).
Run merging therefore compares the actual item fields, never the key. Do not
"optimize" run detection to compare keys. A material past slot 4095 shares a key
with a lower one: the two interleave and draw as separate runs, and the bits above
the field are never touched (`RenderQueueSortKey.AMaterialPastTheTwelveBitFieldNeverReachesTheBitsAboveIt`).

## Determinism

The render path must produce identical CPU-side output for identical input:

- Light selection sorts by score with a `RenderEntityKey` tie-break.
- Shadow scheduling orders by frame stamp, pool, then slot index. All three
  comparisons are total.
- Atlas allocation scans nodes in Morton order, so identical request sequences
  produce identical placements.
- Caster bounds are quantized to 1/16 world unit before diffing, so
  float noise in transform propagation cannot masquerade as movement.
- The caster diff is a sorted merge, not a hash-set difference.

Nothing in the render layer spawns threads. Extraction, arbitration, recording,
and submission all run on the frame thread. Probe residency mutations happen at
the async drain point, on the same thread, earlier in the same frame.

## Portability

The renderer builds and runs on Windows: a MinGW cross-build
(`cmake/toolchain-mingw64.cmake`) renders the bench scene under Wine with
per-frame counters identical to Linux. CI has a Windows leg.

Known portability rules, each guarded by `scripts/check_render_portability.sh`:

- No POSIX-only headers or APIs in the render layer.
- No assumptions about `long` width or struct packing.
- Nothing may reach the OS except through SDL, VMA, and the Vulkan loader.

One Windows-specific defect has been fixed and is worth remembering: an AVX
stack-alignment crash in the MinGW build. Over-aligned locals in code reached
through a callback whose ABI does not guarantee 32-byte stack alignment will
fault.

### The dead instrument

**Vulkan synchronization validation does not report on the development
machine's layer build.** A negative control (a deliberately deleted barrier)
produced core-validation layout errors and zero `SYNC-HAZARD` lines across three
enabling paths. Any claim that a change is "syncval clean" must first re-prove
the instrument with that same negative control. Treat a clean syncval run here
as no evidence at all.

## Performance budgets

Reference target: 1920x1080, GTX 1060 / RX 580 class, 60 fps, total GPU frame
under 12 ms. These are the numbers the counters are read against.

| Item | Budget |
|---|---|
| MainColor GPU, representative room, lights + shadows + probes | <= 6.0 ms |
| Shadow phase GPU, steady state (caches warm) | <= 0.3 ms |
| Shadow phase GPU, worst invalidation frame (view clamp active) | <= 2.5 ms |
| One 512 spot view | <= 0.15 ms |
| One point cube update (6 faces, per-face cull) | <= 0.8 ms |
| Probe sampling added fragment cost | <= 0.3 ms full screen (measured 0.04 to 0.06 on a 4060) |
| Shadow memory | 20 MiB fixed |
| Probe memory per zone, default density | <= 2 MiB (typical room around 50 KiB) |
| Frame UBO | <= 8 KiB (16 KiB hard line). Currently 8064 bytes, one block per half of a view's queue that draws |
| Frame scratch slice | 3 MiB by default, with per-consumer floors (`vulkan-backend.md`, Frame scratch) |
| CPU extraction (meshes + lights + casters) at 5k queue items | <= 1.2 ms |
| Caster table diff, 3k casters, on-change slots resident | <= 0.10 ms |
| `ShadowResidency` plus probe residency CPU | <= 0.15 ms |
| Instrumentation, mode Off versus compiled out | statistically indistinguishable |
| Instrumentation, Counters mode CPU | <= 0.05 ms |
| Instrumentation, Gpu mode CPU plus GPU | <= 0.10 ms |
| Capture ring memory (Capture mode only, lazily allocated) | <= 16 MiB default |
| Visible lights after cull | <= 24 typical, 64 hard cap |

### Measured state

Two evidence passes, both on an RTX 4060 laptop (not the reference tier), with
readings scaled by a conservative 3x throughput factor where a reference-tier
number is quoted.

**GPU budgets (2026-07-21, `docs/plans/evidence/render-3c-review/`).** Every row
of the table above passes and no escalation trigger fires. Representative
content measures 0.45 ms MainColor median with 7 visible lights against a 6.0 ms
budget and an 8 ms escalation trigger. The deliberate 64-light stress scene
reaches roughly 9 ms scaled only at p95 with every light visible, which the
earlier point-light-cost evidence already ruled a content-design wall: the cap
is a correctness boundary, not a target workload. Steady-state shadow phase cost
with all slots cached is 0.0007 ms. Frame scratch high water was 7.1 KiB against
a 2 MiB slice.

Two rows are not meaningfully exercised by the checked-in benches, which are
brush-only and geometrically trivial (4 draws, around 100 triangles): CPU
extraction at 5k queue items, and the per-view shadow render rows. Re-run those
when real game content exists.

**CPU profile (2026-07-24, `docs/plans/evidence/renderer-cpu-profile/`).** Engine
code is 0.55 percent of user cycles in a normal scene, the draw path is flat,
and the steady-state frame allocates essentially nothing (0.65 percent of cycles
in allocation functions even in a pathological scene). No CPU change was made,
because nothing was armed against the budget.

### Escalation triggers

Do not build these ahead of the metric.

- **Per-object light lists** when representative content shows MainColor over
  8 ms at 1080p with average per-fragment light iterations above 16. The
  implementation would be a CPU range-versus-bounds cull writing a small
  per-draw light index list.
- **Tiled or clustered culling** only after per-object lists exist and visible
  lights regularly exceed 64, or lists average more than 8 lights per object.
- **Lights and shadow slots in a storage buffer** if the frame UBO grows past
  its ceiling. The scratch already carries `STORAGE` usage.
- **A deferred architecture**: no trigger inside the target game space. Out of
  scope by decision.
- **Coarse spatial binning of shadow casters** if shadow record time exceeds
  2 ms after batching. The counters to evaluate this are in place; no
  checked-in scene reaches the caster counts that would show it.

## Contingencies recorded against known risks

| Risk | Recorded response |
|---|---|
| `imageCubeArray` unavailable on a target device | fall back to six atlas tiles per point light behind the same `ShadowResidency` interface, with face selection in the shader. Not built |
| D16 precision on long spot ranges | near-plane scaling covers the target ranges; per-light `ShadowBiasScale` is the manual escape |
| Caster-diff cost on caster-heavy frames | bounded by the on-change gate; escalations are a `Changed<>` prefilter, then a static/dynamic caster split |
| Probe dilation leaking at thin interior walls | cell-size guidance, volume splitting, and the dilated-probe overlay. Occlusion-aware interpolation is the recorded escalation, with its cost written down |
| Scratch overflow on worst-case invalidation frames | sized by config, measured by a high-water counter, degraded by skipping views (which re-queue), never by corruption |
| Particle stream larger than the scratch can carry | an instance budget below the default slice, then a partial grant that drops the farthest particles first; counted in `RenderFrameHealth::ParticlesDropped` |
| Mesh particle stream larger than its budget or the scratch | its own budget (16384), then a partial grant dropping the farthest first; a mesh not resident draws nothing; all counted in `RenderFrameHealth::ParticlesDropped` |
