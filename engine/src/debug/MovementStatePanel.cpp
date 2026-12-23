#include <debug/MovementStatePanel.h>

#include <assets/data/DataAssetCache.h>
#include <debug/DebugOverlayColors.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/CharacterTuning.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementProfileBindingCache.h>

#include <imgui.h>

#include <cmath>
#include <utility>
#include <vector>

namespace
{
    const char* SupportText(SupportKind kind)
    {
        switch (kind)
        {
        case SupportKind::None: return "in the air";
        case SupportKind::Stable: return "on stable ground";
        case SupportKind::Steep: return "on steep ground";
        }
        return "unknown";
    }
}

MovementStatePanel::MovementStatePanel(World& world, const DataAssetCache* dataAssets)
    : WorldState(world)
    , DataAssets(dataAssets)
{
}

DebugWindowDesc MovementStatePanel::Describe() const
{
    return { .Id = "movement", .Title = "Movement", .DefaultSize = Vec2d(420.0f, 560.0f) };
}

void MovementStatePanel::DrawContents()
{
    if (!WorldState.IsRegistered<CharacterMovement>())
    {
        ImGui::TextDisabled("This world has no movement characters.");
        return;
    }

    DrawSelector();
    if (!WorldState.IsAlive(Selected))
        return;

    DrawFacts(Selected);
    DrawReloadStatus();
    DrawResolvedTuning(Selected);
}

void MovementStatePanel::DrawSelector()
{
    if (QueryWorld != &WorldState)
    {
        Characters.emplace(WorldState);
        QueryWorld = &WorldState;
    }

    std::vector<EntityId> entities;
    Characters->ForEachChunk([&entities](auto& view)
    {
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            entities.push_back(view.Entity(i));
    });

    if (entities.empty())
    {
        ImGui::TextDisabled("No characters are spawned.");
        Selected = EntityId{};
        return;
    }

    // Identity is generational, so a stale selection is dropped rather than
    // silently following whatever now occupies the index.
    if (!WorldState.IsAlive(Selected))
        Selected = entities.front();

    if (entities.size() > 1)
    {
        const std::string current = std::to_string(Selected.Index);
        if (ImGui::BeginCombo("Character", current.c_str()))
        {
            for (const EntityId entity : entities)
            {
                const std::string label = std::to_string(entity.Index);
                if (ImGui::Selectable(label.c_str(), entity == Selected))
                    Selected = entity;
            }
            ImGui::EndCombo();
        }
    }
}

void MovementStatePanel::DrawFacts(EntityId entity)
{
    const World& world = std::as_const(WorldState);

    if (const SupportState* support = world.TryGet<SupportState>(entity))
    {
        ImGui::Text("Support: %s", SupportText(support->Kind));
        if (support->Kind != SupportKind::None)
            ImGui::Text("Surface friction: %.2f", support->SurfaceFriction);
    }
    if (const Immersion* immersion = world.TryGet<Immersion>(entity))
    {
        if (immersion->Fraction > 0.0f)
            ImGui::Text("Immersion: %.0f%%", immersion->Fraction * 100.0f);
    }

    if (const CharacterMovement* movement = world.TryGet<CharacterMovement>(entity))
    {
        if (const auto* modes = world.TryGetResource<LocomotionModeRegistry>())
        {
            if (const LocomotionModeEntry* mode = modes->Find(movement->Mode))
                ImGui::Text("Mode: %s", mode->Name.c_str());
        }
    }

    if (const KinematicState* kinematic = world.TryGet<KinematicState>(entity))
    {
        const Vec3d up(0.0f, 1.0f, 0.0f);
        const float vertical = kinematic->Velocity.Dot(up);
        const Vec3d planar = kinematic->Velocity - up * vertical;
        const float speed = planar.Magnitude();
        ImGui::Text("Speed: %.2f m/s planar, %.2f m/s vertical", speed, vertical);

        PlanarSpeed[SampleCursor] = speed;
        VerticalSpeed[SampleCursor] = vertical;
        SampleCursor = (SampleCursor + 1) % PlanarSpeed.size();

        ImGui::PlotLines("##planar", PlanarSpeed.data(),
                         static_cast<int>(PlanarSpeed.size()), static_cast<int>(SampleCursor),
                         "planar speed", 0.0f, FLT_MAX, ImVec2(-1.0f, 4.0f * ImGui::GetTextLineHeight()));
        ImGui::SetItemTooltip("Sampled once per drawn frame, not per fixed tick.");
    }

    if (const GameplayTagContainer* tags = world.TryGet<GameplayTagContainer>(entity))
    {
        if (const auto* registry = world.TryGetResource<GameplayTagRegistry>())
        {
            std::string held;
            for (std::uint8_t i = 0; i < tags->Count; ++i)
            {
                const std::string_view name = registry->GetName(tags->Tags[i]);
                if (!name.starts_with("movement."))
                    continue;
                if (!held.empty())
                    held += ", ";
                held += name;
            }
            ImGui::TextWrapped("Tags: %s", held.empty() ? "none" : held.c_str());
        }
    }
}

void MovementStatePanel::DrawReloadStatus()
{
    const MovementTuningSource* source =
        std::as_const(WorldState).TryGet<MovementTuningSource>(Selected);
    if (source == nullptr || DataAssets == nullptr)
        return;

    ImGui::Separator();
    if (!source->Profile.IsValid())
    {
        ImGui::TextDisabled("No movement profile: defaults plus the MoveSpeed attribute.");
        return;
    }

    ImGui::Text("Profile: %.*s",
                static_cast<int>(DataAssets->GetName(source->Profile.Value).size()),
                DataAssets->GetName(source->Profile.Value).data());

    const uint64_t version = DataAssets->GetReloadVersion(source->Profile.Value);
    if (version != LastReloadVersion)
    {
        // Counted rather than shown raw: what a designer wants to know is that
        // the save they just made reached the running game.
        if (LastReloadVersion != 0)
            ++ReloadsSeen;
        LastReloadVersion = version;
    }
    ImGui::Text("Hot reloads seen: %u", ReloadsSeen);

    if (const auto* bindings = WorldState.TryGetResource<MovementProfileBindingCache>())
        ImGui::Text("Bindings rebuilt: %llu", static_cast<unsigned long long>(bindings->RebuildCount()));

    if (!LastBindError.empty())
        ImGui::TextColored(DebugColors::Warning, "%s", LastBindError.c_str());
}

void MovementStatePanel::DrawResolvedTuning(EntityId entity)
{
    const World& world = std::as_const(WorldState);
    const CharacterMovement* movement = world.TryGet<CharacterMovement>(entity);
    if (movement == nullptr)
        return;

    ImGui::Separator();
    if (const ResolvedMovementTuning* tuning = world.TryGet<ResolvedMovementTuning>(entity))
    {
        if (ImGui::BeginTable("tuning", 2, ImGuiTableFlags_RowBg))
        {
            for (const MovementTuningField& field : MovementTuningFields())
            {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(std::string(field.Key).c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%.3f", tuning->*field.Resolved);
            }
            ImGui::EndTable();
        }
    }

    auto* bindings = WorldState.TryGetResource<MovementProfileBindingCache>();
    if (bindings == nullptr)
        return;

    // Collected here and only here: the fixed tick keeps resolving without a
    // trace, so an open panel costs one extra resolve for one entity.
    std::string error;
    const MovementResolveResult resolved = ResolveCharacterTuning(
        world, entity, world.TryGet<MovementIntent>(entity), *bindings, &error, /*collectTrace*/ true);
    if (!error.empty())
        LastBindError = error;
    if (resolved.Trace.empty())
        return;

    ImGui::Separator();
    ImGui::TextUnformatted("Rules");
    for (std::size_t index = 0; index < resolved.Trace.size(); ++index)
    {
        const MovementLayerTrace& layer = resolved.Trace[index];
        const std::string name = layer.Name.empty()
            ? layer.SourcePath : layer.Name;
        if (layer.Matched)
        {
            ImGui::BulletText("%s", name.c_str());
        }
        else
        {
            ImGui::TextDisabled("   %s (%s)", name.c_str(),
                                layer.Failure.empty() ? "off" : layer.Failure.c_str());
        }
    }
}
