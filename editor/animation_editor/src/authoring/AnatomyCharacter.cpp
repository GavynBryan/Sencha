#include "authoring/AnatomyCharacter.h"

#include "authoring/AnatomyNames.h"

#include <anatomy/AnatomyBinding.h>

#include <utility>

namespace
{
AnatomyFit FitTo(const AnatomyCharacter& character, std::size_t fineness, std::vector<std::uint16_t> apart = {})
{
    return FitAnatomy(character.Flesh, character.Skeleton,
                      { .SmallestPart = kFinenessSteps[fineness], .Apart = std::move(apart) });
}

void NameAndBend(AnatomyFit& fit, const AnatomyCharacter& character)
{
    NameGuesses(fit, character.PartNames);
    GuessJoints(fit, character.Moments);
}
} // namespace

AnatomyCharacter MakeAnatomyCharacter(SkeletonData skeleton, BoundFlesh flesh,
                                      std::span<const AnimationClipData* const> clips)
{
    AnatomyCharacter character;
    character.Bound = BoundJoints(skeleton);
    character.UnitsPerMetre = UnitsPerMetreOf(skeleton);
    character.Moments = MomentsOf(skeleton, clips);
    character.Skeleton = std::move(skeleton);
    character.Flesh = std::move(flesh);
    for (std::size_t fineness = 0; fineness < kFinenessSteps.size(); ++fineness)
        character.Fits.push_back(FitTo(character, fineness));
    character.PartNames = PartNamesOf(character.Fits[kUsualFineness], character.Fits.back(), character.Flesh,
                                      character.Skeleton, character.Bound);
    for (AnatomyFit& fit : character.Fits)
        NameAndBend(fit, character);
    return character;
}

AnatomyFit GuessWith(const AnatomyCharacter& character, std::size_t fineness, std::vector<std::uint16_t> apart)
{
    AnatomyFit fit = FitTo(character, fineness, std::move(apart));
    NameAndBend(fit, character);
    return fit;
}
