#include <render/post/EnginePostEffects.h>

#include <render/post/CrtEffect.h>
#include <render/post/FluidFilmEffect.h>
#include <render/post/PostEffectCatalog.h>
#include <render/post/SubmergedEffect.h>
#include <shaders/kSenchaCrtFragSpv.h>
#include <shaders/kSenchaFadeFragSpv.h>
#include <shaders/kSenchaFluidFilmFragSpv.h>
#include <shaders/kSenchaSubmergedFragSpv.h>

#include <cstdint>
#include <limits>
#include <span>

void RegisterEnginePostEffects(PostEffectCatalog& catalog)
{
    // First among scene effects, so a light the fluid dims blooms dimmed.
    (void)catalog.Register(PostEffectDesc{
        .Name = kSubmergedEffectName,
        .FragmentSpirv = std::span<const std::uint32_t>(kSenchaSubmergedFragSpv, kSenchaSubmergedFragSpvWordCount),
        .Domain = PostEffectDomain::Scene,
        .Order = std::numeric_limits<std::int16_t>::min(),
    });
    // Over what is seen through the fluid.
    (void)catalog.Register(PostEffectDesc{
        .Name = kFluidFilmEffectName,
        .FragmentSpirv = std::span<const std::uint32_t>(kSenchaFluidFilmFragSpv, kSenchaFluidFilmFragSpvWordCount),
        .Domain = PostEffectDomain::Scene,
        .Order = std::numeric_limits<std::int16_t>::min() + 1,
    });
    (void)catalog.Register(PostEffectDesc{
        .Name = "sencha.bloom",
        .FragmentSpirv = {},
        .Domain = PostEffectDomain::Scene,
        .Order = kBloomOrder,
        .Kind = PostEffectKind::Bloom,
    });
    // Last among display effects, so a fade covers what they drew.
    (void)catalog.Register(PostEffectDesc{
        .Name = "sencha.fade",
        .FragmentSpirv = std::span<const std::uint32_t>(kSenchaFadeFragSpv, kSenchaFadeFragSpvWordCount),
        .Domain = PostEffectDomain::Display,
        .Order = std::numeric_limits<std::int16_t>::max(),
    });
    // Last among screen effects: the glass is in front of everything shown on it.
    (void)catalog.Register(PostEffectDesc{
        .Name = kCrtEffectName,
        .FragmentSpirv = std::span<const std::uint32_t>(kSenchaCrtFragSpv, kSenchaCrtFragSpvWordCount),
        .Domain = PostEffectDomain::Screen,
        .Order = std::numeric_limits<std::int16_t>::max(),
    });
}
