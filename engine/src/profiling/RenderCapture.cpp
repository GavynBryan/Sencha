#include <profiling/RenderCapture.h>

#include <core/json/JsonStringify.h>
#include <core/json/JsonValue.h>

#include <algorithm>
#include <sstream>

namespace
{
	constexpr double kToMs = 1000.0;

	// One flat name/number row per frame, shared by the JSON and CSV shapes
	// so the two formats cannot drift. Keys carry explicit units.
	struct FrameFields
	{
		const char* Key;
		double Value;
	};

	// Column names for the per-consumer scratch fields, built once: FrameFields
	// borrows its key pointer, and the tag set is closed, so one static table
	// serves every frame.
	const std::vector<std::string>& ScratchTagColumnNames()
	{
		static const std::vector<std::string> names = []
		{
			std::vector<std::string> out;
			for (std::size_t i = 0; i < ScratchTagCounters::kTagCount; ++i)
			{
				const std::string tag(ToString(static_cast<ScratchTag>(i)));
				out.push_back("scratch_" + tag + "_high_water_bytes");
				out.push_back("scratch_" + tag + "_failures_count");
			}
			return out;
		}();
		return names;
	}

	std::vector<FrameFields> BuildFrameFields(const RenderCapture::FrameRecord& record)
	{
		const TimingFrameSample& timing = record.Timing;
		const RenderStats& stats = record.Stats;
		std::vector<FrameFields> fields{
			{ "frame_index_count", static_cast<double>(stats.FrameIndex) },
			{ "raw_dt_ms", timing.RawDtSeconds * kToMs },
			{ "locked_dt_ms", timing.LockedDtSeconds * kToMs },
			{ "presentation_dt_ms", timing.PresentationDtSeconds * kToMs },
			{ "render_record_ms", timing.RenderRecordSeconds * kToMs },
			{ "frame_slot_wait_ms", timing.FrameSlotWaitSeconds * kToMs },
			{ "acquire_wait_ms", timing.AcquireWaitSeconds * kToMs },
			{ "image_fence_wait_ms", timing.ImageFenceWaitSeconds * kToMs },
			{ "submit_ms", timing.SubmitSeconds * kToMs },
			{ "present_ms", timing.PresentSeconds * kToMs },
			{ "total_frame_ms", timing.TotalFrameSeconds * kToMs },
			{ "limiter_wait_ms", timing.LimiterWaitSeconds * kToMs },
			{ "present_latency_estimate_ms", timing.PresentLatencyEstimateSeconds < 0.0 ? -1.0 : timing.PresentLatencyEstimateSeconds * kToMs },
			{ "frame_latency_estimate_ms", timing.FrameLatencyEstimateSeconds < 0.0 ? -1.0 : timing.FrameLatencyEstimateSeconds * kToMs },
			{ "fixed_ticks_count", static_cast<double>(timing.FixedTicks) },
			{ "relocations_count", static_cast<double>(timing.World.Relocations) },
			{ "relocations_high_water_count", static_cast<double>(timing.World.RelocationsHighWater) },
			{ "presented_bool", timing.Presented ? 1.0 : 0.0 },
			{ "swapchain_width_px", static_cast<double>(timing.SwapchainWidth) },
			{ "swapchain_height_px", static_cast<double>(timing.SwapchainHeight) },
			{ "present_mode_enum", static_cast<double>(timing.PresentMode) },
			{ "swapchain_image_count", static_cast<double>(timing.SwapchainImageCount) },
			{ "presents_outstanding_max", static_cast<double>(timing.PresentsOutstandingMax) },
			{ "present_wait_late_count", static_cast<double>(timing.PresentWaitLate) },
			{ "visible_objects_count", static_cast<double>(stats.VisibleObjects) },
			{ "draw_calls_count", static_cast<double>(stats.DrawCalls) },
			{ "submitted_triangles_count", static_cast<double>(stats.SubmittedTriangles) },
			{ "pipeline_switches_count", static_cast<double>(stats.PipelineSwitches) },
			{ "material_switches_count", static_cast<double>(stats.MaterialSwitches) },
			{ "instances_dropped_count", static_cast<double>(stats.InstancesDropped) },
			{ "decals_dropped_count", static_cast<double>(stats.DecalsDropped) },
			{ "lights_visible_count", static_cast<double>(stats.LightsVisible) },
			{ "lights_dropped_at_cap_count", static_cast<double>(stats.LightsDroppedAtCap) },
			{ "shadow_casting_lights_count", static_cast<double>(stats.ShadowCastingLights) },
			{ "shadow_views_rendered_count", static_cast<double>(stats.ShadowViewsRendered) },
			{ "point_shadow_faces_rendered_count", static_cast<double>(stats.PointShadowFacesRendered) },
			{ "shadow_caster_draws_count", static_cast<double>(stats.ShadowCasterDraws) },
			{ "shadow_casters_tested_count", static_cast<double>(stats.ShadowCastersTested) },
			{ "shadow_casters_visible_count", static_cast<double>(stats.ShadowCastersVisible) },
			{ "shadow_casters_dropped_count", static_cast<double>(stats.ShadowCastersDropped) },
			{ "shadow_instance_runs_count", static_cast<double>(stats.ShadowInstanceRuns) },
			{ "shadow_slots_held_count", static_cast<double>(stats.ShadowSlotsHeld) },
			{ "shadow_cache_hits_count", static_cast<double>(stats.ShadowCacheHits) },
			{ "shadow_requests_denied_count", static_cast<double>(stats.ShadowRequestsDenied) },
			{ "atlas_tiles_1024_count", static_cast<double>(stats.AtlasTiles1024) },
			{ "atlas_tiles_512_count", static_cast<double>(stats.AtlasTiles512) },
			{ "atlas_tiles_256_count", static_cast<double>(stats.AtlasTiles256) },
			{ "point_shadow_cubes_held_count", static_cast<double>(stats.PointShadowCubesHeld) },
			{ "shadow_tile_bytes", static_cast<double>(stats.ShadowTileBytes) },
			{ "caster_diff_events_count", static_cast<double>(stats.CasterDiffEvents) },
			{ "probe_volumes_resident_count", static_cast<double>(stats.ProbeVolumesResident) },
			{ "ui_draw_calls_count", static_cast<double>(stats.UiDrawCalls) },
			{ "ui_triangles_count", static_cast<double>(stats.UiTriangles) },
			{ "ui_texture_uploads_count", static_cast<double>(stats.UiTextureUploads) },
			{ "ui_texture_upload_bytes", static_cast<double>(stats.UiTextureUploadBytes) },
			{ "particles_live_count", static_cast<double>(stats.ParticlesLive) },
			{ "particle_capacity_count", static_cast<double>(stats.ParticleCapacity) },
			{ "particle_memory_bytes", static_cast<double>(stats.ParticleMemoryBytes) },
			{ "particle_effects_active_count", static_cast<double>(stats.ParticleEffectsActive) },
			{ "particle_emitters_active_count", static_cast<double>(stats.ParticleEmittersActive) },
			{ "particles_spawned_count", static_cast<double>(stats.ParticlesSpawned) },
			{ "particles_expired_count", static_cast<double>(stats.ParticlesExpired) },
			{ "particles_refused_count", static_cast<double>(stats.ParticlesRefused) },
			{ "particle_effects_refused_count", static_cast<double>(stats.ParticleEffectsRefused) },
			{ "particle_rays_cast_count", static_cast<double>(stats.ParticleRaysCast) },
			{ "particle_rays_refused_count", static_cast<double>(stats.ParticleRaysRefused) },
			{ "particles_destroyed_out_of_rays_count", static_cast<double>(stats.ParticlesDestroyedOutOfRays) },
			{ "particle_collisions_count", static_cast<double>(stats.ParticleCollisions) },
			{ "particle_contact_effects_count", static_cast<double>(stats.ParticleContactEffects) },
			{ "particle_contact_effects_refused_count", static_cast<double>(stats.ParticleContactEffectsRefused) },
			{ "particle_contact_marks_count", static_cast<double>(stats.ParticleContactMarks) },
			{ "particle_contact_marks_refused_count", static_cast<double>(stats.ParticleContactMarksRefused) },
			{ "particle_effects_paused_count", static_cast<double>(stats.ParticleEffectsPaused) },
			{ "particle_effects_far_count", static_cast<double>(stats.ParticleEffectsFar) },
			{ "particle_emitters_culled_count", static_cast<double>(stats.ParticleEmittersCulled) },
			{ "particles_visible_count", static_cast<double>(stats.ParticlesVisible) },
			{ "particles_drawn_count", static_cast<double>(stats.ParticlesDrawn) },
			{ "particle_draw_calls_count", static_cast<double>(stats.ParticleDrawCalls) },
			{ "particle_upload_bytes", static_cast<double>(stats.ParticleUploadBytes) },
			{ "particle_meshes_visible_count", static_cast<double>(stats.ParticleMeshesVisible) },
			{ "particle_meshes_drawn_count", static_cast<double>(stats.ParticleMeshesDrawn) },
			{ "particle_mesh_draw_calls_count", static_cast<double>(stats.ParticleMeshDrawCalls) },
			{ "particle_mesh_upload_bytes", static_cast<double>(stats.ParticleMeshUploadBytes) },
			{ "scratch_high_water_bytes", static_cast<double>(stats.ScratchHighWaterBytes) },
			{ "scratch_used_bytes", static_cast<double>(stats.ScratchUsedBytes) },
			{ "scratch_bytes_per_frame", static_cast<double>(stats.ScratchBytesPerFrame) },
			{ "scratch_alloc_failures_count", static_cast<double>(stats.ScratchAllocFailures) },
			{ "passes_skipped_count", static_cast<double>(stats.PassesSkipped) },
			{ "skinned_first_pose_count", static_cast<double>(stats.SkinnedFirstPose) },
			{ "skinned_refreshed_count", static_cast<double>(stats.SkinnedRefreshed) },
			{ "skinned_held_count", static_cast<double>(stats.SkinnedHeld) },
			{ "skinned_awaiting_first_pose_count", static_cast<double>(stats.SkinnedAwaitingFirstPose) },
			{ "skinned_bind_fallback_count", static_cast<double>(stats.SkinnedBindFallback) },
			{ "skinned_pose_failures_count", static_cast<double>(stats.SkinnedPoseFailures) },
			{ "posed_buffers_count", static_cast<double>(stats.PosedBuffers) },
			{ "posed_buffer_bytes", static_cast<double>(stats.PosedBufferBytes) },
			{ "linked_views_requested_count", static_cast<double>(stats.LinkedViewsRequested) },
			{ "linked_views_drawn_count", static_cast<double>(stats.LinkedViewsDrawn) },
			{ "linked_views_dropped_count", static_cast<double>(stats.LinkedViewsDropped) },
			{ "linked_views_depth_limited_count", static_cast<double>(stats.LinkedViewsDepthLimited) },
			{ "linked_views_below_area_count", static_cast<double>(stats.LinkedViewsBelowArea) },
			{ "linked_openings_closed_count", static_cast<double>(stats.LinkedOpeningsClosed) },
			{ "linked_surfaces_missing_count", static_cast<double>(stats.LinkedSurfacesMissing) },
			{ "linked_view_target_pixels_count", static_cast<double>(stats.LinkedViewTargetPixels) },
			{ "linked_view_drawn_pixels_count", static_cast<double>(stats.LinkedViewDrawnPixels) },
			{ "linked_view_target_bytes", static_cast<double>(stats.LinkedViewTargetBytes) },
			{ "linked_view_targets_resident_count", static_cast<double>(stats.LinkedViewTargetsResident) },
			{ "linked_view_queue_items_count", static_cast<double>(stats.LinkedViewQueueItems) },
			{ "linked_view_draw_calls_count", static_cast<double>(stats.LinkedViewDrawCalls) },
			{ "linked_view_composite_draws_count", static_cast<double>(stats.LinkedViewCompositeDraws) },
			{ "linked_view_fallback_draws_count", static_cast<double>(stats.LinkedViewFallbackDraws) },
			{ "particles_dropped_from_linked_views_count", static_cast<double>(stats.ParticlesDroppedFromLinkedViews) },
			{ "light_image_candidates_count", static_cast<double>(stats.LightImageCandidates) },
			{ "light_images_packed_count", static_cast<double>(stats.LightImagesPacked) },
			{ "light_images_dropped_count", static_cast<double>(stats.LightImagesDropped) },
			{ "light_image_shadows_count", static_cast<double>(stats.LightImageShadows) },
			{ "light_image_shadows_denied_count", static_cast<double>(stats.LightImageShadowsDenied) },
			{ "reflection_volumes_without_cube_count", static_cast<double>(stats.ReflectionVolumesWithoutCube) },
			{ "reflection_faces_drawn_count", static_cast<double>(stats.ReflectionFacesDrawn) },
			{ "reflection_faces_put_off_count", static_cast<double>(stats.ReflectionFacesPutOff) },
			{ "decal_mark_pieces_count", static_cast<double>(stats.DecalMarkPieces) },
			{ "decal_marks_waiting_count", static_cast<double>(stats.DecalMarksWaiting) },
			{ "decal_marks_refused_count", static_cast<double>(stats.DecalMarksRefused) },
		};
		// Per-consumer slice columns, appended so the fixed set above keeps its
		// order: a capture that shows the budget exhausted can then say which
		// consumer took it.
		const std::vector<std::string>& tagColumns = ScratchTagColumnNames();
		for (std::size_t i = 0; i < ScratchTagCounters::kTagCount; ++i)
		{
			fields.push_back({ tagColumns[i * 2].c_str(),
			                   static_cast<double>(stats.ScratchTagHighWaterBytes[i]) });
			fields.push_back({ tagColumns[i * 2 + 1].c_str(),
			                   static_cast<double>(stats.ScratchTagFailures[i]) });
		}
		return fields;
	}

	// GPU scope columns append after the fixed fields: "<scope>_gpu_ms",
	// -1 when the span was not collected that frame.
	double GpuScopeValue(const TimingFrameSample& timing, std::uint32_t index)
	{
		return timing.GpuScopes[index].Valid
			? static_cast<double>(timing.GpuScopes[index].Milliseconds)
			: -1.0;
	}

	std::string GpuScopeKey(std::uint32_t index)
	{
		std::string key = ToString(static_cast<GpuScope>(index));
		for (char& c : key)
		{
			if (c == '/')
				c = '_';
		}
		return key + "_gpu_ms";
	}

	// CPU scope columns append after the GPU ones: "<scope>_cpu_ms", negative
	// when the scope was not measured that frame.
	double CpuScopeValue(const TimingFrameSample& timing, std::uint32_t index)
	{
		return static_cast<double>(
			timing.CpuScopes.Get(static_cast<CpuScope>(index)));
	}

	std::string CpuScopeKey(std::uint32_t index)
	{
		std::string key = ToString(static_cast<CpuScope>(index));
		for (char& c : key)
		{
			if (c == '/')
				c = '_';
		}
		return key + "_cpu_ms";
	}
}

void RenderCapture::Start(std::size_t frameLimit)
{
	const std::size_t capacity = std::clamp(frameLimit, kDefaultCapacityFrames, kMaxCapacityFrames);
	if (Records.size() < capacity)
		Records.resize(capacity);
	Head = 0;
	Count = 0;
	RemainingFrames = frameLimit;
	Recording = true;
}

void RenderCapture::Append(const TimingFrameSample& timing, const RenderStats& stats)
{
	if (!Recording || Records.empty())
		return;

	Records[Head] = FrameRecord{ .Timing = timing, .Stats = stats };
	Head = (Head + 1) % Records.size();
	if (Count < Records.size())
		++Count;
	++Version;

	if (RemainingFrames > 0 && --RemainingFrames == 0)
		Recording = false;
}

const RenderCapture::FrameRecord& RenderCapture::GetChronological(std::size_t index) const
{
	const std::size_t start = Count == Records.size() ? Head : 0;
	return Records[(start + index) % Records.size()];
}

std::string RenderCapture::SerializeJson(
	const std::vector<MetadataPair>& cvarSnapshot) const
{
	JsonValue::Object envelope;
	envelope.emplace_back("schema_version",
	                      JsonValue(static_cast<double>(kSchemaVersion)));
	envelope.emplace_back("frame_count", JsonValue(static_cast<double>(Count)));

	JsonValue::Object environment;
	for (const MetadataPair& pair : Environment)
		environment.emplace_back(pair.first, JsonValue(pair.second));
	envelope.emplace_back("environment", JsonValue(std::move(environment)));

	JsonValue::Object cvars;
	for (const MetadataPair& pair : cvarSnapshot)
		cvars.emplace_back(pair.first, JsonValue(pair.second));
	envelope.emplace_back("cvars", JsonValue(std::move(cvars)));

	JsonValue::Array frames;
	frames.reserve(Count);
	for (std::size_t index = 0; index < Count; ++index)
	{
		const FrameRecord& record = GetChronological(index);
		JsonValue::Object frame;
		for (const FrameFields& field : BuildFrameFields(record))
			frame.emplace_back(field.Key, JsonValue(field.Value));
		for (std::uint32_t scope = 0; scope < kGpuScopeCount; ++scope)
			frame.emplace_back(GpuScopeKey(scope),
			                   JsonValue(GpuScopeValue(record.Timing, scope)));
		for (std::uint32_t scope = 0; scope < kCpuScopeCount; ++scope)
			frame.emplace_back(CpuScopeKey(scope),
			                   JsonValue(CpuScopeValue(record.Timing, scope)));
		frames.push_back(JsonValue(std::move(frame)));
	}
	envelope.emplace_back("frames", JsonValue(std::move(frames)));

	return JsonStringify(JsonValue(std::move(envelope)), /*pretty*/ false);
}

std::string RenderCapture::SerializeCsv() const
{
	std::ostringstream out;

	bool firstColumn = true;
	const auto column = [&](const std::string& text)
	{
		if (!firstColumn)
			out << ',';
		out << text;
		firstColumn = false;
	};

	if (Count > 0)
	{
		for (const FrameFields& field : BuildFrameFields(GetChronological(0)))
			column(field.Key);
		for (std::uint32_t scope = 0; scope < kGpuScopeCount; ++scope)
			column(GpuScopeKey(scope));
		for (std::uint32_t scope = 0; scope < kCpuScopeCount; ++scope)
			column(CpuScopeKey(scope));
	}
	out << '\n';

	for (std::size_t index = 0; index < Count; ++index)
	{
		const FrameRecord& record = GetChronological(index);
		firstColumn = true;
		for (const FrameFields& field : BuildFrameFields(record))
			column(std::to_string(field.Value));
		for (std::uint32_t scope = 0; scope < kGpuScopeCount; ++scope)
			column(std::to_string(GpuScopeValue(record.Timing, scope)));
		for (std::uint32_t scope = 0; scope < kCpuScopeCount; ++scope)
			column(std::to_string(CpuScopeValue(record.Timing, scope)));
		out << '\n';
	}
	return out.str();
}
