#pragma once

#include <anatomy/AnatomyData.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

struct AnatomyFit;
struct AnatomyGuess;
struct SkeletonData;

// Changes to a body's parts as values: each takes the body and returns it changed, unchanged where it cannot be.

[[nodiscard]] std::optional<std::size_t> PartNamed(const AnatomyData& body, std::string_view name);
[[nodiscard]] std::optional<std::size_t> PartOnBone(const AnatomyData& body, std::string_view bone);
// The one the others hang from: of those that hang from nothing, the one that holds the most.
[[nodiscard]] std::optional<std::size_t> RootPart(const AnatomyData& body);
// Whether `part` is `above` or hangs from it, through any others.
[[nodiscard]] bool HangsUnder(const AnatomyData& body, std::size_t part, std::size_t above);
// Those that hang from nothing. An anatomy with more than one does not load.
[[nodiscard]] std::vector<std::size_t> LooseParts(const AnatomyData& body);
// The parts that keep a body from being one: every loose one but that which holds the most.
[[nodiscard]] std::vector<std::size_t> PartsToJoin(const AnatomyData& body);

// The guesses as parts, each hanging from the nearest part kept above it in the guess, as do those already in the
// body that hung from nothing. Where several would still be loose, the guesses up to the one they all come from are
// kept too. May be more than a body can hold.
[[nodiscard]] AnatomyData WithGuessesKept(AnatomyData body, const AnatomyFit& fit, const SkeletonData& skeleton,
                                          std::span<const std::size_t> guesses);
// Refused onto itself or anything that hangs from it.
[[nodiscard]] AnatomyData WithPartHung(AnatomyData body, std::size_t part, std::size_t onto, const AnatomyJoint& joint);
// What hung from it hangs from what it hung from, or from nothing where that would be a ring.
[[nodiscard]] AnatomyData WithoutPart(AnatomyData body, std::size_t part);
// Every part that `follows` takes the fit's shape and joint for its bone, or goes where the fit has none for it. What
// that leaves loose is joined as kept guesses are, where there is room.
[[nodiscard]] AnatomyData Refitted(AnatomyData body, const AnatomyFit& fit, const SkeletonData& skeleton,
                                   const std::vector<bool>& follows);

// The same limb across the middle, for a part with one there: its shapes and joint become this one's mirror image.
[[nodiscard]] std::optional<std::size_t> OppositePart(const AnatomyData& body, const SkeletonData& skeleton,
                                                      std::span<const Transform3f> bound, std::size_t part);
[[nodiscard]] AnatomyData WithOppositeAlike(AnatomyData body, const SkeletonData& skeleton,
                                            std::span<const Transform3f> bound, std::size_t part);

[[nodiscard]] bool TurnsAboutOneAxis(const AnatomyJoint& a, const AnatomyJoint& b);
// Whether two joints are of one kind about one axis, and ovals wide the same way, whatever their limits.
[[nodiscard]] bool TurnsAlike(const AnatomyJoint& a, const AnatomyJoint& b);
// Whether a part's shape, joint and hold are one of these fits' guesses for its bone, whatever it is called.
[[nodiscard]] bool IsAsGuessed(const AnatomyData& body, std::size_t part, const SkeletonData& skeleton,
                               std::span<const AnatomyFit> fits);
