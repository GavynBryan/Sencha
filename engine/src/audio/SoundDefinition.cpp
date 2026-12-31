#include <audio/SoundDefinition.h>

#include <core/hash/SplitMix64.h>

#include <algorithm>
#include <cmath>
#include <format>

static_assert(DataTypeDefinition<SoundDefinition>::TypeName == kSoundDefinitionType);

namespace
{
float TotalWeight(const SoundDefinition& sound, std::optional<std::size_t> without)
{
    float total = 0.0f;
    for (std::size_t index = 0; index < sound.Variations.size(); ++index)
        if (index != without)
            total += sound.Variations[index].Weight;
    return total;
}

std::size_t PickVariation(const SoundDefinition& sound, float unit, std::optional<std::size_t> without)
{
    float left = unit * TotalWeight(sound, without);
    std::size_t picked = 0;
    for (std::size_t index = 0; index < sound.Variations.size(); ++index)
    {
        if (index == without || sound.Variations[index].Weight <= 0.0f)
            continue;
        picked = index;
        left -= sound.Variations[index].Weight;
        if (left < 0.0f)
            break;
    }
    return picked;
}

float PitchOffBy(const SoundDefinition& sound, float semitones)
{
    return sound.Pitch * std::exp2(semitones / 12.0f);
}
} // namespace

float LowestPitch(const SoundDefinition& sound)
{
    const float follows = sound.PitchFollows ? std::min(sound.PitchFollows->Semitones, 0.0f) : 0.0f;
    return PitchOffBy(sound, follows - sound.PitchSpreadSemitones);
}

float SoundPitchFollow::ShareAt(float answer) const
{
    const double whole = static_cast<double>(To) - From; // the difference of two floats can be past what one holds
    return static_cast<float>(std::clamp((answer - static_cast<double>(From)) / whole, 0.0, 1.0));
}

std::string SoundPitchFollow::Finish(SoundPitchFollow& follow)
{
    if (follow.Question.Query.empty())
        return "a pitch that follows something names a query";
    if (follow.From == follow.To)
        return "a pitch that follows something has a 'to' other than its 'from'";
    return {};
}

std::string SoundDefinition::Finish(SoundDefinition& sound)
{
    if (sound.Variations.empty() || sound.Variations.size() > kMaxSoundVariations)
        return std::format("a sound has from 1 to {} variations", kMaxSoundVariations);
    if (TotalWeight(sound, std::nullopt) <= 0.0f)
        return "no variation has a weight above zero, so none could be picked";
    if (sound.StartsAnywhere
        && !std::ranges::all_of(sound.Variations, &std::string::empty, &SoundVariation::Start))
        return "a sound that starts anywhere in its clip has no start clip to run into it";
    return {};
}

SoundTake DrawSoundTake(const SoundDefinition& sound, std::uint64_t& seed, std::optional<std::size_t> previous)
{
    if (previous && TotalWeight(sound, previous) <= 0.0f)
        previous.reset();
    const std::size_t variation = PickVariation(sound, SplitMix64Unit(seed), previous);
    const float drop = SplitMix64Unit(seed) * sound.GainDrop;
    const float semitones = (SplitMix64Unit(seed) * 2.0f - 1.0f) * sound.PitchSpreadSemitones;
    return { .Variation = variation,
             .Gain = sound.Gain * (1.0f - drop),
             .Pitch = PitchOffBy(sound, semitones),
             .LoopBeginsAt = sound.StartsAnywhere ? SplitMix64Unit(seed) : 0.0f };
}
