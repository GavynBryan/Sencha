#include <debug/DebugLineDrawing.h>

#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <debug/DebugLines.h>
#include <ecs/World.h>

DebugLineDrawing::DebugLineDrawing(ConsoleRegistry* console, const DebugLineDrawingDesc& desc)
    : Console(console)
    , CVar(desc.CVar)
    , Channel(desc.Channel)
{
    if (console == nullptr)
        return;
    console->RegisterCVar({
        .Name = CVar,
        .Owner = std::string(desc.Owner),
        .Type = CVarType::Bool,
        .DefaultValue = false,
        .CurrentValue = false,
        .Help = std::string(desc.Help),
        .Source = { std::string(desc.Owner) },
    });
}

bool DebugLineDrawing::Asked() const
{
    return ReadCVarBool(Console, CVar, false);
}

DebugLineList* DebugLineDrawing::Begin(World& world)
{
    const bool asked = Asked();
    if (!asked && !HasDrawn)
        return nullptr;
    HasDrawn = asked;
    if (!world.HasResource<DebugLineChannels>())
        world.AddResource<DebugLineChannels>();
    DebugLineChannels& channels = world.GetResource<DebugLineChannels>();
    DebugLineList& lines = channels.Lines(channels.Channel(Channel));
    lines.Clear();
    return asked ? &lines : nullptr;
}
