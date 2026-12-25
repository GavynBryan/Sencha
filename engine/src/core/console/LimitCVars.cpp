#include <core/console/LimitCVars.h>

#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>

#include <variant>

void RegisterLiveLimit(ConsoleRegistry& console, const char* name, std::uint32_t& limit, double maximum,
                       const char* help, double minimum)
{
    (void)console.RegisterCVar({
        .Name = name,
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(limit),
        .CurrentValue = static_cast<std::int64_t>(limit),
        .Flags = CVarFlags::None,
        .Help = help,
        .Source = { "engine" },
        .Min = minimum,
        .Max = maximum,
        .OnChange = [&limit](const CVarChangeContext& ctx) {
            limit = static_cast<std::uint32_t>(std::get<std::int64_t>(ctx.NewValue));
        },
    });
    limit = static_cast<std::uint32_t>(ReadCVarInt(&console, name, limit));
}
