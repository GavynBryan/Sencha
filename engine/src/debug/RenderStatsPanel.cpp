#include <debug/RenderStatsPanel.h>

#include "NamedValueTable.h"

#include <core/console/ConsoleRegistry.h>
#include <debug/DebugOverlayColors.h>
#include <render/RenderDebugView.h>

#include <imgui.h>

#include <cinttypes>

namespace
{
constexpr int kValuesPerRow = 3;

float KiB(std::uint64_t bytes)
{
	return static_cast<float>(bytes) / 1024.0f;
}

float MiB(std::uint64_t bytes)
{
	return KiB(bytes) / 1024.0f;
}

void DrawForwardPass(const RenderStats& stats)
{
	ImGui::SeparatorText("Forward pass");
	if (!BeginNamedValueTable("forward", kValuesPerRow))
		return;
	DrawNamedValue("objects", "%u", stats.VisibleObjects);
	DrawNamedValue("draws", "%u", stats.DrawCalls);
	DrawNamedValue("triangles", "%u", stats.SubmittedTriangles);
	DrawNamedValue("pipeline binds", "%u", stats.PipelineSwitches);
	DrawNamedValue("material binds", "%u", stats.MaterialSwitches);
	DrawFailureCount("dropped", stats.InstancesDropped);
	DrawFailureCount("decals dropped", stats.DecalsDropped);
	EndNamedValueTable();
}

void DrawLights(const RenderStats& stats)
{
	ImGui::SeparatorText("Lights");
	if (!BeginNamedValueTable("lights", kValuesPerRow))
		return;
	DrawNamedValue("packed", "%u", stats.LightsVisible);
	DrawNamedValue("dropped at cap", "%u", stats.LightsDroppedAtCap);
	DrawNamedValue("casting shadows", "%u", stats.ShadowCastingLights);
	DrawNamedValue("probe volumes", "%u", stats.ProbeVolumesResident);
	EndNamedValueTable();
}

void DrawAuthoredUi(const RenderStats& stats)
{
	ImGui::SeparatorText("Authored UI");
	if (!BeginNamedValueTable("authored_ui", kValuesPerRow))
		return;
	DrawNamedValue("draws", "%u", stats.UiDrawCalls);
	DrawNamedValue("triangles", "%u", stats.UiTriangles);
	// Uploads go on a row of their own.
	ImGui::TableNextRow();
	// Normally zero. A number that stays above it is a document making again an atlas
	// it already had.
	DrawNamedValue("texture uploads", "%u", stats.UiTextureUploads);
	DrawNamedValue("uploaded", "%.1f KiB", KiB(stats.UiTextureUploadBytes));
	EndNamedValueTable();
}

std::uint32_t VisibleButNotDrawn(std::uint32_t visible, std::uint32_t drawn)
{
	return visible > drawn ? visible - drawn : 0;
}

std::uint32_t ParticlesNotDrawn(const RenderStats& stats)
{
	return VisibleButNotDrawn(stats.ParticlesVisible, stats.ParticlesDrawn)
	     + VisibleButNotDrawn(stats.ParticleMeshesVisible, stats.ParticleMeshesDrawn);
}

void DrawParticles(const RenderStats& stats)
{
	ImGui::SeparatorText("Particles");
	if (!BeginNamedValueTable("particles", kValuesPerRow))
		return;
	DrawNamedValue("live", "%u", stats.ParticlesLive);
	DrawNamedValue("capacity", "%u", stats.ParticleCapacity);
	DrawNamedValue("memory", "%.1f MiB", MiB(stats.ParticleMemoryBytes));
	DrawNamedValue("effects", "%u", stats.ParticleEffectsActive);
	DrawNamedValue("effects paused", "%u", stats.ParticleEffectsPaused);
	DrawNamedValue("effects far", "%u", stats.ParticleEffectsFar);
	DrawNamedValue("emitters", "%u", stats.ParticleEmittersActive);
	DrawNamedValue("emitters culled", "%u", stats.ParticleEmittersCulled);
	DrawNamedValue("upload", "%.1f KiB", KiB(stats.ParticleUploadBytes));
	DrawNamedValue("spawned", "%u", stats.ParticlesSpawned);
	DrawNamedValue("expired", "%u", stats.ParticlesExpired);
	DrawNamedValue("visible", "%u", stats.ParticlesVisible);
	DrawFailureCount("refused", stats.ParticlesRefused);
	DrawFailureCount("effects refused", stats.ParticleEffectsRefused);
	DrawFailureCount("not drawn", ParticlesNotDrawn(stats));
	EndNamedValueTable();
}

void DrawParticleMeshes(const RenderStats& stats)
{
	if (stats.ParticleMeshesVisible == 0 || !BeginNamedValueTable("particle_meshes", kValuesPerRow))
		return;
	DrawNamedValue("meshes visible", "%u", stats.ParticleMeshesVisible);
	DrawNamedValue("meshes drawn", "%u", stats.ParticleMeshesDrawn);
	DrawNamedValue("mesh draws", "%u", stats.ParticleMeshDrawCalls);
	DrawNamedValue("mesh upload", "%.1f KiB", KiB(stats.ParticleMeshUploadBytes));
	EndNamedValueTable();
}

void DrawParticleRays(const RenderStats& stats)
{
	const bool anyAsked = stats.ParticleRaysCast > 0 || stats.ParticleRaysRefused > 0;
	if (!anyAsked || !BeginNamedValueTable("particle_rays", kValuesPerRow))
		return;
	DrawNamedValue("rays", "%u", stats.ParticleRaysCast);
	DrawNamedValue("out of rays", "%u", stats.ParticleRaysRefused);
	DrawNamedValue("lost to no rays", "%u", stats.ParticlesDestroyedOutOfRays);
	DrawNamedValue("contacts", "%u", stats.ParticleCollisions);
	DrawNamedValue("contact effects", "%u", stats.ParticleContactEffects);
	DrawNamedValue("contact effects refused", "%u", stats.ParticleContactEffectsRefused);
	DrawNamedValue("contact marks", "%u", stats.ParticleContactMarks);
	DrawNamedValue("contact marks refused", "%u", stats.ParticleContactMarksRefused);
	EndNamedValueTable();
}

float ShadowCacheHitPercent(const RenderStats& stats)
{
	const std::uint32_t cacheable = stats.ShadowCacheHits + stats.ShadowViewsRendered;
	return cacheable > 0 ? 100.0f * static_cast<float>(stats.ShadowCacheHits) / static_cast<float>(cacheable) : 0.0f;
}

void DrawShadows(const RenderStats& stats)
{
	ImGui::SeparatorText("Shadows");
	if (!BeginNamedValueTable("shadows", kValuesPerRow))
		return;
	DrawNamedValue("slots", "%u", stats.ShadowSlotsHeld);
	DrawNamedValue("denied", "%u", stats.ShadowRequestsDenied);
	DrawNamedValue("views rendered", "%u", stats.ShadowViewsRendered);
	DrawNamedValue("caster draws", "%u", stats.ShadowCasterDraws);
	DrawNamedValue("casters tested", "%u", stats.ShadowCastersTested);
	DrawNamedValue("casters visible", "%u", stats.ShadowCastersVisible);
	DrawNamedValue("instance runs", "%u", stats.ShadowInstanceRuns);
	DrawNamedValue("cache hits", "%u", stats.ShadowCacheHits);
	DrawNamedValue("cache hit rate", "%.0f %%", ShadowCacheHitPercent(stats));
	DrawNamedValue("diff events", "%u", stats.CasterDiffEvents);
	DrawNamedValue("point cubes", "%u", stats.PointShadowCubesHeld);
	DrawNamedValue("faces rendered", "%u", stats.PointShadowFacesRendered);
	DrawNamedValue("1024 tiles", "%u", stats.AtlasTiles1024);
	DrawNamedValue("512 tiles", "%u", stats.AtlasTiles512);
	DrawNamedValue("256 tiles", "%u", stats.AtlasTiles256);
	DrawNamedValue("atlas", "%.1f MiB", MiB(stats.ShadowTileBytes));
	EndNamedValueTable();
}

void DrawSkinning(const RenderStats& stats)
{
	ImGui::SeparatorText("Skinning");
	if (!BeginNamedValueTable("skinning", kValuesPerRow))
		return;
	DrawNamedValue("first pose", "%u", stats.SkinnedFirstPose);
	DrawNamedValue("refreshed", "%u", stats.SkinnedRefreshed);
	DrawNamedValue("held", "%u", stats.SkinnedHeld);
	DrawNamedValue("awaiting", "%u", stats.SkinnedAwaitingFirstPose);
	DrawNamedValue("bind fallback", "%u", stats.SkinnedBindFallback);
	DrawFailureCount("failures", stats.SkinnedPoseFailures);
	DrawNamedValue("posed buffers", "%u", stats.PosedBuffers);
	DrawNamedValue("buffer memory", "%.1f MiB", MiB(stats.PosedBufferBytes));
	EndNamedValueTable();
}

// One line for each consumer, so that when scratch runs out this shows who filled it,
// and not only who asked last.
void DrawScratchByConsumer(const RenderStats& stats)
{
	for (std::size_t i = 0; i < ScratchTagCounters::kTagCount; ++i)
	{
		const std::uint64_t peak = stats.ScratchTagHighWaterBytes[i];
		const std::uint32_t failures = stats.ScratchTagFailures[i];
		if (peak == 0 && failures == 0)
			continue;
		const char* const name = ToString(static_cast<ScratchTag>(i)).data();
		if (failures > 0)
			ImGui::TextColored(DebugColors::Error, "%-24s %8.1f KiB peak, %u failed", name, KiB(peak), failures);
		else
			ImGui::Text("%-24s %8.1f KiB peak", name, KiB(peak));
	}
}

void DrawFrameServices(const RenderStats& stats)
{
	ImGui::SeparatorText("Frame services");
	if (BeginNamedValueTable("frame_services", kValuesPerRow))
	{
		DrawNamedValue("scratch used", "%.1f KiB", KiB(stats.ScratchUsedBytes));
		DrawNamedValue("scratch size", "%.1f KiB", KiB(stats.ScratchBytesPerFrame));
		DrawNamedValue("most used", "%.1f KiB", KiB(stats.ScratchHighWaterBytes));
		DrawFailureCount("scratch failures", stats.ScratchAllocFailures);
		DrawFailureCount("passes skipped", stats.PassesSkipped);
		EndNamedValueTable();
	}
	DrawScratchByConsumer(stats);
}
}

RenderStatsPanel::RenderStatsPanel(const RenderProfileMode& activeMode,
                                   const RenderStatsHistory& history,
                                   ConsoleRegistry& console)
	: ActiveMode(activeMode)
	, History(history)
	, Console(console)
{
}

DebugWindowDesc RenderStatsPanel::Describe() const
{
	return { .Id = "render_stats", .Title = "Render Stats", .DefaultSize = Vec2d(600.0f, 520.0f) };
}

void RenderStatsPanel::DrawContents()
{
	ImGui::Text("render.profile.mode: %s", ToString(ActiveMode));

	DrawDebugViewChoice();

	if (ActiveMode < RenderProfileMode::Counters)
	{
		ImGui::TextDisabled("Counters off. Set render.profile.mode counters.");
		return;
	}

	const RenderStats* stats = History.Latest();
	if (stats == nullptr)
	{
		ImGui::TextDisabled("No completed frame yet.");
		return;
	}

	ImGui::Text("frame %" PRIu64, stats->FrameIndex);
	DrawForwardPass(*stats);
	DrawLights(*stats);
	DrawAuthoredUi(*stats);
	DrawParticles(*stats);
	DrawParticleMeshes(*stats);
	DrawParticleRays(*stats);
	DrawShadows(*stats);
	DrawSkinning(*stats);
	DrawFrameServices(*stats);
}

void RenderStatsPanel::DrawDebugViewChoice()
{
	RenderDebugView debugView = RenderDebugView::None;
	if (const CVarMetadata* cvar = Console.FindCVar("render.debug.view");
	    cvar != nullptr && std::holds_alternative<std::string>(cvar->CurrentValue))
	{
		(void)ParseRenderDebugView(
			std::get<std::string>(cvar->CurrentValue), debugView);
	}
	if (ImGui::BeginCombo("Debug view", RenderDebugViewLabel(debugView)))
	{
		for (std::uint32_t index = 0; index < kRenderDebugViewCount; ++index)
		{
			const RenderDebugView candidate = static_cast<RenderDebugView>(index);
			const bool selected = candidate == debugView;
			if (ImGui::Selectable(RenderDebugViewLabel(candidate), selected))
			{
				(void)Console.SetCVar(
					"render.debug.view", std::string{ ToString(candidate) },
					{ "Render Stats panel" }, ConsolePhase::GameplayStarted);
			}
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
}
