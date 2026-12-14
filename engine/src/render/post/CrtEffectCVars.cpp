#include <render/post/CrtEffectCVars.h>

#include <core/console/ConsoleRegistry.h>
#include <ecs/World.h>
#include <render/post/CrtEffect.h>
#include <render/post/PostEffectContributions.h>

#include <memory>
#include <string>

namespace
{
struct CrtSettings
{
    bool Enabled = false;
    float Intensity = 1.0f;
    CrtEffectParams Look;
    PresentationWriterId Writer;
};

void Hold(World& world, PostEffectId effect, CrtSettings& settings)
{
    if (!settings.Writer.IsValid())
        settings.Writer = RegisterPresentationWriter(world, "render.crt");
    if (!settings.Enabled || settings.Intensity <= 0.0f)
    {
        ClearPostEffectsOf(world, settings.Writer);
        return;
    }
    PostEffectContribution contribution;
    contribution.Owner = PresentationOwner{ .Writer = settings.Writer, .Holder = {} };
    contribution.Weight = settings.Intensity;
    contribution.Params = settings.Look.ToParams();
    contribution.Lifetime = PostEffectLifetime::Session;
    SetPostEffect(world, effect, contribution);
}

struct LookTunable
{
    const char* Name;
    float CrtEffectParams::* Field;
    double Min;
    double Max;
    const char* Help;
};

constexpr LookTunable kLook[] = {
    { "render.crt.curvature", &CrtEffectParams::Curvature, 0.0, 0.5,
      "How far the screen's corners pull in, as a fraction of its half extent." },
    { "render.crt.corner_radius", &CrtEffectParams::CornerRadius, 0.0, 0.5,
      "Radius of the screen's rounded corners, in half extents." },
    { "render.crt.vignette", &CrtEffectParams::Vignette, 0.0, 1.0,
      "How much darker the corners are than the centre." },
    { "render.crt.lines", &CrtEffectParams::LineCount, 0.0, 2160.0, "Scanlines over the screen's height." },
    { "render.crt.source_lines", &CrtEffectParams::SourceLines, 0.0, 2160.0,
      "Rows the picture is sampled at, for the look of a low-resolution signal. 0 samples the frame as drawn." },
    { "render.crt.scanlines", &CrtEffectParams::ScanlineStrength, 0.0, 1.0,
      "How dark the gap between two scanlines is." },
    { "render.crt.mask", &CrtEffectParams::MaskStrength, 0.0, 1.0,
      "How strongly the phosphor stripes tint the picture." },
    { "render.crt.mask_pitch", &CrtEffectParams::MaskPitchPixels, 2.0, 16.0,
      "Width of one red, green and blue triad, in window pixels." },
    { "render.crt.blur", &CrtEffectParams::BlurTexels, 0.0, 4.0, "Horizontal smear, in texels to each side." },
    { "render.crt.gain", &CrtEffectParams::Gain, 0.0, 4.0,
      "Brightness given back for what the scanlines and mask take." },
};
}

void RegisterCrtEffectCVars(ConsoleRegistry& registry, World& world, const PostEffectCatalog& effects)
{
    const PostEffectId effect = effects.Find(kCrtEffectName);
    if (!effect.IsValid())
        return;
    const auto settings = std::make_shared<CrtSettings>();
    World* entities = &world;

    registry.RegisterCVar({
        .Name = "render.crt.enabled",
        .Owner = "engine",
        .Type = CVarType::Bool,
        .DefaultValue = false,
        .CurrentValue = false,
        .Flags = CVarFlags::Archive,
        .Help = "Shows the frame through a CRT screen: curved glass, scanlines and phosphor stripes.",
        .Source = { "player settings" },
        .OnChange = [=](const CVarChangeContext& ctx) {
            settings->Enabled = std::get<bool>(ctx.NewValue);
            Hold(*entities, effect, *settings);
        },
    });
    registry.RegisterCVar({
        .Name = "render.crt.intensity",
        .Owner = "engine",
        .Type = CVarType::Double,
        .DefaultValue = 1.0,
        .CurrentValue = 1.0,
        .Flags = CVarFlags::Archive,
        .Help = "How strong the CRT screen is. 0 leaves the frame untouched, 1 is the whole look.",
        .Source = { "player settings" },
        .Min = 0.0,
        .Max = 1.0,
        .OnChange = [=](const CVarChangeContext& ctx) {
            settings->Intensity = static_cast<float>(std::get<double>(ctx.NewValue));
            Hold(*entities, effect, *settings);
        },
    });
    for (const LookTunable& tunable : kLook)
    {
        const double authored = static_cast<double>(CrtEffectParams{}.*tunable.Field);
        registry.RegisterCVar({
            .Name = tunable.Name,
            .Owner = "engine",
            .Type = CVarType::Double,
            .DefaultValue = authored,
            .CurrentValue = authored,
            .Flags = CVarFlags::None,
            .Help = tunable.Help,
            .Source = { "engine" },
            .Min = tunable.Min,
            .Max = tunable.Max,
            .OnChange = [=](const CVarChangeContext& ctx) {
                settings->Look.*tunable.Field = static_cast<float>(std::get<double>(ctx.NewValue));
                Hold(*entities, effect, *settings);
            },
        });
    }
}
