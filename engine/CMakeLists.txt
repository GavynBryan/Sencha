# Feature flags (SENCHA_ENABLE_VULKAN/DEBUG_UI/COOK/HOT_RELOAD) and their
# cross-option invariants are declared centrally in cmake/SenchaOptions.cmake,
# included from the root CMakeLists before this subdirectory is added.

set(SENCHA_ENGINE_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(SENCHA_ENGINE_SOURCE_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/src")

file(GLOB_RECURSE SENCHA_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${SENCHA_ENGINE_SOURCE_DIR}/*.cpp"
)
file(GLOB_RECURSE SENCHA_ENGINE_HEADERS CONFIGURE_DEPENDS
    "${SENCHA_ENGINE_INCLUDE_DIR}/*.h"
)

# The annotated component headers: the generator reads them, and the ABI
# fingerprint below hashes them.
set(SENCHA_ENGINE_COMPONENT_HEADERS
    "${SENCHA_ENGINE_INCLUDE_DIR}/abilities/AbilityCueLog.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/abilities/AbilityGrants.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/abilities/AbilityLocals.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/abilities/AbilityPresentationState.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/abilities/ActiveAbilities.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimContentState.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimDecisionLog.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimEventCursor.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimFactSubject.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimFacts.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimFlowState.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimPoseState.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimPresentationRequests.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimRequestReport.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimRequestSet.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimRig.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimRigComposition.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimSelectorState.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/attributes/AttributeSet.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/attach/AttachmentComponents.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/audio/AudioCaptionComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/audio/AudioSourceComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/camera/CameraBob.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/camera/CameraExclusion.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/camera/CameraSubject.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/camera/CameraTilt.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/components/CameraComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/components/StrideCycle.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/controller/AimOrigin.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/controller/LookOrientation.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/effects/ActiveEffect.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/effects/AppliedEffects.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/equipment/EquipmentComponents.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/gameplay_tags/GameplayTagContainer.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/input/InputActionSource.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/inventory/InventoryComponents.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/Counter.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/EffectReactions.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/decision/DecisionAgent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/Responses.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/VerbRelay.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/JumpState.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/MovementIntent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/components/CharacterFacts.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/components/CharacterMovement.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/components/MotionChannels.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/components/HeldMotion.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/components/LinkCrossing.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/components/MovementSessions.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/components/MovementTuning.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/navigation/NavAgent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/navigation/NavLinkComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/line/ContactLine.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/navigation/NavLinkState.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/navigation/NavigationGeometry.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/net/NetParticipantIdentity.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/net/NetReplicationComponents.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/net/NetSpawnPrefab.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/particles/ParticleEmitterComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/participant/ParticipantControl.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/perception/HearingSensor.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/perception/ObservationMemory.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/perception/ObservationSharing.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/physics/components/CharacterController.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/physics/components/CharacterMoverLink.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/physics/components/Collider.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/physics/components/HitRegion.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/physics/components/PhysicsBodyLink.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/physics/components/RigidBody.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/projectile/Projectile.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/projectile/ProjectileState.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/IrradianceVolumeComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/PointLightComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/SpotLightComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/MeshOverrides.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/PresentedWith.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/StaticMeshComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/ZoneLightmapComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/skinned_mesh/SkinnedMeshComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/spatial/sight/SightComponents.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/time/ActorTime.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/time/ActorTimeLeases.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/held/Held.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/ArrivalPoint.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/identity/PersistentIdComponent.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/relocation/RelocationSerial.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/relocation/RelocationTurns.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/scene/SceneInstance.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/transform/PresentationOffset.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/transform/TransformComponents.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/transform/TransformHistory.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/zone/CrossesZones.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/zone/KeptWithZone.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/zone/WorldConnectionComponents.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/zone/ZoneHunt.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/zone/ZoneStateLifetime.h"
)

include("${CMAKE_SOURCE_DIR}/cmake/SenchaShaders.cmake")
# What a module's post effect shader includes; the SDK sets this to its installed copy.
set(SENCHA_SHADER_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders" CACHE INTERNAL "")
include("${CMAKE_SOURCE_DIR}/cmake/SenchaComponentCodegen.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/SenchaExportTable.cmake")

if(NOT SENCHA_ENABLE_VULKAN)
    # Only the Vulkan graphics subtree here. The ImGui debug panels are gated
    # below by SENCHA_ENABLE_DEBUG_UI, which the guard above forces OFF whenever
    # Vulkan is OFF -- so listing them here too would be dead duplication.
    foreach(_pattern
        "[/\\\\]src[/\\\\]graphics[/\\\\]vulkan[/\\\\]"
        "[/\\\\]include[/\\\\]graphics[/\\\\]vulkan[/\\\\]"
        "[/\\\\]src[/\\\\]debug[/\\\\]ConsolePanel\\.cpp$"
        "[/\\\\]src[/\\\\]debug[/\\\\]ConsoleView\\.cpp$"
        "[/\\\\]src[/\\\\]debug[/\\\\]ImGuiDebugOverlay\\.cpp$"
        "[/\\\\]src[/\\\\]debug[/\\\\]NavAgentPanel\\.cpp$"
        "[/\\\\]src[/\\\\]debug[/\\\\]PerceptionPanel\\.cpp$"
        "[/\\\\]src[/\\\\]debug[/\\\\]TimingPanel\\.cpp$"
        "[/\\\\]include[/\\\\]debug[/\\\\]ConsolePanel\\.h$"
        "[/\\\\]include[/\\\\]debug[/\\\\]ConsoleView\\.h$"
        "[/\\\\]include[/\\\\]debug[/\\\\]IDebugPanel\\.h$"
        "[/\\\\]include[/\\\\]debug[/\\\\]ImGuiDebugOverlay\\.h$"
        "[/\\\\]include[/\\\\]debug[/\\\\]NavAgentPanel\\.h$"
        "[/\\\\]include[/\\\\]debug[/\\\\]PerceptionPanel\\.h$"
        "[/\\\\]include[/\\\\]debug[/\\\\]TimingPanel\\.h$"
    )
        list(FILTER SENCHA_ENGINE_SOURCES EXCLUDE REGEX "${_pattern}")
        list(FILTER SENCHA_ENGINE_HEADERS EXCLUDE REGEX "${_pattern}")
    endforeach()
endif()

# Two gates, not one. The retained authored UI core -- package loading, document
# parsing, layout, presentation models, semantic actions -- needs no device, and
# the headless UI tests depend on that staying true. Only the rendering half
# reaches a backend, so it is gated on Vulkan as well as on the feature.
if(NOT SENCHA_ENABLE_UI)
    foreach(_pattern
        "[/\\\\]src[/\\\\]ui[/\\\\]"
        "[/\\\\]include[/\\\\]ui[/\\\\]"
        "[/\\\\]src[/\\\\]assets[/\\\\]ui[/\\\\]"
        "[/\\\\]include[/\\\\]assets[/\\\\]ui[/\\\\]"
        "[/\\\\]src[/\\\\]assets[/\\\\]font[/\\\\]"
        "[/\\\\]include[/\\\\]assets[/\\\\]font[/\\\\]"
        # UiDrawFrame is CPU data the device-free recorder produces, so it
        # belongs to this gate rather than the rendering one below.
        "[/\\\\]src[/\\\\]render[/\\\\]ui[/\\\\]"
        "[/\\\\]include[/\\\\]render[/\\\\]ui[/\\\\]"
    )
        list(FILTER SENCHA_ENGINE_SOURCES EXCLUDE REGEX "${_pattern}")
        list(FILTER SENCHA_ENGINE_HEADERS EXCLUDE REGEX "${_pattern}")
    endforeach()
endif()

if(NOT (SENCHA_ENABLE_UI AND SENCHA_ENABLE_VULKAN))
    foreach(_pattern
        "[/\\\\]render[/\\\\]feature[/\\\\]UiRenderFeature\\."
        "[/\\\\]graphics[/\\\\]vulkan[/\\\\]UiDrawPass\\."
    )
        list(FILTER SENCHA_ENGINE_SOURCES EXCLUDE REGEX "${_pattern}")
        list(FILTER SENCHA_ENGINE_HEADERS EXCLUDE REGEX "${_pattern}")
    endforeach()
endif()

if(NOT SENCHA_ENABLE_COOK)
    # Hot reload (Stage 6) re-cooks on source change, so it is dev-only too —
    # filtered out alongside the cook layer it depends on.
    foreach(_pattern
        "[/\\\\]src[/\\\\]assets[/\\\\]cook[/\\\\]"
        "[/\\\\]include[/\\\\]assets[/\\\\]cook[/\\\\]"
        "[/\\\\]src[/\\\\]assets[/\\\\]hotreload[/\\\\]"
        "[/\\\\]include[/\\\\]assets[/\\\\]hotreload[/\\\\]"
        # Tools' access to a navigation mesh's polygons: the editor reads it,
        # a shipped runtime has no use for it.
        "[/\\\\]src[/\\\\]navigation[/\\\\]tooling[/\\\\]"
        "[/\\\\]include[/\\\\]navigation[/\\\\]tooling[/\\\\]"
        # Compiling a world's authored docks, links and apertures into its
        # manifest, and judging them: the world cook's, never the runtime's.
        "[/\\\\]zone[/\\\\]WorldTopologyCook\\.(h|cpp)$"
        "[/\\\\]zone[/\\\\]WorldLinkValidation\\.(h|cpp)$"
    )
        list(FILTER SENCHA_ENGINE_SOURCES EXCLUDE REGEX "${_pattern}")
        list(FILTER SENCHA_ENGINE_HEADERS EXCLUDE REGEX "${_pattern}")
    endforeach()
endif()

if(NOT SENCHA_ENABLE_RENDER_PROFILING)
    # The mode enum, RenderInstrumentation (always-null when disabled), the
    # RenderStats aggregate, and the pass-local counter accumulation stay
    # compiled in every build; only the instrumentation bodies are removed.
    foreach(_pattern
        "[/\\\\]graphics[/\\\\]vulkan[/\\\\]GpuTimestampPool\\."
        "[/\\\\]graphics[/\\\\]vulkan[/\\\\]VulkanDebugLabels\\."
        "[/\\\\]profiling[/\\\\]RenderCapture\\."
        "[/\\\\]debug[/\\\\]RenderStatsPanel\\."
        "[/\\\\]render[/\\\\]RenderDebugView\\."
    )
        list(FILTER SENCHA_ENGINE_SOURCES EXCLUDE REGEX "${_pattern}")
        list(FILTER SENCHA_ENGINE_HEADERS EXCLUDE REGEX "${_pattern}")
    endforeach()
endif()

set(SENCHA_ENGINE_GENERATED_HEADERS)

if(SENCHA_ENABLE_VULKAN)
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh_forward.vert.glsl"
        STAGE vert
        OUTPUT_SPV _mesh_forward_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_mesh_forward_vert_spv}"
        VAR_NAME kMeshForwardVertSpv
        OUT_HEADER _mesh_forward_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh_forward.frag.glsl"
        STAGE frag
        OUTPUT_SPV _mesh_forward_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_mesh_forward_frag_spv}"
        VAR_NAME kMeshForwardFragSpv
        OUT_HEADER _mesh_forward_frag_header
    )
    if(SENCHA_ENABLE_RENDER_PROFILING)
        sencha_compile_shader(
            SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh_debug_view.frag.glsl"
            STAGE frag
            OUTPUT_SPV _mesh_debug_view_frag_spv
        )
        sencha_embed_spirv(
            SOURCE_SPV "${_mesh_debug_view_frag_spv}"
            VAR_NAME kMeshDebugViewFragSpv
            OUT_HEADER _mesh_debug_view_frag_header
        )
    endif()
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_depth.vert.glsl"
        STAGE vert
        OUTPUT_SPV _shadow_depth_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_shadow_depth_vert_spv}"
        VAR_NAME kShadowDepthVertSpv
        OUT_HEADER _shadow_depth_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_depth.frag.glsl"
        STAGE frag
        OUTPUT_SPV _shadow_depth_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_shadow_depth_frag_spv}"
        VAR_NAME kShadowDepthFragSpv
        OUT_HEADER _shadow_depth_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_gradient.vert.glsl"
        STAGE vert
        OUTPUT_SPV _sky_gradient_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_sky_gradient_vert_spv}"
        VAR_NAME kSkyGradientVertSpv
        OUT_HEADER _sky_gradient_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_gradient.frag.glsl"
        STAGE frag
        OUTPUT_SPV _sky_gradient_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_sky_gradient_frag_spv}"
        VAR_NAME kSkyGradientFragSpv
        OUT_HEADER _sky_gradient_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle_billboard.vert.glsl"
        STAGE vert
        OUTPUT_SPV _particle_billboard_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_particle_billboard_vert_spv}"
        VAR_NAME kParticleBillboardVertSpv
        OUT_HEADER _particle_billboard_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle_billboard.frag.glsl"
        STAGE frag
        OUTPUT_SPV _particle_billboard_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_particle_billboard_frag_spv}"
        VAR_NAME kParticleBillboardFragSpv
        OUT_HEADER _particle_billboard_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/linked_view_surface.vert.glsl"
        STAGE vert
        OUTPUT_SPV _linked_view_surface_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_linked_view_surface_vert_spv}"
        VAR_NAME kLinkedViewSurfaceVertSpv
        OUT_HEADER _linked_view_surface_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/linked_view_surface.frag.glsl"
        STAGE frag
        OUTPUT_SPV _linked_view_surface_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_linked_view_surface_frag_spv}"
        VAR_NAME kLinkedViewSurfaceFragSpv
        OUT_HEADER _linked_view_surface_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle_mesh.vert.glsl"
        STAGE vert
        OUTPUT_SPV _particle_mesh_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_particle_mesh_vert_spv}"
        VAR_NAME kParticleMeshVertSpv
        OUT_HEADER _particle_mesh_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle_mesh.frag.glsl"
        STAGE frag
        OUTPUT_SPV _particle_mesh_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_particle_mesh_frag_spv}"
        VAR_NAME kParticleMeshFragSpv
        OUT_HEADER _particle_mesh_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fullscreen.vert.glsl"
        STAGE vert
        OUTPUT_SPV _fullscreen_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_fullscreen_vert_spv}"
        VAR_NAME kFullscreenVertSpv
        OUT_HEADER _fullscreen_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/output_present.frag.glsl"
        STAGE frag
        OUTPUT_SPV _output_present_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_output_present_frag_spv}"
        VAR_NAME kOutputPresentFragSpv
        OUT_HEADER _output_present_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sencha_fade.frag.glsl"
        STAGE frag
        OUTPUT_SPV _sencha_fade_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_sencha_fade_frag_spv}"
        VAR_NAME kSenchaFadeFragSpv
        OUT_HEADER _sencha_fade_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sencha_crt.frag.glsl"
        STAGE frag
        OUTPUT_SPV _sencha_crt_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_sencha_crt_frag_spv}"
        VAR_NAME kSenchaCrtFragSpv
        OUT_HEADER _sencha_crt_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_mask.vert.glsl"
        STAGE vert
        OUTPUT_SPV _outline_mask_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_outline_mask_vert_spv}"
        VAR_NAME kOutlineMaskVertSpv
        OUT_HEADER _outline_mask_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_mask.frag.glsl"
        STAGE frag
        OUTPUT_SPV _outline_mask_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_outline_mask_frag_spv}"
        VAR_NAME kOutlineMaskFragSpv
        OUT_HEADER _outline_mask_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_tiles.frag.glsl"
        STAGE frag
        OUTPUT_SPV _outline_tiles_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_outline_tiles_frag_spv}"
        VAR_NAME kOutlineTilesFragSpv
        OUT_HEADER _outline_tiles_frag_header
    )
    set(_bloom_frag_headers)
    foreach(_entry "bloom_brightpass|kBloomBrightpassFragSpv" "bloom_blur|kBloomBlurFragSpv"
                   "bloom_composite|kBloomCompositeFragSpv")
        string(REPLACE "|" ";" _entry "${_entry}")
        list(GET _entry 0 _file)
        list(GET _entry 1 _var)
        sencha_compile_shader(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_file}.frag.glsl" STAGE frag
                              OUTPUT_SPV _spv)
        sencha_embed_spirv(SOURCE_SPV "${_spv}" VAR_NAME ${_var} OUT_HEADER _header)
        list(APPEND _bloom_frag_headers "${_header}")
    endforeach()
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_composite.frag.glsl"
        STAGE frag
        OUTPUT_SPV _outline_composite_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_outline_composite_frag_spv}"
        VAR_NAME kOutlineCompositeFragSpv
        OUT_HEADER _outline_composite_frag_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skin_pose.comp.glsl"
        STAGE comp
        OUTPUT_SPV _skin_pose_comp_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_skin_pose_comp_spv}"
        VAR_NAME kSkinPoseCompSpv
        OUT_HEADER _skin_pose_comp_header
    )
    # Authored UI. Compiled with the rest because the rendering half only exists
    # when Vulkan does, and this whole block is already inside that condition.
    if(SENCHA_ENABLE_UI)
        sencha_compile_shader(
            SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ui.vert.glsl"
            STAGE vert
            OUTPUT_SPV _ui_vert_spv
        )
        sencha_embed_spirv(
            SOURCE_SPV "${_ui_vert_spv}"
            VAR_NAME kUiVertSpv
            OUT_HEADER _ui_vert_header
        )
        sencha_compile_shader(
            SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ui.frag.glsl"
            STAGE frag
            OUTPUT_SPV _ui_frag_spv
        )
        sencha_embed_spirv(
            SOURCE_SPV "${_ui_frag_spv}"
            VAR_NAME kUiFragSpv
            OUT_HEADER _ui_frag_header
        )
    endif()

    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/colored.vert.glsl"
        STAGE vert
        OUTPUT_SPV _colored_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_colored_vert_spv}"
        VAR_NAME kColoredVertSpv
        OUT_HEADER _colored_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/colored_instanced.vert.glsl"
        STAGE vert
        OUTPUT_SPV _colored_instanced_vert_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_colored_instanced_vert_spv}"
        VAR_NAME kColoredInstancedVertSpv
        OUT_HEADER _colored_instanced_vert_header
    )
    sencha_compile_shader(
        SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/colored.frag.glsl"
        STAGE frag
        OUTPUT_SPV _colored_frag_spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_colored_frag_spv}"
        VAR_NAME kColoredFragSpv
        OUT_HEADER _colored_frag_header
    )

    # The variants a clipped draw selects: docs/renderer/straddling-meshes.md, "Clip method".
    # A vertex stage has both; a fragment stage only discards, as clip distances need no fragment work.
    set(_clip_variant_shaders
        "mesh_forward.vert.glsl|vert|kMeshForwardVert"
        "outline_mask.vert.glsl|vert|kOutlineMaskVert"
        "shadow_depth.vert.glsl|vert|kShadowDepthVert"
        "mesh_forward.frag.glsl|frag|kMeshForwardFrag"
        "outline_mask.frag.glsl|frag|kOutlineMaskFrag"
        "shadow_depth.frag.glsl|frag|kShadowDepthFrag"
    )
    if(SENCHA_ENABLE_RENDER_PROFILING)
        list(APPEND _clip_variant_shaders "mesh_debug_view.frag.glsl|frag|kMeshDebugViewFrag")
    endif()
    foreach(_clip_entry IN LISTS _clip_variant_shaders)
        string(REPLACE "|" ";" _clip_parts "${_clip_entry}")
        list(GET _clip_parts 0 _clip_source)
        list(GET _clip_parts 1 _clip_stage)
        list(GET _clip_parts 2 _clip_var)
        set(_clip_methods "ClipDiscard|MESH_CLIP_DISCARD")
        if(_clip_stage STREQUAL "vert")
            list(APPEND _clip_methods "ClipDistance|MESH_CLIP_DISTANCE")
        endif()
        foreach(_clip_method_entry IN LISTS _clip_methods)
            string(REPLACE "|" ";" _clip_method_parts "${_clip_method_entry}")
            list(GET _clip_method_parts 0 _clip_method)
            list(GET _clip_method_parts 1 _clip_define)
            sencha_compile_shader(
                SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_clip_source}"
                STAGE ${_clip_stage}
                VARIANT ${_clip_method}
                DEFINES ${_clip_define}
                OUTPUT_SPV _clip_spv
            )
            sencha_embed_spirv(
                SOURCE_SPV "${_clip_spv}"
                VAR_NAME ${_clip_var}${_clip_method}Spv
                OUT_HEADER _clip_header
            )
            list(APPEND SENCHA_ENGINE_GENERATED_HEADERS "${_clip_header}")
        endforeach()
    endforeach()

    # The variants a view that draws light images selects: docs/renderer/linked-lights.md, "Cost".
    set(_light_image_shaders "mesh_forward.frag.glsl|kMeshForwardFrag")
    if(SENCHA_ENABLE_RENDER_PROFILING)
        list(APPEND _light_image_shaders "mesh_debug_view.frag.glsl|kMeshDebugViewFrag")
    endif()
    foreach(_image_entry IN LISTS _light_image_shaders)
        string(REPLACE "|" ";" _image_parts "${_image_entry}")
        list(GET _image_parts 0 _image_source)
        list(GET _image_parts 1 _image_var)
        foreach(_image_variant IN ITEMS LightImages LightImagesClipDiscard)
            set(_image_defines MESH_LIGHT_IMAGES)
            if(_image_variant STREQUAL "LightImagesClipDiscard")
                list(APPEND _image_defines MESH_CLIP_DISCARD)
            endif()
            sencha_compile_shader(
                SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_image_source}"
                STAGE frag
                VARIANT ${_image_variant}
                DEFINES ${_image_defines}
                OUTPUT_SPV _image_spv
            )
            sencha_embed_spirv(
                SOURCE_SPV "${_image_spv}"
                VAR_NAME ${_image_var}${_image_variant}Spv
                OUT_HEADER _image_header
            )
            list(APPEND SENCHA_ENGINE_GENERATED_HEADERS "${_image_header}")
        endforeach()
    endforeach()

    list(APPEND SENCHA_ENGINE_GENERATED_HEADERS
        "${_colored_vert_header}"
        "${_colored_instanced_vert_header}"
        "${_colored_frag_header}"
        "${_mesh_forward_vert_header}"
        "${_mesh_forward_frag_header}"
        "${_shadow_depth_vert_header}"
        "${_shadow_depth_frag_header}"
        "${_sky_gradient_vert_header}"
        "${_sky_gradient_frag_header}"
        "${_particle_billboard_vert_header}"
        "${_particle_billboard_frag_header}"
        "${_particle_mesh_vert_header}"
        "${_particle_mesh_frag_header}"
        "${_linked_view_surface_vert_header}"
        "${_linked_view_surface_frag_header}"
        "${_skin_pose_comp_header}"
        "${_fullscreen_vert_header}"
        "${_output_present_frag_header}"
        "${_sencha_fade_frag_header}"
        "${_sencha_crt_frag_header}"
        "${_outline_mask_vert_header}"
        "${_outline_mask_frag_header}"
        "${_outline_composite_frag_header}"
        "${_outline_tiles_frag_header}"
        ${_bloom_frag_headers}
    )
    if(SENCHA_ENABLE_RENDER_PROFILING)
        list(APPEND SENCHA_ENGINE_GENERATED_HEADERS
            "${_mesh_debug_view_frag_header}"
        )
    endif()
    if(SENCHA_ENABLE_UI)
        list(APPEND SENCHA_ENGINE_GENERATED_HEADERS
            "${_ui_vert_header}"
            "${_ui_frag_header}"
        )
    endif()
endif()

# --- Game-module ABI fingerprint (docs/plans/sencha-level-editor/09-module-abi-hardening.md) ---
# A hash of the module-facing ABI headers, embedded in both the engine and every
# game module (both include the generated header below). A module built against
# different ABI headers carries a different fingerprint, so the loader refuses it
# with a clear message instead of crashing on a skewed vtable.
#
# We hash the SEMANTIC content, not the raw bytes: comments are stripped and
# whitespace runs are collapsed to a single space before hashing, so editing a
# comment or reflowing a header in these dirs does NOT bump the fingerprint (and
# does not force every game module to rebuild). Any token change — a new member,
# a renamed type, a changed signature — still does. Whitespace is collapsed, not
# removed, so two distinct token streams can never normalize to the same string;
# and no ABI header here embeds a comment-introducer (// or /*) inside a string
# literal -- a component label or tooltip included -- so comment stripping never
# deletes a real token. Keep both true: it is what makes this safe (a false
# negative is the segfault we are eliminating).
#
# A directory belongs here when its headers can change the layout of something a
# game module compiles against. That is not only the types a module names: it
# includes anything Engine holds by value, because a module reaching a service
# through an inline accessor has the member offset baked into its own code. net/
# is here for exactly that reason -- Engine holds the replication, cvar-sync,
# command, traffic, and clock runtimes by value.
#
# The annotated component headers are hashed as well. A module reads engine
# components at member offsets, and it compiles the generated companion that
# fixes each component's identity, schema and wire fields. The companion is
# produced at build time, after this hash, but it is a pure function of the
# header, the generator and the format version, so hashing those inputs is
# hashing it. The format version lives in core/metadata/, already covered.
file(GLOB SENCHA_ABI_FINGERPRINT_HEADERS CONFIGURE_DEPENDS
    "${SENCHA_ENGINE_INCLUDE_DIR}/app/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/graphics/*.h"
    # A module reaches the renderer and the windows through Engine::Graphics()
    # and Platform(), so the members it touches there are layout it compiled.
    "${SENCHA_ENGINE_INCLUDE_DIR}/graphics/vulkan/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/platform/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/input/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/net/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/serialization/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/core/metadata/*.h"
    # An asset reference crosses into a module inside authored values and data
    # schemas, so its layout and its id's are layout the module compiled.
    "${SENCHA_ENGINE_INCLUDE_DIR}/core/assets/AssetRef.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/core/assets/AssetId.h"
    # A module holds leases by value, alone or inside DataAssetLease.
    "${SENCHA_ENGINE_INCLUDE_DIR}/core/assets/AssetLease.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/assets/data/DataAssetLease.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/core/hash/SplitMix64.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/core/identity/StrongId.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/core/console/*.h"
    # EngineConfig reaches a game module through GameConfigureContext, so its
    # sections are layout the module compiled against.
    "${SENCHA_ENGINE_INCLUDE_DIR}/core/config/*.h"
    # Engine holds the render stats by value, so their fields move members a
    # module's inline accessors read.
    "${SENCHA_ENGINE_INCLUDE_DIR}/profiling/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/ecs/*.h"
    # The authored UI surface: a game holds UiScreenHandle, UiValue and the ids
    # by value and reaches the service through an inline Engine accessor, so
    # these decide layout a module compiles against.
    "${SENCHA_ENGINE_INCLUDE_DIR}/ui/*.h"
    # UiService::Frames() and TakeTextureChanges() hand these to a module, and
    # a host drawing its own surfaces reads their members.
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/ui/*.h"
    # The authored vocabulary: a game declares verbs through VerbRegistry and
    # binds implementations through VerbDispatcher, holding tokens and
    # invocation values by value.
    "${SENCHA_ENGINE_INCLUDE_DIR}/authored/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/*.h"
    # A module holds bound selection tables and candidate evaluations by value,
    # with the curves and tag queries inside them.
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/selection/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/decision/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/math/ResponseCurve.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/math/ConsiderationRule.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/gameplay_tags/GameplayTagQuery.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/gameplay_tags/GameplayTagQueryNames.h"
    # Navigation queries: a game holds locations, regions, requests, and route
    # buffers by value and reaches the system through Schedule().Get<>().
    "${SENCHA_ENGINE_INCLUDE_DIR}/navigation/*.h"
    # Engine holds the participant lifecycle by value behind the inline
    # Participants(); body results and spawn requests cross by value.
    "${SENCHA_ENGINE_INCLUDE_DIR}/participant/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/participant_spawn/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/runtime/spawn/*.h"
    # A module sets the world's gravity by value.
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/WorldGravity.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/world/scene/SceneInstanceGroup.h"
    # A spawn's root transform is built by the module and read by the engine.
    "${SENCHA_ENGINE_INCLUDE_DIR}/math/geometry/3d/Transform3d.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/math/Mat.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/math/Quat.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/math/Vec.h"
    # Spatial queries: a game holds candidate contexts, results, scratch and
    # traces by value and reaches the evaluator through an Engine accessor.
    "${SENCHA_ENGINE_INCLUDE_DIR}/spatial/candidates/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/spatial/sight/*.h"
    # Perception: a game registers it, reads the World's PerceptionFrame, and
    # draws through the debug-line channels.
    "${SENCHA_ENGINE_INCLUDE_DIR}/perception/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/debug/DebugLines.h"
    # The presented frame: PresentationUpdateContext hands a module the snapshot
    # by reference, and it reads the view, the matrices and projection results
    # by value. Every frame context carries a PresentationTime.
    "${SENCHA_ENGINE_INCLUDE_DIR}/camera/PresentedFrame.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/camera/PresentedView.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/CameraProjection.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/time/FrameClock.h"
    # The main view's camera: Engine holds the render pipeline, whose inline
    # GetCameraData() reads CameraRenderData out of the main view's RenderViewFrame.
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/RenderViewFrame.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/RenderViewRecords.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/extract/Camera.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/extract/EntityImage.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/zone/WorldPartitionIds.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/math/geometry/3d/Frustum.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/math/geometry/3d/Plane.h"
    # The presentation layer: Engine holds the post effect catalog by value, a
    # module builds effect, outline and owner values, and it compiles the post
    # effect push block from post_effect.glsli into its own SPIR-V.
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/post/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/outline/*.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/presentation/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/post_effect.glsli"
    # Material shaders: Engine holds their catalog by value, and a module compiles
    # the mesh push and view blocks into its own SPIR-V.
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/ShaderCatalog.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/render/MaterialShaderCatalog.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh_view.glsli"
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh_material.glsli"
)
list(APPEND SENCHA_ABI_FINGERPRINT_HEADERS ${SENCHA_ENGINE_COMPONENT_HEADERS})
list(REMOVE_DUPLICATES SENCHA_ABI_FINGERPRINT_HEADERS)
list(SORT SENCHA_ABI_FINGERPRINT_HEADERS)
set(_sencha_abi_accum "")
foreach(_abi_hdr ${SENCHA_ABI_FINGERPRINT_HEADERS})
    file(READ "${_abi_hdr}" _abi_hdr_text)
    string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " _abi_hdr_text "${_abi_hdr_text}") # block comments
    string(REGEX REPLACE "//[^\n]*" "" _abi_hdr_text "${_abi_hdr_text}")                    # line comments
    string(REGEX REPLACE "[ \t\r\n]+" " " _abi_hdr_text "${_abi_hdr_text}")                 # collapse whitespace
    string(STRIP "${_abi_hdr_text}" _abi_hdr_text)
    string(SHA256 _abi_hdr_hash "${_abi_hdr_text}")
    string(APPEND _sencha_abi_accum "${_abi_hdr_hash}")
endforeach()
# The companion a module compiles is a function of the header and the
# generator, and the generator writes comment introducers inside string
# literals, so its source is hashed as written rather than normalized.
set(_sencha_component_generator "${CMAKE_SOURCE_DIR}/tools/component-codegen/ComponentCodegen.cpp")
file(SHA256 "${_sencha_component_generator}" _sencha_generator_hash)
string(APPEND _sencha_abi_accum "${_sencha_generator_hash}")
string(SHA256 _sencha_abi_full "${_sencha_abi_accum}")
string(SUBSTRING "${_sencha_abi_full}" 0 16 _sencha_abi_fp)
set(SENCHA_GAME_ABI_FINGERPRINT "0x${_sencha_abi_fp}ULL")
file(CONFIGURE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated-public/app/GameModuleAbiFingerprint.h"
    CONTENT "#pragma once
// Generated by engine/CMakeLists.txt — do not edit. Hash of the module-facing
// ABI headers; see 09-module-abi-hardening.md.
#define SENCHA_GAME_ABI_FINGERPRINT @SENCHA_GAME_ABI_FINGERPRINT@
"
    @ONLY)
# Reconfigure (and so re-hash) when any ABI header's content changes, not just
# when files are added/removed.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${SENCHA_ABI_FINGERPRINT_HEADERS} "${_sencha_component_generator}")

# --- Engine SDK version (engine-roadmap.md: SDK boundary, shipped) ---
# The semantic version of the published product, sourced from the root project()
# VERSION. A game module includes this to record which engine SDK it targets;
# the install's package version file (SenchaConfigVersion.cmake) uses the same
# numbers so find_package(Sencha <version>) can enforce compatibility. This is
# author-set and stable across rebuilds; it is NOT the ABI fingerprint above.
file(CONFIGURE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated-public/app/SenchaSdkVersion.h"
    CONTENT "#pragma once
// Generated by engine/CMakeLists.txt from the root project() VERSION -- do not
// edit. The engine SDK version; see engine-roadmap.md: SDK boundary, shipped.
#define SENCHA_SDK_VERSION_MAJOR @PROJECT_VERSION_MAJOR@
#define SENCHA_SDK_VERSION_MINOR @PROJECT_VERSION_MINOR@
#define SENCHA_SDK_VERSION_PATCH @PROJECT_VERSION_PATCH@
#define SENCHA_SDK_VERSION_STRING \"@PROJECT_VERSION@\"
"
    @ONLY)

find_package(SDL3 REQUIRED CONFIG)

add_library(sencha_engine SHARED
    ${SENCHA_ENGINE_SOURCES}
    ${SENCHA_ENGINE_HEADERS}
    ${SENCHA_ENGINE_GENERATED_HEADERS}
)
add_library(sencha::engine ALIAS sencha_engine)

# Mirror the on-disk src/ and include/ layout in IDE project trees (Visual
# Studio, Xcode, Qt Creator). Cosmetic for Ninja/Make. Generated headers live
# under the binary dir and are intentionally left out of the source-tree group.
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    ${SENCHA_ENGINE_SOURCES}
    ${SENCHA_ENGINE_HEADERS}
)

# BUILD_INTERFACE/INSTALL_INTERFACE so install(EXPORT) below does not bake
# absolute build-tree paths into the exported target. In-tree consumers see the
# source/generated dirs; an installed SDK sees the staged include dir.
target_include_directories(sencha_engine
    PUBLIC "$<BUILD_INTERFACE:${SENCHA_ENGINE_INCLUDE_DIR}>"
           "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/generated-public>"
           "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
target_link_libraries(sencha_engine PUBLIC SDL3::SDL3 ${CMAKE_DL_LIBS})
target_compile_features(sencha_engine PUBLIC cxx_std_20)

sencha_warnings(sencha_engine)

# A generator built here is proven by the companions it writes; a prebuilt one
# can be asked before anything is built.
if(SENCHA_COMPONENT_CODEGEN_EXECUTABLE)
    sencha_require_component_codegen_format("${SENCHA_ENGINE_INCLUDE_DIR}")
endif()
# The headers declaring the engine's own verbs, queries and leases: generator
# input like the component headers, without their data-only discipline.
set(SENCHA_ENGINE_API_HEADERS
    "${SENCHA_ENGINE_INCLUDE_DIR}/abilities/AbilityVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/anim/AnimRequestVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/app/EngineVocabulary.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/app/ShellVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/attach/AttachmentVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/audio/AudioVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/camera/CameraFovScaleVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/camera/CameraShakeVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/effects/EffectVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/equipment/EquipmentVocabulary.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/gameplay_tags/GameplayTagVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/inventory/InventoryVocabulary.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/line/ContactLineSystem.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/ClaimVocabulary.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/CounterVocabulary.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/InteractUse.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/logic/ResponseVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/movement/MovementVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/navigation/NavigationVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/particles/ParticleVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/perception/PerceptionVocabulary.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/physics/PhysicsAuthoredQueries.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/projectile/ProjectileVerbs.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/save/SavedGameVocabulary.h"
    "${SENCHA_ENGINE_INCLUDE_DIR}/time/ActorTimeVerbs.h"
)
sencha_generate_component_metadata(sencha_engine
    INCLUDE_ROOT "${SENCHA_ENGINE_INCLUDE_DIR}"
    HEADERS ${SENCHA_ENGINE_COMPONENT_HEADERS}
    API_HEADERS ${SENCHA_ENGINE_API_HEADERS}
)

# The application shell's own content -- the default pause document and the
# face it draws with. Defined only for a build from this source tree; an
# installed build finds the same content beside its executable, and a
# SENCHA_ENGINE_CONTENT override beats both. See EngineContentRoot().
target_compile_definitions(sencha_engine PRIVATE
    SENCHA_ENGINE_CONTENT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")

# Cooked ahead of time and committed, because a shipping build has no cooker in
# it: re-cook with `ctest -R CookEngineUiContent` after editing the sources.
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/"
        DESTINATION share/sencha/content)

if(SENCHA_ENABLE_COOK)
    target_compile_definitions(sencha_engine PUBLIC SENCHA_ENABLE_COOK)

    # BC block encoders for the texture cook (docs/assets/pipeline.md,
    # Decisions E/L): bc7enc (BC7) + rgbcx (BC4/BC5) + bc7decomp (tests
    # decode-verify the encoder). MIT, single-purpose — the stb precedent.
    # Cook-only: never rides in a shipping binary.
    #
    # SOURCE_SUBDIR names a directory these repos do not have, so
    # FetchContent_MakeAvailable downloads without add_subdirectory: bc7enc's own
    # CMakeLists builds a test app we do not want, and the other two only need
    # their sources. This is the supported form -- calling FetchContent_Populate
    # directly is deprecated under CMP0169.
    #
    # bc7enc.c and mikktspace.c are plain C, hence the enable here.
    enable_language(C)
    include(FetchContent)
    FetchContent_Declare(
        bc7enc
        GIT_REPOSITORY https://github.com/richgel999/bc7enc.git
        GIT_TAG        f66c2e489b07138f2673a2fb3d27c1aa1d565c48
        SOURCE_SUBDIR  sencha-does-not-build-this
    )
    FetchContent_MakeAvailable(bc7enc)

    # glTF parsing for the mesh cook (Decision B): cgltf, single-header,
    # the stb precedent. The implementation TU lives in src/assets/cook.
    FetchContent_Declare(
        cgltf
        GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
        GIT_TAG        bbeb5b0b070ddacddac6852fb72143eb68454937 # v1.15
        SOURCE_SUBDIR  sencha-does-not-build-this
    )
    FetchContent_MakeAvailable(cgltf)

    # Tangent generation for the mesh cook (Decision M): MikkTSpace, the
    # de-facto standard. Cook-only, never ships — the glslang rule.
    FetchContent_Declare(
        mikktspace
        GIT_REPOSITORY https://github.com/mmikk/MikkTSpace.git
        GIT_TAG        3e895b49d05ea07e4c2133156cfa94369e19e409
        SOURCE_SUBDIR  sencha-does-not-build-this
    )
    FetchContent_MakeAvailable(mikktspace)

    # SVG parsing and rasterization for vector art (SvgRasterize, the .svg
    # texture importer). Header-only; its implementation TU is
    # src/assets/cook/SvgRasterize.cpp. Cook-only, never ships.
    FetchContent_Declare(
        nanosvg
        GIT_REPOSITORY https://github.com/memononen/nanosvg.git
        GIT_TAG        239e102ec2c691f2902e20ace2ed36ee4a35cfe6
        SOURCE_SUBDIR  sencha-does-not-build-this
    )
    FetchContent_MakeAvailable(nanosvg)
    target_include_directories(sencha_engine SYSTEM PRIVATE "${nanosvg_SOURCE_DIR}/src")

    # Vendored encoder/tangent sources compile in their own target so the
    # first-party diagnostic set never binds to third-party code. OBJECT rather
    # than STATIC for the sencha_imgui_support reason: the objects have to land
    # in the engine binary itself, and on Windows only the shared library's own
    # object files reach its export table.
    add_library(sencha_cook_thirdparty OBJECT
        "${bc7enc_SOURCE_DIR}/bc7enc.c"
        "${bc7enc_SOURCE_DIR}/bc7decomp.cpp"
        "${mikktspace_SOURCE_DIR}/mikktspace.c"
    )
    target_include_directories(sencha_cook_thirdparty SYSTEM PUBLIC
        "${bc7enc_SOURCE_DIR}"
        "${mikktspace_SOURCE_DIR}")
    target_link_libraries(sencha_engine PRIVATE sencha_cook_thirdparty)

    # SYSTEM: vendored third-party headers — keep their diagnostics out of the
    # engine's own. BUILD_INTERFACE only: cook headers are dev/editor-side; a
    # game module SDK does not include them, so these dirs stay out of the export.
    target_include_directories(sencha_engine SYSTEM PUBLIC
        "$<BUILD_INTERFACE:${bc7enc_SOURCE_DIR}>"
        "$<BUILD_INTERFACE:${cgltf_SOURCE_DIR}>"
        "$<BUILD_INTERFACE:${mikktspace_SOURCE_DIR}>")
endif()

if(WIN32)
    # winmm for timeBeginPeriod/timeEndPeriod used by FramePacer to achieve
    # 1ms sleep granularity on Windows.
    target_link_libraries(sencha_engine PRIVATE winmm ws2_32)
endif()

include(FetchContent)
FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        ae721c50eaf761660b4f90cc590453cdb0c2acd0
)
FetchContent_MakeAvailable(stb)
target_include_directories(sencha_engine SYSTEM PRIVATE "${stb_SOURCE_DIR}")

# Jolt physics: the runtime physics backend, compiled into the engine .so. Linked
# PRIVATE and firewalled behind the engine's physics facade (PIMPL), so no JPH
# header leaks through a public engine header and the FetchContent target stays
# out of the SDK export -- the glslang/VMA discipline above. Float build. The sample,
# viewer, and test apps are off (library only); OVERRIDE_CXX_FLAGS/ENABLE_ALL_WARNINGS
# off so Jolt does not clobber our flags or fail our build on its own warnings.
# Jolt defaults to the static MSVC runtime while everything else here uses the
# dynamic one, which links as an LNK2038 runtime-library mismatch.
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS            OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD           OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST      OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES               OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER                OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS           OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS          OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(DOUBLE_PRECISION             OFF CACHE BOOL "" FORCE)
# BodyPairFilter derives from JPH::GroupFilter, whose type information Jolt must then emit.
set(CPP_RTTI_ENABLED             ON  CACHE BOOL "" FORCE)
# The step is bit-identical on every platform (docs/physics/rigid-bodies.md, "Determinism").
# Instruction sets are pinned to the AVX2 floor Jolt's defaults already required; AVX-512
# stays off (most desktop CPUs lack it) and FMADD off (fused results differ from mul-add).
set(CROSS_PLATFORM_DETERMINISTIC ON  CACHE BOOL "" FORCE)
set(USE_SSE4_1                   ON  CACHE BOOL "" FORCE)
set(USE_SSE4_2                   ON  CACHE BOOL "" FORCE)
set(USE_AVX                      ON  CACHE BOOL "" FORCE)
set(USE_AVX2                     ON  CACHE BOOL "" FORCE)
set(USE_AVX512                   OFF CACHE BOOL "" FORCE)
set(USE_LZCNT                    ON  CACHE BOOL "" FORCE)
set(USE_TZCNT                    ON  CACHE BOOL "" FORCE)
set(USE_F16C                     ON  CACHE BOOL "" FORCE)
set(USE_FMADD                    OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.5.0
    SOURCE_SUBDIR  Build
)
FetchContent_MakeAvailable(JoltPhysics)
target_link_libraries(sencha_engine PRIVATE Jolt)
# Engine maths that feeds the step must not fuse a multiply-add another compiler would not.
target_compile_options(sencha_engine PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-ffp-contract=off>)

# Recast/Detour: the navigation backend (docs/plans/navigation-core.md). Recast
# builds navmesh tiles in the cook and, for localized rebuilds, at runtime;
# Detour stores tiles and answers projection, nav-raycast, and corner queries.
# zlib-licensed. Firewalled like Jolt: linked PRIVATE, confined to
# engine/src/navigation/ (cmake/CheckNavigationIsolation.cmake), and kept out of
# the SDK export. Only the Recast and Detour sources are compiled; the demo,
# crowd, and tile-cache modules are not used.
#
# DT_POLYREF64 and DT_VIRTUAL_QUERYFILTER are PUBLIC on the object library so
# every translation unit that includes Detour -- the library's and the engine's
# navigation module -- agrees on dtPolyRef's width and dtQueryFilter's layout
# (the navigation module derives a filter that applies query policy). Neither
# reaches an installed header.
FetchContent_Declare(
    recastnavigation
    GIT_REPOSITORY https://github.com/recastnavigation/recastnavigation.git
    GIT_TAG        6dc1667f580357e8a2154c28b7867bea7e8ad3a7 # v1.6.0
    SOURCE_SUBDIR  sencha-does-not-build-this
)
FetchContent_MakeAvailable(recastnavigation)
file(GLOB SENCHA_RECAST_SOURCES CONFIGURE_DEPENDS
    "${recastnavigation_SOURCE_DIR}/Recast/Source/*.cpp"
    "${recastnavigation_SOURCE_DIR}/Detour/Source/*.cpp")
# OBJECT for the sencha_cook_thirdparty reason: the objects land in the engine
# binary itself.
add_library(sencha_navigation_thirdparty OBJECT ${SENCHA_RECAST_SOURCES})
set_target_properties(sencha_navigation_thirdparty PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(sencha_navigation_thirdparty SYSTEM PUBLIC
    "${recastnavigation_SOURCE_DIR}/Recast/Include"
    "${recastnavigation_SOURCE_DIR}/Detour/Include")
target_compile_definitions(sencha_navigation_thirdparty PUBLIC DT_POLYREF64=1 DT_VIRTUAL_QUERYFILTER=1)
target_link_libraries(sencha_engine PRIVATE sencha_navigation_thirdparty)

# RmlUi, the authored UI's document engine: outside the Vulkan block because it
# needs no device, and STATIC and PRIVATE because nothing outside engine/src/ui/
# calls it (docs/building.md, Third-party linkage).
if(SENCHA_ENABLE_UI)
    # RmlUi's own font engine. The alternative is implementing FontEngineInterface
    # ourselves, which is a large project buying nothing we need today.
    find_package(Freetype REQUIRED)

    if(NOT RMLUI_DIR)
        set(RMLUI_SAMPLES         OFF CACHE BOOL "" FORCE)
        set(RMLUI_LUA_BINDINGS    OFF CACHE BOOL "" FORCE)
        set(RMLUI_LOTTIE_PLUGIN   OFF CACHE BOOL "" FORCE)
        set(RMLUI_SVG_PLUGIN      OFF CACHE BOOL "" FORCE)
        set(RMLUI_TRACY_PROFILING OFF CACHE BOOL "" FORCE)
        set(BUILD_TESTING         OFF CACHE BOOL "" FORCE)
        # RMLUI_BACKEND is deliberately left alone. It selects which bundled
        # sample backend to build, and RMLUI_SAMPLES=OFF means none is built at
        # all; it rejects "none" as a value, so naming one here would only pick a
        # windowing/GL stack we never compile. Sencha implements
        # RenderInterface/SystemInterface/FileInterface itself against its own
        # frame, asset and input architecture.
        set(RMLUI_FONT_ENGINE "freetype" CACHE STRING "" FORCE)
        # RmlUi defaults this ON and would build itself as a second shared object.
        # A normal variable, not a forced cache entry: CMP0077 (NEW at our 3.20
        # minimum) lets it win over RmlUi's own option() without editing the cache
        # every other project in this build also reads.
        set(_sencha_saved_build_shared "${BUILD_SHARED_LIBS}")
        set(BUILD_SHARED_LIBS OFF)
        FetchContent_Declare(
            RmlUi
            GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
            GIT_TAG        6.3
        )
        FetchContent_MakeAvailable(RmlUi)
        set(BUILD_SHARED_LIBS "${_sencha_saved_build_shared}")
        set(RMLUI_DIR "${rmlui_SOURCE_DIR}")
    endif()

    # The source firewall (cmake/CheckUiIsolation.cmake) stops first-party code
    # naming RmlUi; this stops the linker re-exporting it. A static library's
    # symbols inherit default visibility and would otherwise land in the engine
    # .so's dynamic symbol table, where a game module could bind to them and make
    # RmlUi part of the SDK surface by accident. Every caller lives inside this
    # same shared object, so hiding them costs nothing.
    if(TARGET rmlui_core)
        set_target_properties(rmlui_core PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            C_VISIBILITY_PRESET   hidden
            VISIBILITY_INLINES_HIDDEN ON)

        # RmlUi exports its include dir as a plain -I, which would put its headers
        # under sencha_warnings()'s -Werror set the moment an adapter includes one.
        # Every other third-party include here is SYSTEM; this makes RmlUi match.
        get_target_property(_rmlui_includes rmlui_core INTERFACE_INCLUDE_DIRECTORIES)
        if(_rmlui_includes)
            set_target_properties(rmlui_core PROPERTIES
                INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_rmlui_includes}")
        endif()
    endif()

    # PUBLIC, on the SENCHA_ENABLE_DEBUG_UI precedent: Engine holds the UI runtime
    # under this flag, so a game module compiled without it would disagree with the
    # host about Engine's layout.
    target_compile_definitions(sencha_engine PUBLIC SENCHA_ENABLE_UI)
    target_link_libraries(sencha_engine PRIVATE RmlUi::Core)
endif()


if(SENCHA_ENABLE_VULKAN)
    target_compile_definitions(sencha_engine PUBLIC SENCHA_ENABLE_VULKAN)

    find_package(Vulkan REQUIRED)
    target_link_libraries(sencha_engine PUBLIC Vulkan::Vulkan)

    set(VMA_BUILD_DOCUMENTATION OFF CACHE BOOL "" FORCE)
    set(VMA_BUILD_SAMPLES       OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        VulkanMemoryAllocator
        GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
        GIT_TAG v3.2.1
    )
    FetchContent_MakeAvailable(VulkanMemoryAllocator)
    target_link_libraries(sencha_engine PRIVATE GPUOpen::VulkanMemoryAllocator)
    target_include_directories(sencha_engine SYSTEM PUBLIC
        "$<BUILD_INTERFACE:${vulkanmemoryallocator_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

    if(SENCHA_ENABLE_HOT_RELOAD)
        target_compile_definitions(sencha_engine PUBLIC SENCHA_ENABLE_HOT_RELOAD)

        set(ENABLE_HLSL             OFF CACHE BOOL "" FORCE)
        set(ENABLE_CTEST            OFF CACHE BOOL "" FORCE)
        set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
        set(BUILD_EXTERNAL          OFF CACHE BOOL "" FORCE)
        set(BUILD_TESTING           OFF CACHE BOOL "" FORCE)
        set(SKIP_GLSLANG_INSTALL    ON  CACHE BOOL "" FORCE)
        set(ENABLE_OPT              OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            glslang
            GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
            GIT_TAG        14.3.0
        )
        FetchContent_MakeAvailable(glslang)
        # PRIVATE: glslang is compiled into the engine .so and only leaks through
        # public headers behind SENCHA_ENABLE_HOT_RELOAD, which a game module
        # never defines. Keeping it off the export interface lets install(EXPORT)
        # succeed without exporting the glslang FetchContent targets.
        target_link_libraries(sencha_engine
            PRIVATE
                glslang::glslang
                glslang::SPIRV
                glslang-default-resource-limits
        )
    endif()

    if(NOT IMGUI_DIR)
        FetchContent_Declare(
            imgui
            GIT_REPOSITORY https://github.com/ocornut/imgui.git
            # The docking branch's tag; nothing in the tree docks, so the plain
            # release of the same version would serve.
            GIT_TAG        v1.91.9-docking
        )
        FetchContent_MakeAvailable(imgui)
        set(IMGUI_DIR "${imgui_SOURCE_DIR}")
    endif()

    add_library(sencha_imgui_support OBJECT
        "${IMGUI_DIR}/imgui.cpp"
        "${IMGUI_DIR}/imgui_draw.cpp"
        "${IMGUI_DIR}/imgui_tables.cpp"
        "${IMGUI_DIR}/imgui_widgets.cpp"
        "${IMGUI_DIR}/backends/imgui_impl_sdl3.cpp"
        "${IMGUI_DIR}/backends/imgui_impl_vulkan.cpp"
    )
    add_library(sencha::imgui_support ALIAS sencha_imgui_support)

    # SYSTEM so imgui's headers do not report diagnostics into whichever
    # first-party target includes them.
    target_include_directories(sencha_imgui_support SYSTEM
        PUBLIC
            "${IMGUI_DIR}"
            "${IMGUI_DIR}/backends"
    )
    target_link_libraries(sencha_imgui_support
        PUBLIC
            SDL3::SDL3
            Vulkan::Vulkan
    )
    target_compile_features(sencha_imgui_support PUBLIC cxx_std_20)

    # An OBJECT library, so ImGui's symbols reach the engine's export table for a
    # game module's debug panels; only the header dirs are public
    # (docs/building.md, Third-party linkage).
    target_link_libraries(sencha_engine PRIVATE sencha_imgui_support)
    target_include_directories(sencha_engine SYSTEM PUBLIC
        "$<BUILD_INTERFACE:${IMGUI_DIR}>"
        "$<BUILD_INTERFACE:${IMGUI_DIR}/backends>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

    # The generated export table resolves imported functions on its own, but a
    # consumer reaching imported DATA (GImGui, via the imgui_internal.h inline
    # helpers) must compile against a dllimport declaration or the reference
    # never targets the import table. ImGui anticipates DLL hosting with its
    # IMGUI_API macro on every function and on GImGui: export while compiling
    # into the engine, import everywhere else.
    if(WIN32)
        target_compile_definitions(sencha_imgui_support
            PRIVATE "IMGUI_API=__declspec(dllexport)")
        target_compile_definitions(sencha_engine
            PRIVATE   "IMGUI_API=__declspec(dllexport)"
            INTERFACE "IMGUI_API=__declspec(dllimport)")
        # binutils ld stops auto-exporting a DLL's symbols the moment any
        # symbol is explicitly dllexported, so without this the MinGW engine
        # would export ImGui and nothing else. MSVC has no equivalent problem:
        # its export table comes from the generated def file either way.
        if(NOT MSVC)
            target_link_options(sencha_engine PRIVATE "-Wl,--export-all-symbols")
        endif()
    endif()

    if(SENCHA_ENABLE_DEBUG_UI)
        target_compile_definitions(sencha_engine PUBLIC SENCHA_ENABLE_DEBUG_UI)
    endif()
endif()

if(SENCHA_ENABLE_RENDER_PROFILING)
    target_compile_definitions(sencha_engine PUBLIC SENCHA_ENABLE_RENDER_PROFILING)
endif()

# Build identity for render captures: a measurement that cannot name the build
# it came from cannot be compared against another one. Resolved at configure
# time, so a capture taken after later commits reports the configured SHA;
# reconfigure (or touch the cache) when that distinction matters.
execute_process(
    COMMAND git -C ${CMAKE_SOURCE_DIR} rev-parse --short HEAD
    OUTPUT_VARIABLE SENCHA_BUILD_SHA_VALUE
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT SENCHA_BUILD_SHA_VALUE)
    set(SENCHA_BUILD_SHA_VALUE "unknown")
endif()
target_compile_definitions(sencha_engine PRIVATE
    SENCHA_BUILD_SHA="${SENCHA_BUILD_SHA_VALUE}"
    SENCHA_BUILD_TYPE="${CMAKE_BUILD_TYPE}")

# ImGui exports itself through IMGUI_API, and Recast stays private to the engine.
set(_exported_thirdparty)
if(TARGET sencha_cook_thirdparty)
    list(APPEND _exported_thirdparty sencha_cook_thirdparty)
endif()
sencha_export_functions(sencha_engine ${_exported_thirdparty})

add_library(engine ALIAS sencha_engine)

# --- Install / export the SDK (engine-roadmap.md: SDK boundary, shipped) ---
# A game developer consumes prebuilt binaries via find_package(Sencha): the
# engine .so, the full public header tree, the generated ABI/SDK headers, and
# the few vendored headers that leak through public engine headers. The app and
# editor executables install from their own subdirectories.
include(CMakePackageConfigHelpers)

# Export as sencha::engine (matching the in-tree ALIAS), not sencha::sencha_engine:
# ALIAS targets are not exported, so the consumer-facing name comes from
# EXPORT_NAME + the NAMESPACE below.
set_target_properties(sencha_engine PROPERTIES EXPORT_NAME engine)

install(TARGETS sencha_engine
    EXPORT SenchaTargets
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

# Public engine headers, the generated ABI fingerprint + SDK version headers,
# and the component companions the public headers include.
install(DIRECTORY "${SENCHA_ENGINE_INCLUDE_DIR}/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated-public/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
get_target_property(_engine_companions sencha_engine SENCHA_COMPONENT_GENERATED_DIR)
install(DIRECTORY "${_engine_companions}/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    FILES_MATCHING PATTERN "*.sencha.h")

# The engine's component roster, for a game module's metadata to be validated
# against. SenchaConfig.cmake hands it to sencha_game_module through the
# imported engine target.
get_target_property(_engine_component_index sencha_engine SENCHA_COMPONENT_INDEX)
install(FILES "${_engine_component_index}"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Sencha"
    RENAME SenchaComponents.index)

# Vendored headers re-exposed by public engine headers (Vulkan builds only).
if(SENCHA_ENABLE_VULKAN)
    install(FILES "${vulkanmemoryallocator_SOURCE_DIR}/include/vk_mem_alloc.h"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    install(FILES "${IMGUI_DIR}/imgui.h" "${IMGUI_DIR}/imconfig.h"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
endif()

# Test support a game's own tests link beside sencha::engine and GoogleTest,
# which the game finds itself (docs/ui/architecture.md §12). Header-only, and
# only where the cook layer exists, because it cooks the sources it lays out.
if(SENCHA_ENABLE_COOK)
    add_library(sencha_testing INTERFACE)
    add_library(sencha::testing ALIAS sencha_testing)
    target_include_directories(sencha_testing INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/testing>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    target_link_libraries(sencha_testing INTERFACE sencha_engine)
    set_target_properties(sencha_testing PROPERTIES EXPORT_NAME testing)
    install(TARGETS sencha_testing EXPORT SenchaTargets)
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/testing/sencha"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
endif()

# The exported target set: an out-of-tree project sees sencha::engine with the
# install-tree include dir and SDL3/Vulkan as found dependencies.
install(EXPORT SenchaTargets
    FILE SenchaTargets.cmake
    NAMESPACE sencha::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Sencha")

configure_package_config_file(
    "${CMAKE_SOURCE_DIR}/cmake/SenchaConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/SenchaConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Sencha"
    PATH_VARS CMAKE_INSTALL_BINDIR CMAKE_INSTALL_INCLUDEDIR)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/SenchaConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/SenchaConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/SenchaConfigVersion.cmake"
    "${CMAKE_SOURCE_DIR}/cmake/SenchaGameModule.cmake"
    "${CMAKE_SOURCE_DIR}/cmake/SenchaComponentCodegen.cmake"
    "${CMAKE_SOURCE_DIR}/cmake/ValidateComponentIndex.cmake"
    "${CMAKE_SOURCE_DIR}/cmake/SenchaShaders.cmake"
    "${CMAKE_SOURCE_DIR}/cmake/EmbedSpirv.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Sencha")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/shaders/post_effect.glsli"
              "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh_view.glsli"
              "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh_material.glsli"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/sencha/shaders")

# The starter templates ship with the SDK as source, one directory each, so a
# new project begins as a copy of one. Each is complete on its own: its
# CMakeLists.txt is the standalone front door and refers to nothing above it.
# The in-tree half (templates/CMakeLists.txt, InTreeTemplate.cmake) is not
# installed. Build trees, cook output, the asset id map, and per-user editor
# state are the template's .gitignore, and stay out of the copy for the same
# reason they stay out of the repository.
file(GLOB _sencha_template_dirs LIST_DIRECTORIES true RELATIVE "${CMAKE_SOURCE_DIR}/templates"
    "${CMAKE_SOURCE_DIR}/templates/*")
foreach(_template IN LISTS _sencha_template_dirs)
    if(IS_DIRECTORY "${CMAKE_SOURCE_DIR}/templates/${_template}")
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/templates/${_template}/"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/sencha/templates/${_template}"
            PATTERN "build" EXCLUDE
            PATTERN ".cooked" EXCLUDE
            PATTERN "*.sworld.user.json" EXCLUDE)
    endif()
endforeach()
install(FILES "${CMAKE_SOURCE_DIR}/templates/README.md"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/sencha/templates")
