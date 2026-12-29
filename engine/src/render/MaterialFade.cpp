#include <render/MaterialFade.h>

#include <math/Smoothing.h>

#include <algorithm>
#include <cassert>

Material MaterialBetween(const Material& from, const Material& to, float share)
{
    if (share >= 1.0f)
        return to;
    Material between = to;
    const auto mix = [share](auto a, auto b) { return a + (b - a) * share; };
    between.BaseColor = mix(from.BaseColor, to.BaseColor);
    between.EmissiveFactor = mix(from.EmissiveFactor, to.EmissiveFactor);
    between.NormalScale = mix(from.NormalScale, to.NormalScale);
    between.RoughnessFactor = mix(from.RoughnessFactor, to.RoughnessFactor);
    between.MetallicFactor = mix(from.MetallicFactor, to.MetallicFactor);
    between.SpecularIntensity = mix(from.SpecularIntensity, to.SpecularIntensity);
    between.EmissiveStrength = mix(from.EmissiveStrength, to.EmissiveStrength);
    between.AlphaCutoff = mix(from.AlphaCutoff, to.AlphaCutoff);
    // Another shader's parameters mean something else.
    if (from.Shader == to.Shader)
        std::ranges::transform(from.ShaderParams, to.ShaderParams, between.ShaderParams.begin(), mix);
    return between;
}

MaterialFade::MaterialFade(MaterialCache& materials, MaterialSetCache& sets, std::span<const MaterialHandle> first)
    : Materials(&materials)
{
    std::vector<MaterialHandle> own(first.size());
    for (MaterialHandle& material : own)
    {
        material = materials.Create({});
        Parts.emplace_back().Shown = MaterialCacheHandle(&materials, material, MaterialCacheHandle::NoAttach);
    }
    Worn = Owned<MaterialSetHandle>(&sets, sets.Acquire(own), Owned<MaterialSetHandle>::NoAttach);
    To(first, 0.0f);
}

void MaterialFade::To(std::span<const MaterialHandle> target, float seconds)
{
    assert(target.size() == Parts.size());
    for (std::size_t i = 0; i < Parts.size(); ++i)
    {
        Parts[i].From = *Materials->Get(Parts[i].Shown.GetToken());
        Parts[i].Target = MaterialCacheHandle(Materials, target[i]);
    }
    Seconds = seconds;
    Elapsed = 0.0f;
    Show();
}

void MaterialFade::Advance(float seconds)
{
    Elapsed = std::min(Elapsed + seconds, Seconds);
    Show();
}

float MaterialFade::Share() const { return Seconds > 0.0f ? SmoothStep(Elapsed / Seconds) : 1.0f; }

// Also where the fade is over, so that a target reloaded meanwhile shows.
void MaterialFade::Show()
{
    const float share = Share();
    for (const Part& part : Parts)
        if (const Material* target = Materials->Get(part.Target.GetToken()))
            Materials->Change(part.Shown.GetToken(), MaterialBetween(part.From, *target, share));
}
